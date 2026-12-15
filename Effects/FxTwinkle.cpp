/*---------------------------------------------------------*\
| FxTwinkle.cpp                                             |
|                                                           |
|   Twinkle: randomly generates flickering pulses of light  |
|   on the target elements.                                 |
|                                                           |
|   Ported from Vixen 3 VixenModules.Effect.Twinkle         |
|   (Copyright Vixen Team, BSD-style licence; see           |
|   THIRD_PARTY_NOTICES.md).                                |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Seq
{

namespace
{

/* .NET TimeSpan ticks (100 ns) */
constexpr double TicksPerMs = 10000.0;

inline int64_t MsToTicks(double ms)  { return (int64_t)(ms * TicksPerMs); }
inline double  TicksToMs(int64_t t)  { return (double)t / TicksPerMs; }

enum TwinkleColorHandling
{
    StaticColor                 = 0,
    GradientThroughWholeEffect  = 1,
    GradientForEachPulse        = 2,
    ColorAcrossItems            = 3
};

/*---------------------------------------------------------*\
| Port of Vixen's Twinkle RandomGenerator: George           |
| Marsaglia's multiply-with-carry generator. Vixen keeps    |
| it static (process-wide); here it is per render and       |
| seeded from the effect's deterministic Rand.              |
\*---------------------------------------------------------*/
class RandomGenerator
{
public:
    void SetSeed(uint32_t u, uint32_t v)
    {
        if(u != 0) m_w = u;
        if(v != 0) m_z = v;
    }

    /* uniform sample from the open interval (0, 1) */
    double GetUniform()
    {
        uint32_t u = GetUint();
        return (u + 1.0) * 2.328306435454494e-10;
    }

    double GetExponential()             { return -std::log(GetUniform()); }
    double GetExponential(double mean)  { return mean * GetExponential(); }

private:
    uint32_t m_w = 521288629;
    uint32_t m_z = 362436069;

    uint32_t GetUint()
    {
        m_z = 36969 * (m_z & 65535) + (m_z >> 16);
        m_w = 18000 * (m_w & 65535) + (m_w >> 16);
        return (m_z << 16) + m_w;
    }
};

struct IndividualTwinkleDetails
{
    int64_t startTicks;
    int64_t durationTicks;
    double  curvePoints[3];
};

struct ColorValue
{
    Color   c = Colors::Empty;
    double  i = 0;
};

}

class FxTwinkle : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        s.Enum("ColorHandling", "Color Handling", "Color", GradientForEachPulse,
               {"Single Color", "Gradient Thru Effect", "Gradient Per Pulse", "Gradient Across Items"}).description =
            "Controls how the colour is handled.";

        PropDesc& sc = s.ColorP("StaticColor", "Color", "Color", Colors::White);
        sc.description = "Controls the colour of the effect.";
        sc.visible = [](const PropertyBag& b) { return b.I("ColorHandling") == StaticColor; };

        PropDesc& cg = s.Gradient("ColorGradient", "Color Gradient", "Color", ColorGradient(Colors::White));
        cg.description = "Controls the colour of the effect.";
        cg.visible = [](const PropertyBag& b) { return b.I("ColorHandling") != StaticColor; };

        s.Double("MinimumLevel", "Min", "Brightness", 0.0, 0.0, 1.0, 2).description =
            "Controls the minimum brightness of a pulse.";
        s.Double("MaximumLevel", "Max", "Brightness", 1.0, 0.0, 1.0, 2).description =
            "Controls the maximum brightness of a pulse.";
        s.Int("LevelVariation", "Variation", "Brightness", 50, 0, 100).description =
            "Controls how much percent variation in the brightness level of each pulse in the twinkle.";

        s.Int("AveragePulseTime", "Avg Pulse Time", "Configuration", 400, 1, 600000).description =
            "Controls how long the average pulse time is in the twinkle.";
        s.Int("PulseTimeVariation", "Variation", "Configuration", 30, 0, 100).description =
            "Controls how much percent variation in the time of each pulse in the twinkle.";
        s.Int("AverageCoverage", "Coverage", "Configuration", 50, 0, 100).description =
            "Controls how much of the effect by percent is covered in twinkles.";

        s.Bool("IndividualElements", "Effect Depth", "Depth", true).description =
            "Controls whether each individual element is twinkled independently or controlled by the depth of the effect.";

        PropDesc& d = s.Int("DepthOfEffect", "Levels Deep", "Depth", 0, 0, 64);
        d.description = "Indicates how many levels deep the effect should be grouped (0 = individual lights).";
        d.visible = [](const PropertyBag& b) { return b.B("IndividualElements"); };
    }

    void InitForTarget(PropertyBag& props, const ElementTree& tree, const NodeId& target) override
    {
        /* Twinkle.TargetNodesChanged */
        /* Vixen's GetMaxChildDepth counts a leaf as 1; the framework's counts it as 0 */
        if(props.I("DepthOfEffect") > (tree.MaxChildDepth(target) + 1) - 1)
        {
            props.Set("DepthOfEffect", 0);
        }
    }

