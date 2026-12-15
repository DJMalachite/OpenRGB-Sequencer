/*---------------------------------------------------------*\
| FxChase.cpp                                               |
|                                                           |
|   Chase: applies a pulse on consecutive elements in the   |
|   target group, chasing through each item in turn.        |
|                                                           |
|   Ported from Vixen 3 VixenModules.Effect.Chase           |
|   (Copyright Vixen Team, BSD-style licence; see           |
|   THIRD_PARTY_NOTICES.md).                                |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <cstdint>

namespace Seq
{

namespace
{

/*---------------------------------------------------------*\
| .NET TimeSpan works in 100 ns ticks; the chase sampling   |
| loop is reproduced in ticks so node changes land on the   |
| same instants as in Vixen.                                |
\*---------------------------------------------------------*/
constexpr double TicksPerMs = 10000.0;

inline int64_t MsToTicks(double ms)  { return (int64_t)(ms * TicksPerMs); }
inline double  TicksToMs(int64_t t)  { return (double)t / TicksPerMs; }

/* ElementNode.GetMaxChildDepth: a leaf is depth 1 */
inline int VixenMaxChildDepth(const ElementTree& tree, const NodeId& node)
{
    return tree.MaxChildDepth(node) + 1;
}

enum ChaseColorHandling
{
    StaticColor                 = 0,
    GradientThroughWholeEffect  = 1,
    GradientForEachPulse        = 2,
    ColorAcrossItems            = 3
};

enum TargetNodeSelection
{
    Group       = 0,
    Individual  = 1
};

/*---------------------------------------------------------*\
| One LightingIntent produced by the pulse renderer,        |
| in effect-relative time.                                  |
\*---------------------------------------------------------*/
struct PulseSegment
{
    double  startMs;
    double  durMs;
    Color   startColor;
    Color   endColor;
    double  startIntensity;
    double  endIntensity;
};

}

class FxChase : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        PropDesc& tnh = s.Enum("TargetNodeHandling", "Chase", "Behavior", Group,
               {"Across Elements/Groups", "Each Element/Group"});
        tnh.description = "Determines how the Chase is applied across the target elements that are presented to the effect.";
        tnh.visible = [](const PropertyBag&) { return EditContext::DeepTarget(); };

        s.Enum("ColorHandling", "Color Handling", "Color", StaticColor,
               {"Single Color", "Gradient Thru Effect", "Gradient Per Pulse", "Gradient Across Items"}).description =
            "Controls how the colour is handled.";

        PropDesc& sc = s.ColorP("StaticColor", "Color", "Color", Colors::White);
        sc.description = "Controls the colour of the effect.";
        sc.visible = [](const PropertyBag& b) { return b.I("ColorHandling") == StaticColor; };

        PropDesc& cg = s.Gradient("ColorGradient", "Color Gradient", "Color", ColorGradient(Colors::White));
        cg.description = "Controls the colour of the effect.";
        cg.visible = [](const PropertyBag& b) { return b.I("ColorHandling") != StaticColor; };

        s.CurveP("PulseCurve", "Pulse Intensity", "Brightness", Curve()).description =
            "Controls the individual pulse shape.";

        s.Bool("EnableDefaultLevel", "Minimum Brightness", "Brightness", false).description =
            "Enables a default brightness for the background in the effect. The background will be based on the foreground colour selections.";

        PropDesc& dl = s.Double("DefaultLevel", "Minimum Level", "Brightness", 0.0, 0.0, 1.0, 2);
        dl.description = "Controls the default brightness of the background in the effect. Sometimes a zero value may be necessary to get certain behaviours in layer mixing.";
        dl.visible = [](const PropertyBag& b) { return b.B("EnableDefaultLevel"); };

        s.CurveP("ChaseMovement", "Direction", "Direction", Curve()).description =
            "Controls the direction of the effect.";

        s.Int("PulseOverlap", "Pulse Overlap", "Pulse", 0, -100000, 100000).description =
            "Controls how many milliseconds the individual pulses overlap.";

        s.Bool("ExtendPulseToStart", "Extend Pulse to Start", "Pulse", false).description =
            "Extends the pulse back to the start of the effect from its normal starting position. The extension will be at the starting colour and starting brightness intensity. If the intensity starts at zero, which is the default, this will have no effect.";

        s.Bool("ExtendPulseToEnd", "Extend Pulse to End", "Pulse", false).description =
            "Extends the pulse to the end of the effect from beyond its normal ending position. The extension will be at the ending colour and ending value of the brightness intensity. If the intensity ends in zero, this will have no effect.";

        PropDesc& doe = s.Int("DepthOfEffect", "Levels Deep", "Depth", 0, 0, 64);
        doe.description = "Indicates how many levels deep the effect should be grouped (0 = individual lights).";
        doe.visible = [](const PropertyBag&) { return EditContext::DeepTarget(); };
    }

    void InitForTarget(PropertyBag& props, const ElementTree& tree, const NodeId& target) override
    {
        /*-------------------------------------------------*\
        | Chase.TargetNodesChanged                          |
        \*-------------------------------------------------*/
        /* Vixen's GetMaxChildDepth counts a leaf as 1; the  */
        /* framework's MaxChildDepth counts it as 0.         */
        int depth = VixenMaxChildDepth(tree, target);
        if(depth <= 2)
        {
            props.Set("TargetNodeHandling", (int)Group);
        }
        if(props.I("DepthOfEffect") > depth - 1)
        {
            props.Set("DepthOfEffect", 0);
        }
    }

