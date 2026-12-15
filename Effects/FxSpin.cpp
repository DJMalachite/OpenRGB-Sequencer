/*---------------------------------------------------------*\
| FxSpin.cpp                                                |
|                                                           |
|   Spin: generates pulses on consecutive elements in the   |
|   target group to give the appearance of spinning.        |
|                                                           |
|   Ported from Vixen 3 VixenModules.Effect.Spin            |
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

/* ElementNode.GetMaxChildDepth: a leaf is depth 1 */
inline int VixenMaxChildDepth(const ElementTree& tree, const NodeId& node)
{
    return tree.MaxChildDepth(node) + 1;
}

enum SpinSpeedFormat
{
    RevolutionCount     = 0,
    RevolutionFrequency = 1,
    FixedTime           = 2
};

enum SpinPulseLengthFormat
{
    PulseFixedTime                  = 0,
    PercentageOfRevolution          = 1,
    EvenlyDistributedAcrossSegments = 2
};

enum SpinColorHandling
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

}

class FxSpin : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        PropDesc& tnh = s.Enum("TargetNodeHandling", "Spin", "Behavior", Group,
               {"Across Elements/Groups", "Each Element/Group"});
        tnh.description = "Determines how the Spin is applied across the target elements that are presented to the effect.";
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

        /* Vixen: bool ReverseSpin shown as a Forward/Reverse selection */
        s.Enum("ReverseSpin", "Direction", "Direction", 0, {"Forward", "Reverse"}).description =
            "Controls the direction of the effect.";

        s.Enum("SpeedFormat", "Speed Format", "Speed", RevolutionCount,
               {"Revolution Count", "Revolution Freq", "Fixed Time"}).description =
            "Controls how the individual spins occur.";

        PropDesc& rc = s.Double("RevolutionCount", "Revolution Count", "Speed", 3.0, 0.0, 1000.0, 2);
        rc.description = "Controls how many revolutions of the spin will occur.";
        rc.visible = [](const PropertyBag& b) { return b.I("SpeedFormat") == RevolutionCount; };

        PropDesc& rf = s.Double("RevolutionFrequency", "Revolution", "Speed", 2.0, 0.01, 100.0, 2);
        rf.description = "Controls the frequency in Hz at which the spin occurs.";
        rf.visible = [](const PropertyBag& b) { return b.I("SpeedFormat") == RevolutionFrequency; };

        PropDesc& rt = s.Int("RevolutionTime", "Revolution Time", "Speed", 500, 1, 600000);
        rt.description = "Controls the duration in milliseconds at which the spin occurs.";
        rt.visible = [](const PropertyBag& b) { return b.I("SpeedFormat") == FixedTime; };

        s.Enum("PulseLengthFormat", "Pulse Type", "Pulse", EvenlyDistributedAcrossSegments,
               {"Fixed Time", "Percent Revolution", "Distribute Evenly"}).description =
            "Controls how individual pulses are applied across the effect.";

        PropDesc& pt = s.Int("PulseTime", "Duration", "Pulse", 100, 0, 600000);
        pt.description = "Controls how long each pulse is in milliseconds.";
        pt.visible = [](const PropertyBag& b) { return b.I("PulseLengthFormat") == PulseFixedTime; };

        PropDesc& po = s.Int("PulseOverlap", "Pulse Overlap", "Pulse", 0, -100000, 100000);
        po.description = "Controls how many milliseconds the individual pulses overlap.";
        po.visible = [](const PropertyBag& b) { return b.I("PulseLengthFormat") == PulseFixedTime; };

        PropDesc& pp = s.Int("PulsePercentage", "Pulse Length", "Pulse", 10, 0, 100);
        pp.description = "Controls how long each pulse is as a percentage of the spin.";
        pp.visible = [](const PropertyBag& b) { return b.I("PulseLengthFormat") == PercentageOfRevolution; };

        PropDesc& doe = s.Int("DepthOfEffect", "Levels Deep", "Depth", 0, 0, 64);
        doe.description = "Indicates how many levels deep the effect should be grouped (0 = individual lights).";
        doe.visible = [](const PropertyBag&) { return EditContext::DeepTarget(); };
    }

    void InitForTarget(PropertyBag& props, const ElementTree& tree, const NodeId& target) override
    {
        /*-------------------------------------------------*\
        | Spin.TargetNodesChanged / UpdateTargetingAttributes|
        \*-------------------------------------------------*/
        /* Vixen's GetMaxChildDepth counts a leaf as 1; the  */
        /* framework's MaxChildDepth counts it as 0.         */
        int depth = VixenMaxChildDepth(tree, target);
        if(props.I("DepthOfEffect") > depth - 1)
        {
            props.Set("DepthOfEffect", 0);
        }
        if(depth < 3 && props.I("TargetNodeHandling") == Individual)
        {
            props.Set("TargetNodeHandling", (int)Group);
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
    | PulseRenderer.RenderNode offset by startMs            |
    \*-----------------------------------------------------*/
    void RenderPulse(const NodeId& node, double offsetMs, double durMs,
                     const Curve& level, const ColorGradient& grad, bool allowZero = false)
    {
        std::vector<int> cols = ColsForNode(node);
        if(cols.empty()) return;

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
                AddIntentLeaves(cols, offsetMs + lastEnd, span, grad.GetColorAt(lastPos), grad.GetColorAt(pos), si, ei);
            }
            lastPos = pos;
            lastEnd += span;
        }
    }

    static Curve FlatLine(double level)
    {
        return Curve(std::vector<double>{0, 100}, std::vector<double>{level, level});
    }

    void DoRendering(const std::vector<NodeId>& renderNodes)
    {
        int targetNodeCount = (int)renderNodes.size();

        /* If there are no nodes to render on, exit */
        if(targetNodeCount == 0) return;

        int colorHandling = P->I("ColorHandling");
        const ColorGradient& gradient = P->G("ColorGradient");
        ColorGradient staticGradient(P->C("StaticColor"));
        const Curve& pulseCurve = P->Cv("PulseCurve");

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

        /*-------------------------------------------------*\
        | Pulse and revolution times                        |
        \*-------------------------------------------------*/
        double revTimeMs       = 0;
        double pulseConstant   = 0;     /* constant part of each pulse          */
        double pulseFractional = 0;     /* fraction of a single spin per pulse  */
        int    pulseLengthFormat = P->I("PulseLengthFormat");
        int    pulseOverlap      = P->I("PulseOverlap");

        if(pulseLengthFormat == PulseFixedTime)
        {
            if(pulseOverlap == 0)
            {
                pulseConstant = P->I("PulseTime");
            }
            else
            {
                pulseConstant = TimeSpanMs * (1.0 / targetNodeCount) + pulseOverlap;
                if(pulseConstant >= TimeSpanMs) pulseConstant = TimeSpanMs - 1;
            }
        }
        else if(pulseLengthFormat == PercentageOfRevolution)
        {
            pulseFractional = P->I("PulsePercentage") / 100.0;
        }
        else if(pulseLengthFormat == EvenlyDistributedAcrossSegments)
        {
            pulseFractional = 1.0 / targetNodeCount;
        }

        /* the inaccuracy of interpolating the curve into a position */
        double pulseInterpolationOffset = 1.0 / targetNodeCount;

        int speedFormat = P->I("SpeedFormat");
        if(speedFormat == RevolutionCount)
        {
            double revolutionCount = P->D("RevolutionCount");
            double t = revolutionCount + pulseFractional - pulseInterpolationOffset;
            if(t <= 0) t = revolutionCount > 0 ? revolutionCount : 1;
            revTimeMs = (TimeSpanMs - pulseConstant) / t;
        }
        else if(speedFormat == RevolutionFrequency)
        {
            revTimeMs = (1.0 / P->D("RevolutionFrequency")) * 1000.0;
        }
        else if(speedFormat == FixedTime)
        {
            revTimeMs = P->I("RevolutionTime");
        }

        double pulTimeMs = pulseConstant + (revTimeMs * pulseFractional);

        if(!std::isfinite(revTimeMs) || !std::isfinite(pulTimeMs)) return;
        int64_t revTicks   = MsToTicks(revTimeMs);
        int64_t pulseTicks = MsToTicks(pulTimeMs);
        if(revTicks <= 0) return;   /* Vixen would divide by zero here */
        double  pulseMs    = TicksToMs(pulseTicks);

        /* which way we move through the elements */
        Curve movement = P->I("ReverseSpin") != 0
            ? Curve(std::vector<double>{0, 100}, std::vector<double>{100, 0})
            : Curve(std::vector<double>{0, 100}, std::vector<double>{0, 100});

        double sampleMs = TicksToMs(revTicks) / targetNodeCount / 2.0;
        if(sampleMs < .25)     sampleMs = .25;
        else if(sampleMs > 2)  sampleMs = 2;
        int64_t increment = (int64_t)(sampleMs * TicksPerMs);

        int64_t timeSpanTicks = MsToTicks(TimeSpanMs);
        int     lastTargeted  = -1;

        /* iterate up to and including the last pulse generated */
        for(int64_t current = 0; current <= timeSpanTicks - pulseTicks + increment; current += increment)
        {
            if(Cancelled()) return;

            double currentPercentageIntoSpin = (current % revTicks) / (double)revTicks * 100.0;
            double targetElementPosition     = movement.GetValue(currentPercentageIntoSpin);
            int    currentNodeIndex          = (int)((targetElementPosition / 100.0) * targetNodeCount);

            /* on the off chance we hit the 100% mark exactly */
            if(currentNodeIndex == targetNodeCount) currentNodeIndex--;
            if(currentNodeIndex >= targetNodeCount || currentNodeIndex < 0) continue;

            if(currentNodeIndex == lastTargeted) continue;

            const NodeId& currentNode = renderNodes[currentNodeIndex];
            double startMs = TicksToMs(current);

            switch(colorHandling)
            {
                case GradientForEachPulse:
                    RenderPulse(currentNode, startMs, pulseMs, pulseCurve, gradient);
                    break;

                case GradientThroughWholeEffect:
                {
                    double startPos = current / (double)timeSpanTicks;
                    double endPos   = 1.0;
                    if(timeSpanTicks - current >= pulseTicks)
                    {
                        endPos = (current + pulseTicks) / (double)timeSpanTicks;
                    }
                    RenderPulse(currentNode, startMs, pulseMs, pulseCurve, gradient.GetSubGradient(startPos, endPos));
                    break;
                }

                case StaticColor:
                    RenderPulse(currentNode, startMs, pulseMs, pulseCurve, staticGradient);
                    break;

                case ColorAcrossItems:
                    RenderPulse(currentNode, startMs, pulseMs, pulseCurve,
                                ColorGradient(gradient.GetColorAt(targetElementPosition / 100.0)));
                    break;
            }

            lastTargeted = currentNodeIndex;
        }
    }
};

SEQ_REGISTER_EFFECT(FxSpin, "Spin", "Spin", "Basic Lighting", 120, 200, 255,
                    "Generates pulses on consecutive elements in the given group to give the appearance of spinning.")

}