protected:
    void DoRender() override
    {
        mwc = RandomGenerator();
        mwc.SetSeed((uint32_t)Rand.Next(), (uint32_t)Rand.Next());

        std::vector<NodeId> targetNodes = GetNodesToRenderOn();

        std::vector<IndividualTwinkleDetails> twinkles;
        bool shared = !P->B("IndividualElements");
        if(shared) twinkles = GenerateTwinkleData();

        int    totalNodes = (int)targetNodes.size();
        double i = 0;
        for(const NodeId& node : targetNodes)
        {
            if(Cancelled()) return;
            RenderElement(node, i++ / totalNodes, shared ? &twinkles : nullptr);
        }
    }

private:
    RandomGenerator mwc;

    /*-----------------------------------------------------*\
    | PulseRenderer.RenderNode (minimum level background)   |
    \*-----------------------------------------------------*/
    void RenderPulse(const std::vector<int>& cols, double durMs, const Curve& level, const ColorGradient& grad)
    {
        if(cols.empty()) return;

        std::vector<double> pts = {0.0};
        for(const CurvePoint& p : level.Points()) pts.push_back(p.x / 100.0);
        for(const ColorPoint& p : grad.ColorsList()) pts.push_back(p.position);
        pts.push_back(1.0);
        std::sort(pts.begin(), pts.end());
        pts.erase(std::unique(pts.begin(), pts.end()), pts.end());

        double lastPos = pts[0];
        double lastEnd = 0;
        for(size_t k = 1; k < pts.size(); k++)
        {
            double pos  = pts[k];
            double span = durMs * (pos - lastPos);
            double si   = level.GetValue(lastPos * 100) / 100;
            double ei   = level.GetValue(pos * 100) / 100;
            if(!(si == 0 && ei == 0))
            {
                AddIntentLeaves(cols, lastEnd, span, grad.GetColorAt(lastPos), grad.GetColorAt(pos), si, ei);
            }
            lastPos = pos;
            lastEnd += span;
        }
    }

    void RenderElement(const NodeId& node, double positionWithinGroup,
                       const std::vector<IndividualTwinkleDetails>* sharedTwinkles)
    {
        std::vector<IndividualTwinkleDetails> own;
        if(!sharedTwinkles)
        {
            own = GenerateTwinkleData();
            sharedTwinkles = &own;
        }
        const std::vector<IndividualTwinkleDetails>& twinkles = *sharedTwinkles;

        std::vector<int> cols = ColsForNode(node);
        int colorHandling = P->I("ColorHandling");
        const ColorGradient& gradient = P->G("ColorGradient");
        ColorGradient staticGradient(P->C("StaticColor"));
        double minimumLevel = P->D("MinimumLevel");

        /*-------------------------------------------------*\
        | Flat 'minimum value' across the entire effect      |
        \*-------------------------------------------------*/
        double minPulseValue = minimumLevel * 100.0;
        if(minimumLevel > 0.0)
        {
            Curve flat(std::vector<double>{0, 100}, std::vector<double>{minPulseValue, minPulseValue});
            switch(colorHandling)
            {
                case GradientForEachPulse:
                    RenderPulse(cols, TimeSpanMs, flat, ColorGradient(gradient.GetColorAt(0)));
                    break;
                case GradientThroughWholeEffect:
                    RenderPulse(cols, TimeSpanMs, flat, gradient);
                    break;
                case StaticColor:
                    RenderPulse(cols, TimeSpanMs, flat, staticGradient);
                    break;
                case ColorAcrossItems:
                    RenderPulse(cols, TimeSpanMs, flat, ColorGradient(gradient.GetColorAt(positionWithinGroup)));
                    break;
            }
        }

        /*-------------------------------------------------*\
        | Individual twinkles into a per-frame value array   |
        | (StaticArrayIntent<LightingValue>)                 |
        \*-------------------------------------------------*/
        int frameCount = (int)(TimeSpanMs / FrameTime);
        if(frameCount <= 0) return;
        std::vector<ColorValue> values((size_t)frameCount);

        int64_t timeSpanTicks = MsToTicks(TimeSpanMs);

        for(const IndividualTwinkleDetails& twinkle : twinkles)
        {
            Curve curve(std::vector<double>{0, 50, 100},
                        std::vector<double>{twinkle.curvePoints[0], twinkle.curvePoints[1], twinkle.curvePoints[2]});
            double startMs = TicksToMs(twinkle.startTicks);
            double durMs   = TicksToMs(twinkle.durationTicks);

            switch(colorHandling)
            {
                case GradientForEachPulse:
                    RenderPulseSegment(values, startMs, durMs, curve, gradient);
                    break;

                case GradientThroughWholeEffect:
                {
                    double startPos = twinkle.startTicks / (double)timeSpanTicks;
                    double endPos   = (twinkle.startTicks + twinkle.durationTicks) / (double)timeSpanTicks;
                    RenderPulseSegment(values, startMs, durMs, curve, gradient.GetSubGradient(startPos, endPos));
                    break;
                }

                case StaticColor:
                    RenderPulseSegment(values, startMs, durMs, curve, staticGradient);
                    break;

                case ColorAcrossItems:
                    RenderPulseSegment(values, startMs, durMs, curve, ColorGradient(gradient.GetColorAt(positionWithinGroup)));
                    break;
            }
        }

        /* StaticArrayIntent over the whole effect: index clamps to the last value */
        for(int f = 0; f < Out->frames; f++)
        {
            const ColorValue& v = values[(size_t)std::min(f, frameCount - 1)];
            double intensity = HSV::Clamp(v.i, 0, 1);
            Color full(255, (uint8_t)(v.c.r * intensity), (uint8_t)(v.c.g * intensity), (uint8_t)(v.c.b * intensity));
            for(int col : cols) Put(f, col, full);
        }
    }

    void RenderPulseSegment(std::vector<ColorValue>& values, double startMs, double durMs,
                            const Curve& c, const ColorGradient& cg)
    {
        double intervals   = durMs / FrameTime;
        int    startOffset = (int)startMs / FrameTime;
        double endInterval = startOffset + intervals;
        for(int i = startOffset; i <= endInterval; i++)
        {
            if(i >= (int)values.size()) break;
            const ColorValue& currentValue = values[(size_t)i];
            double samplePoint = intervals > 0 ? (i - startOffset) / intervals : 0.0;

            double intensity = c.GetValue(samplePoint * 100) / 100;
            if(currentValue.i > intensity) continue;
            values[(size_t)i] = ColorValue{cg.GetColorAt(samplePoint), intensity};
        }
    }

    std::vector<IndividualTwinkleDetails> GenerateTwinkleData()
    {
        std::vector<IndividualTwinkleDetails> result;

        int    averagePulseTime   = P->I("AveragePulseTime");
        int    pulseTimeVariation = P->I("PulseTimeVariation");
        int    coverage           = P->I("AverageCoverage");
        double minimumLevel       = P->D("MinimumLevel");
        double maximumLevel       = P->D("MaximumLevel");
        int    levelVariation     = P->I("LevelVariation");

        /* avoid divide-by-zero: cap coverage to 1% at least */
        double averageCoverage = ((coverage <= 0) ? 1.0 : coverage) / 100.0;
        double meanMillisecondsBetweenTwinkles = averagePulseTime / averageCoverage / 2.0;
        double maxMillisecondsBetweenTwinkles  = averagePulseTime / averageCoverage;

        /* Vixen's GetExponential throws for a non-positive mean */
        if(meanMillisecondsBetweenTwinkles <= 0.0) return result;

        int maxDurationVariation = (int)((pulseTimeVariation / 100.0) * averagePulseTime);

        int64_t timeSpanTicks = MsToTicks(TimeSpanMs);

        for(int64_t current = 0; current < timeSpanTicks;)
        {
            double nextTime = mwc.GetExponential(meanMillisecondsBetweenTwinkles);
            if(nextTime > maxMillisecondsBetweenTwinkles) nextTime = maxMillisecondsBetweenTwinkles;

            current += MsToTicks(nextTime);
            if(current >= timeSpanTicks) break;

            int     twinkleDurationMs = Rand.Next(averagePulseTime - maxDurationVariation,
                                                  averagePulseTime + maxDurationVariation + 1);
            int64_t twinkleDuration   = MsToTicks(twinkleDurationMs);

            if(current + twinkleDuration > timeSpanTicks)
            {
                if(TicksToMs(timeSpanTicks - current) >= averagePulseTime - maxDurationVariation)
                {
                    twinkleDuration = timeSpanTicks - current;
                }
                else
                {
                    break;
                }
            }

            /* Vixen truncates the level variation to an int, so it is usually 0 */
            double minLevel          = minimumLevel;
            int    maxLevelVariation = (int)((levelVariation / 100.0) * (maximumLevel - minimumLevel));
            int    reduction         = Rand.Next(0, maxLevelVariation);
            double maxLevel          = maximumLevel - reduction;

            IndividualTwinkleDetails occurrence;
            occurrence.startTicks     = current;
            occurrence.durationTicks  = twinkleDuration;
            occurrence.curvePoints[0] = minLevel * 100;
            occurrence.curvePoints[1] = maxLevel * 100;
            occurrence.curvePoints[2] = minLevel * 100;
            result.push_back(occurrence);
        }
        return result;
    }

    std::vector<NodeId> GetNodesToRenderOn() const
    {
        const NodeId& target = TargetNodes.front();
        int depth = P->I("DepthOfEffect");
        std::vector<NodeId> renderNodes;

        if(depth <= 0 || !P->B("IndividualElements"))
        {
            renderNodes = Tree->LeafNodes(target);
        }
        else
        {
            renderNodes = GetNodesAtEffectDepth(target, depth);
        }

        /* too deep: fall back to the leaf elements */
        if(renderNodes.empty()) renderNodes = Tree->LeafNodes(target);
        return renderNodes;
    }
};

SEQ_REGISTER_EFFECT(FxTwinkle, "Twinkle", "Twinkle", "Basic Lighting", 255, 240, 160,
                    "Randomly generates flickering pulses of light on the target elements.")

}