protected:
    void DoRender() override
    {
        int depth = std::max(0, P->I("DepthOfEffect"));
        const NodeId& target = TargetNodes.front();

        if(P->I("TargetNodeHandling") == Group)
        {
            DoRendering(GetNodesAtEffectDepth(target, depth));
        }
        else
        {
            for(const NodeId& n : GetNodesAtEffectDepth(target, depth))
            {
                if(Cancelled()) return;
                DoRendering(GetNodesAtEffectDepth(n, depth));
            }
        }
    }

private:
    /*-----------------------------------------------------*\
    | PulseRenderer.RenderNode + OffsetAllCommandsByTime.   |
    | Writes the intents and returns those of one element   |
    | (Vixen's result.FirstOrDefault().Value).              |
    \*-----------------------------------------------------*/
    std::vector<PulseSegment> RenderPulse(const NodeId& node, double offsetMs, double durMs,
                                          const Curve& level, const ColorGradient& grad, bool allowZero = false)
    {
        std::vector<PulseSegment> segs;
        std::vector<int> cols = ColsForNode(node);
        if(cols.empty()) return segs;

        std::vector<double> pts = {0.0};
        for(const CurvePoint& p : level.Points()) pts.push_back(p.x / 100.0);
        for(const ColorPoint& p : grad.ColorsList()) pts.push_back(p.position);
        pts.push_back(1.0);
        std::sort(pts.begin(), pts.end());
        pts.erase(std::unique(pts.begin(), pts.end()), pts.end());

        double lastPos = pts[0];
        double lastEnd = 0;
        for(size_t i = 1; i < pts.size(); i++)
        {
            double pos  = pts[i];
            double span = durMs * (pos - lastPos);
            double si   = level.GetValue(lastPos * 100) / 100;
            double ei   = level.GetValue(pos * 100) / 100;
            if(allowZero || !(si == 0 && ei == 0))
            {
                PulseSegment seg{offsetMs + lastEnd, span, grad.GetColorAt(lastPos), grad.GetColorAt(pos),
                                 HSV::Clamp(si, 0, 1), HSV::Clamp(ei, 0, 1)};
                AddIntentLeaves(cols, seg.startMs, seg.durMs, seg.startColor, seg.endColor, seg.startIntensity, seg.endIntensity);
                segs.push_back(seg);
            }
            lastPos = pos;
            lastEnd += span;
        }
        return segs;
    }

    /*-----------------------------------------------------*\
    | PulseRenderer.GenerateStartingStaticPulse             |
    \*-----------------------------------------------------*/
    void StartingStaticPulse(const NodeId& node, const PulseSegment& seg, const ColorGradient* grad = nullptr)
    {
        if(seg.startMs <= 0) return;
        if(seg.startIntensity > 0)
        {
            RenderPulse(node, 0, seg.startMs, Curve(seg.startIntensity * 100),
                        grad ? *grad : ColorGradient(seg.startColor));
        }
    }

    /*-----------------------------------------------------*\
    | PulseRenderer.GenerateExtendedStaticPulse             |
    \*-----------------------------------------------------*/
    void ExtendedStaticPulse(const NodeId& node, const PulseSegment& seg, const ColorGradient* grad = nullptr)
    {
        double endMs = seg.startMs + seg.durMs;
        if(endMs >= TimeSpanMs) return;
        if(seg.endIntensity > 0)
        {
            RenderPulse(node, endMs, TimeSpanMs - endMs, Curve(seg.endIntensity * 100),
                        grad ? *grad : ColorGradient(seg.endColor));
        }
    }

    static Curve FlatLine(double level)
    {
        return Curve(std::vector<double>{0, 100}, std::vector<double>{level, level});
    }

    void DoRendering(const std::vector<NodeId>& renderNodes)
    {
        int targetNodeCount = (int)renderNodes.size();
        int colorHandling   = P->I("ColorHandling");
        const ColorGradient& gradient = P->G("ColorGradient");
        ColorGradient staticGradient(P->C("StaticColor"));
        const Curve& chaseMovement = P->Cv("ChaseMovement");
        int pulseOverlap = P->I("PulseOverlap");

        /*-------------------------------------------------*\
        | Background level on every target                  |
        \*-------------------------------------------------*/
        if(P->B("EnableDefaultLevel"))
        {
            double level = P->D("DefaultLevel") * 100.0;
            int i = 0;
            for(const NodeId& target : renderNodes)
            {
                if(Cancelled()) return;
                switch(colorHandling)
                {
                    case GradientForEachPulse:
                    case StaticColor:
                        RenderPulse(target, 0, TimeSpanMs, FlatLine(level), staticGradient, true);
                        break;

                    case GradientThroughWholeEffect:
                        RenderPulse(target, 0, TimeSpanMs, FlatLine(level), gradient, true);
                        break;

                    case ColorAcrossItems:
                    {
                        double positionWithinGroup = i / (double)targetNodeCount;
                        RenderPulse(target, 0, TimeSpanMs, FlatLine(level),
                                    ColorGradient(gradient.GetColorAt(positionWithinGroup)), true);
                        break;
                    }
                }
                i++;
            }
        }

        if(targetNodeCount == 0) return;
        if(chaseMovement.Points().empty()) return;

        int64_t timeSpanTicks = MsToTicks(TimeSpanMs);

        /* the total chase time */
        int64_t chaseTicks = MsToTicks(TimeSpanMs - pulseOverlap);
        if(chaseTicks <= 0) chaseTicks = MsToTicks(1);

        double sampleMs = TicksToMs(chaseTicks) / targetNodeCount / 2.0;
        if(sampleMs < .25)     sampleMs = .25;
        else if(sampleMs > 2)  sampleMs = 2;
        int64_t increment = (int64_t)(sampleMs * TicksPerMs);
        if(increment <= 0) increment = 1;

        int     lastTargeted   = -1;
        int64_t lastNodeStart  = 0;

        int64_t startTime = 0;
        int64_t endTime   = timeSpanTicks;
        double  firstX    = chaseMovement.Points().front().x;
        double  lastX     = chaseMovement.Points().back().x;
        if(firstX > 0)
        {
            /* TimeSpan * double then / double, each rounded to ticks */
            startTime = (int64_t)std::llround(std::llround(timeSpanTicks * firstX) / 100.0);
        }
        if(lastX < 100)
        {
            endTime = (int64_t)std::llround(std::llround(timeSpanTicks * lastX) / 100.0);
        }

        for(int64_t current = startTime; current <= endTime; current += increment)
        {
            if(Cancelled()) return;
            double currentPercentageIntoChase = (current / (double)chaseTicks) * 100.0;
            double currentMovementPosition    = chaseMovement.GetValue(currentPercentageIntoChase);
            int    currentNodeIndex           = (int)((currentMovementPosition / 100.0) * targetNodeCount);

            /* on the off chance we hit the 100% mark exactly */
            if(currentNodeIndex == targetNodeCount && currentNodeIndex > 0) currentNodeIndex--;
            if(currentNodeIndex >= targetNodeCount) continue;
            if(currentNodeIndex < 0) continue;

            if(currentNodeIndex == lastTargeted ||
               (lastTargeted >= 0 && renderNodes[currentNodeIndex] == renderNodes[lastTargeted]))
            {
                continue;
            }

            if(lastTargeted >= 0)
            {
                int64_t duration = current - lastNodeStart + MsToTicks(pulseOverlap);
                GeneratePulse(renderNodes[lastTargeted], TicksToMs(lastNodeStart), TicksToMs(duration),
                              currentMovementPosition, timeSpanTicks, lastNodeStart, duration);
            }

            lastTargeted  = currentNodeIndex;
            lastNodeStart = current;

            /* if we've hit the 100% mark of the chase curve, bail */
            if(currentPercentageIntoChase >= 100.0) break;
        }

        /* generate the last pulse */
        if(lastTargeted >= 0)
        {
            int64_t duration = endTime - lastNodeStart;
            GeneratePulse(renderNodes[lastTargeted], TicksToMs(lastNodeStart), TicksToMs(duration),
                          chaseMovement.GetValue(lastX), timeSpanTicks, lastNodeStart, duration);
        }
    }

    void GeneratePulse(const NodeId& target, double startMs, double durMs, double currentMovementPosition,
                       int64_t timeSpanTicks, int64_t startTicks, int64_t durTicks)
    {
        const Curve& pulseCurve = P->Cv("PulseCurve");
        const ColorGradient& gradient = P->G("ColorGradient");
        bool extendStart = P->B("ExtendPulseToStart");
        bool extendEnd   = P->B("ExtendPulseToEnd");

        switch(P->I("ColorHandling"))
        {
            case GradientForEachPulse:
            {
                std::vector<PulseSegment> segs = RenderPulse(target, startMs, durMs, pulseCurve, gradient);
                if(extendStart) for(const PulseSegment& s : segs) StartingStaticPulse(target, s);
                if(extendEnd)   for(const PulseSegment& s : segs) ExtendedStaticPulse(target, s);
                break;
            }

            case GradientThroughWholeEffect:
            {
                double startPos = startTicks / (double)timeSpanTicks;
                double endPos   = (startTicks + durTicks) / (double)timeSpanTicks;
                if(startPos < 0.0) startPos = 0.0;
                if(endPos > 1.0)   endPos = 1.0;

                std::vector<PulseSegment> segs = RenderPulse(target, startMs, durMs, pulseCurve,
                                                             gradient.GetSubGradient(startPos, endPos));
                if(extendStart)
                {
                    ColorGradient before = gradient.GetSubGradient(0, startPos);
                    for(const PulseSegment& s : segs) StartingStaticPulse(target, s, &before);
                }
                if(extendEnd)
                {
                    ColorGradient after = gradient.GetSubGradient(endPos, 1);
                    for(const PulseSegment& s : segs) ExtendedStaticPulse(target, s, &after);
                }
                break;
            }

            case StaticColor:
            {
                ColorGradient staticGradient(P->C("StaticColor"));
                std::vector<PulseSegment> segs = RenderPulse(target, startMs, durMs, pulseCurve, staticGradient);
                if(extendStart && !segs.empty()) StartingStaticPulse(target, segs.front());
                if(extendEnd && !segs.empty())   ExtendedStaticPulse(target, segs.back());
                break;
            }

            case ColorAcrossItems:
            {
                std::vector<PulseSegment> segs = RenderPulse(target, startMs, durMs, pulseCurve,
                                                             ColorGradient(gradient.GetColorAt(currentMovementPosition / 100.0)));
                if(extendStart) for(const PulseSegment& s : segs) StartingStaticPulse(target, s);
                if(extendEnd)   for(const PulseSegment& s : segs) ExtendedStaticPulse(target, s);
                break;
            }
        }
    }
};

SEQ_REGISTER_EFFECT(FxChase, "Chase", "Chase", "Basic Lighting", 255, 160, 60,
                    "Applies a pulse on consecutive elements in the given group, chasing through each item in the group.")

}
