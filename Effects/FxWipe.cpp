/*---------------------------------------------------------*\
| Wipe                                                      |
|   Ported from Vixen 3 VixenModules.Effect.Wipe            |
|   (Copyright Vixen Team, BSD-style licence; see           |
|   THIRD_PARTY_NOTICES.md).                                |
|                                                           |
|   Sweeps a pulse (brightness curve + colour gradient)     |
|   across the target's LEDs by their layout location:      |
|   horizontally, vertically, diagonally or as a burst      |
|   (rectangle, circle, diamond) from a centre point.       |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <climits>
#include <set>

namespace Seq
{

namespace
{
    enum class WipeDirection { Vertical = 0, Horizontal, DiagonalUp, DiagonalDown, Burst, Circle, Dimaond };
    enum class WipeMovement { Count = 0, PulseLength, Movement };
    enum class ColorHandling { GradientThroughWholeEffect = 0, ColorAcrossItems };
    enum class TargetNodeSelection { Group = 0, Individual };

    const std::vector<std::string>& WipeDirectionNames()
    {
        static const std::vector<std::string> n = {"Wipe Vertical", "Wipe Horizontal", "Wipe Diagonal Up",
                                                   "Wipe Diagonal Down", "Burst", "Circle Burst", "Diamond Burst"};
        return n;
    }

    const std::vector<std::string>& WipeMovementNames()
    {
        static const std::vector<std::string> n = {"Count", "Pulse Length", "Movement"};
        return n;
    }

    const std::vector<std::string>& ColorHandlingNames()
    {
        static const std::vector<std::string> n = {"Gradient Thru Effect", "Gradient Across Items"};
        return n;
    }

    const std::vector<std::string>& TargetNodeSelectionNames()
    {
        static const std::vector<std::string> n = {"Across Elements/Groups", "Each Element/Group"};
        return n;
    }

    /*-----------------------------------------------------*\
    | System.Drawing.Point distance (BaseEffect helper)     |
    \*-----------------------------------------------------*/
    double WipeDistance(int ox, int oy, int px, int py)
    {
        return std::sqrt(std::pow((double)(px - ox), 2) + std::pow((double)(py - oy), 2));
    }

    /*-----------------------------------------------------*\
    | TimeSpan.FromTicks / FromMilliseconds truncate to     |
    | whole 100 ns ticks.                                   |
    \*-----------------------------------------------------*/
    double TruncTicks(double ms)
    {
        return std::trunc(ms * 10000.0) / 10000.0;
    }

    /*-----------------------------------------------------*\
    | One LightingIntent produced by PulseRenderer          |
    \*-----------------------------------------------------*/
    struct PulseSeg
    {
        double  startMs;
        double  durMs;
        Color   c0;
        Color   c1;
        double  i0;
        double  i1;
    };

    /*-----------------------------------------------------*\
    | PulseRenderer.RenderNode (non-discrete): one linear   |
    | intent between every curve point and gradient stop,   |
    | zero-intensity segments skipped.                      |
    \*-----------------------------------------------------*/
    std::vector<PulseSeg> PulseSegments(const Curve& level, const ColorGradient& grad, double durMs)
    {
        std::vector<double> pts = {0.0};
        for(const CurvePoint& p : level.Points()) pts.push_back(p.x / 100.0);
        for(const ColorPoint& p : grad.ColorsList()) pts.push_back(p.position);
        pts.push_back(1.0);
        std::sort(pts.begin(), pts.end());
        pts.erase(std::unique(pts.begin(), pts.end()), pts.end());

        std::vector<PulseSeg> segs;
        double lastPos = pts[0];
        double lastEnd = 0;
        for(size_t i = 1; i < pts.size(); i++)
        {
            double pos  = pts[i];
            double span = durMs * (pos - lastPos);
            double si   = level.GetValue(lastPos * 100) / 100;
            double ei   = level.GetValue(pos * 100) / 100;
            if(!(si == 0 && ei == 0))
            {
                segs.push_back({lastEnd, span, grad.GetColorAt(lastPos), grad.GetColorAt(pos), si, ei});
            }
            lastPos = pos;
            lastEnd += span;
        }
        return segs;
    }

    struct LocatedLeaf
    {
        int col;
        int x;
        int y;
    };
}

class FxWipe : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        /*-------------------------------------------------*\
        | Behaviour                                         |
        \*-------------------------------------------------*/
        PropDesc& tnh = s.Enum("TargetNodeHandling", "Wipe", "Behavior", (int)TargetNodeSelection::Group, TargetNodeSelectionNames());
        tnh.description = "Determines how the Wipe is applied across the target elements that are presented to the effect.";
        tnh.visible = [](const PropertyBag&) { return EditContext::DeepTarget(); };

        /*-------------------------------------------------*\
        | Type                                              |
        \*-------------------------------------------------*/
        s.Enum("WipeMovement", "Movement", "Type", (int)WipeMovement::Count, WipeMovementNames()).description =
            "Controls variance of the motion over time.";

        PropDesc& pc = s.Int("PassCount", "Wipe Count", "Type", 1, 1, 10000);
        pc.description = "Controls the number of passes the wipe makes.";
        pc.visible = [](const PropertyBag& b) { return b.I("WipeMovement") == (int)WipeMovement::Count; };

        PropDesc& won = s.Bool("WipeOn", "Wipe On", "Type", false);
        won.description = "Extends the pulse to the end of the effect from beyond its normal ending position. The extension "
                          "will be at the ending colour and ending value of the brightness intensity. If the intensity ends "
                          "in zero, this will have no effect.";
        won.visible = [](const PropertyBag& b) { return b.I("WipeMovement") == (int)WipeMovement::Count; };

        PropDesc& woff = s.Bool("WipeOff", "Wipe Off", "Type", false);
        woff.description = "Extends the pulse back to the start of the effect from its normal starting position. The "
                           "extension will be at the starting colour and starting brightness intensity. If the intensity "
                           "starts at zero, which is the default, this will have no effect.";
        woff.visible = [](const PropertyBag& b) { return b.I("WipeMovement") == (int)WipeMovement::Count; };

        /*-------------------------------------------------*\
        | Direction                                         |
        \*-------------------------------------------------*/
        s.Enum("Direction", "Direction", "Direction", (int)WipeDirection::Horizontal, WipeDirectionNames()).description =
            "Controls the direction of the effect.";

        PropDesc& rev = s.Bool("ReverseDirection", "Reverse Direction", "Direction", false);
        rev.description = "Changes direction of effect.";
        rev.visible = [](const PropertyBag& b) { return b.I("WipeMovement") != (int)WipeMovement::Movement; };

        PropDesc& mc = s.CurveP("MovementCurve", "Movement", "Direction", Curve({{0.0, 0.0}, {100.0, 100.0}}));
        mc.description = "Controls variance of the motion over time.";
        mc.visible = [](const PropertyBag& b) { return b.I("WipeMovement") == (int)WipeMovement::Movement; };

        /*-------------------------------------------------*\
        | Colour                                            |
        \*-------------------------------------------------*/
        PropDesc& ch = s.Enum("ColorHandling", "Color Handling", "Color", (int)ColorHandling::GradientThroughWholeEffect, ColorHandlingNames());
        ch.description = "Controls how the colour is handled.";
        ch.visible = [](const PropertyBag& b) { return b.I("WipeMovement") != (int)WipeMovement::Movement; };

        s.Gradient("ColorGradient", "Color Gradient", "Color", ColorGradient(Colors::White)).description =
            "Controls the colour of the effect.";

        PropDesc& cpc = s.Bool("ColorAcrossItemPerCount", "Color Per Count", "Color", true);
        cpc.description = "Spreads the colour across each count or entire length of the effect.";
        cpc.visible = [](const PropertyBag& b)
        {
            return b.I("ColorHandling") == (int)ColorHandling::ColorAcrossItems && b.I("WipeMovement") != (int)WipeMovement::Movement;
        };

        PropDesc& rcd = s.Bool("ReverseColorDirection", "Reverse", "Color", true);
        rcd.description = "Reverses the colour and curve depending on direction of Movement curve.";
        rcd.visible = [](const PropertyBag& b) { return b.I("WipeMovement") == (int)WipeMovement::Movement; };

        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        PropDesc& xo = s.Double("XOffset", "X Offset", "Movement", 0.0, -100.0, 100.0, 0);
        xo.description = "Can help to adjust the position of the effect. May not work in all cases.";
        xo.visible = [](const PropertyBag& b) { return b.I("Direction") > 3; };

        PropDesc& yo = s.Double("YOffset", "Y Offset", "Movement", 0.0, -100.0, 100.0, 0);
        yo.description = "Can help to adjust the position of the effect. May not work in all cases.";
        yo.visible = [](const PropertyBag& b) { return b.I("Direction") > 3; };

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("Curve", "Intensity", "Brightness", Curve({{0.0, 0.0}, {50.0, 100.0}, {100.0, 0.0}})).description =
            "Controls the individual pulse shape.";

        /*-------------------------------------------------*\
        | Pulse                                             |
        \*-------------------------------------------------*/
        PropDesc& pt = s.Int("PulseTime", "Duration", "Pulse", 1000, 0, 3600000);
        pt.description = "Controls how long each pulse is in milliseconds.";
        pt.visible = [](const PropertyBag& b) { return b.I("WipeMovement") == (int)WipeMovement::PulseLength; };

        PropDesc& pp = s.Double("PulsePercent", "Pulse Length", "Pulse", 33.0, 0.0, 100.0, 2);
        pp.description = "Controls the length of the pulse as a percentage of the effect time.";
        pp.visible = [](const PropertyBag& b) { return b.I("WipeMovement") != (int)WipeMovement::PulseLength; };

        /*-------------------------------------------------*\
        | Depth                                             |
        \*-------------------------------------------------*/
        PropDesc& dp = s.Int("DepthOfEffect", "Levels Deep", "Depth", 0, 0, 64);
        dp.description = "Indicates how many levels deep the effect should be grouped.";
        dp.visible = [](const PropertyBag& b) { return b.I("TargetNodeHandling") == (int)TargetNodeSelection::Individual && EditContext::DeepTarget(); };
    }

protected:
    void DoRender() override
    {
        direction        = (WipeDirection)P->I("Direction");
        wipeMovement     = (WipeMovement)P->I("WipeMovement");
        colorHandling    = (ColorHandling)P->I("ColorHandling");
        reverseDirection = P->B("ReverseDirection");
        movementCurve    = P->Cv("MovementCurve");
        gradient         = P->G("ColorGradient");
        colorPerCount    = P->B("ColorAcrossItemPerCount");
        reverseColorDir  = P->B("ReverseColorDirection");
        xOffsetProp      = P->D("XOffset");
        yOffsetProp      = P->D("YOffset");
        curve            = P->Cv("Curve");
        pulseTime        = P->I("PulseTime");
        passCount        = P->I("PassCount");
        pulsePercentProp = P->D("PulsePercent");
        wipeOn           = P->B("WipeOn");
        wipeOff          = P->B("WipeOff");

        for(const std::vector<NodeId>& group : GetTargetRenderGroups())
        {
            if(Cancelled()) return;
            RenderWipeForTargets(group);
        }
    }

private:
    WipeDirection   direction        = WipeDirection::Horizontal;
    WipeMovement    wipeMovement     = WipeMovement::Count;
    ColorHandling   colorHandling    = ColorHandling::GradientThroughWholeEffect;
    bool            reverseDirection = false;
    Curve           movementCurve;
    ColorGradient   gradient;
    bool            colorPerCount    = true;
    bool            reverseColorDir  = true;
    double          xOffsetProp      = 0;
    double          yOffsetProp      = 0;
    Curve           curve;
    int             pulseTime        = 1000;
    int             passCount        = 1;
    double          pulsePercentProp = 33;
    bool            wipeOn           = false;
    bool            wipeOff          = false;

    static constexpr int timeInterval = 50;
    int     maxX = 0, minX = 0, maxY = 0, minY = 0, midX = 0, midY = 0;
    int     bufferWidth = 0, bufferHeight = 0;
    int     pulsePercent = 0;
    int     steps = 0;

    using Groups = std::vector<std::vector<int>>;

    /*-----------------------------------------------------*\
    | Vixen's GetMaxChildDepth counts a leaf as 1           |
    \*-----------------------------------------------------*/
    int VixenDepth() const
    {
        int d = INT_MAX;
        for(const NodeId& n : TargetNodes)
        {
            const ElementNode* e = Tree->Find(n);
            int vd = (!e || e->isLeaf || e->children.empty()) ? 1 : Tree->MaxChildDepth(n) + 1;
            d = std::min(d, vd);
        }
        return d == INT_MAX ? 0 : d;
    }

    std::vector<std::vector<NodeId>> GetTargetRenderGroups() const
    {
        /*-------------------------------------------------*\
        | UpdateTargetingAttributes normalisation           |
        \*-------------------------------------------------*/
        TargetNodeSelection handling = (TargetNodeSelection)P->I("TargetNodeHandling");
        int depthOfEffect = P->I("DepthOfEffect");
        int depth = VixenDepth();
        bool handlingVisible = TargetNodes.size() > 1 || depth > 2;
        if(!handlingVisible && handling == TargetNodeSelection::Individual) handling = TargetNodeSelection::Group;
        if(TargetNodes.size() > 1 || handling == TargetNodeSelection::Group)
        {
            depthOfEffect = 0;
        }
        else if(!(depthOfEffect > 0 && depthOfEffect < depth - 1))
        {
            depthOfEffect = depth > 2 ? 1 : 0;
        }

        std::vector<std::vector<NodeId>> out;
        if(handling == TargetNodeSelection::Group)
        {
            out.push_back(TargetNodes);
            return out;
        }
        if(TargetNodes.size() == 1)
        {
            std::vector<NodeId> nodes = GetNodesAtEffectDepth(TargetNodes.front(), depthOfEffect);
            if(nodes.empty()) nodes = Tree->LeafNodes(TargetNodes.front());
            for(const NodeId& n : nodes) out.push_back({n});
            return out;
        }
        for(const NodeId& n : TargetNodes) out.push_back({n});
        return out;
    }

    void RenderWipeForTargets(const std::vector<NodeId>& targetNodes)
    {
        /*-------------------------------------------------*\
        | Leaves with their layout location, distinct       |
        \*-------------------------------------------------*/
        std::vector<LocatedLeaf> rendered;
        std::set<int> seen;
        for(const NodeId& t : targetNodes)
        {
            for(const NodeId& leaf : Tree->LeafNodes(t))
            {
                const ElementNode* e = Tree->Find(leaf);
                if(!e || !e->isLeaf) continue;
                int col = ColForLeaf(e->leafIndex);
                if(col < 0 || !seen.insert(col).second) continue;
                rendered.push_back({col, e->locX, e->locY});
            }
        }
        if(rendered.empty()) return;

        maxX = INT_MIN; maxY = INT_MIN; minX = INT_MAX; minY = INT_MAX;
        for(const LocatedLeaf& l : rendered)
        {
            maxX = std::max(maxX, l.x); maxY = std::max(maxY, l.y);
            minX = std::min(minX, l.x); minY = std::min(minY, l.y);
        }
        bufferWidth  = maxX - minX;
        bufferHeight = maxY - minY;
        midX = bufferWidth / 2;
        midY = bufferHeight / 2;

        Groups renderNodes;
        switch(direction)
        {
            case WipeDirection::DiagonalUp:
            case WipeDirection::DiagonalDown:
                renderNodes = GetRenderedDiagonal(rendered);
                break;
            case WipeDirection::Vertical:
            case WipeDirection::Horizontal:
                renderNodes = GetRenderedLRUD(rendered);
                break;
            case WipeDirection::Circle:
                renderNodes = GetRenderedCircle(rendered);
                break;
            case WipeDirection::Dimaond:
                renderNodes = GetRenderedDiamond(rendered);
                break;
            case WipeDirection::Burst:
                renderNodes = GetRenderedRectangle(rendered);
                break;
        }
        if(renderNodes.empty()) return;

        switch(wipeMovement)
        {
            case WipeMovement::Count:       RenderCount(renderNodes);       break;
            case WipeMovement::PulseLength: RenderPulseLength(renderNodes); break;
            case WipeMovement::Movement:    RenderMovement(renderNodes);    break;
        }
    }

    Groups Order(Groups groups, bool ascending) const
    {
        if(!ascending) std::reverse(groups.begin(), groups.end());
        return groups;
    }

    int GetMaxSteps(int cx, int cy) const
    {
        int s = (int)WipeDistance(cx, cy, maxX, maxY);
        s = std::max((int)WipeDistance(cx, cy, maxX, minY), s);
        s = std::max((int)WipeDistance(cx, cy, minX, minY), s);
        return std::max((int)WipeDistance(cx, cy, minX, maxY), s);
    }

    Groups GetRenderedCircle(const std::vector<LocatedLeaf>& nodes)
    {
        Groups groups;
        steps = (int)(WipeDistance(minX, minY, maxX, maxY) / 2);

        int cx = (int)((xOffsetProp + 100) / 2) * bufferWidth / 100 + minX;
        int cy = (100 - (int)((yOffsetProp + 100) / 2)) * bufferHeight / 100 + minY;
        int localSteps = GetMaxSteps(cx, cy);

        pulsePercent = (int)(bufferWidth * (pulsePercentProp / 100));
        if(wipeMovement == WipeMovement::Movement) localSteps += pulsePercent;

        for(int i = 0; i <= localSteps; i++)
        {
            std::vector<int> elements;
            for(const LocatedLeaf& n : nodes)
            {
                int loc = (int)WipeDistance(cx, cy, n.x, n.y);
                if(loc == i) elements.push_back(n.col);
            }
            groups.push_back(elements);
        }
        return Order(groups, !reverseDirection || wipeMovement == WipeMovement::Movement);
    }

    Groups GetRenderedDiamond(const std::vector<LocatedLeaf>& nodes)
    {
        Groups groups;
        steps = (int)(std::sqrt(std::pow((double)bufferWidth, 2) + std::pow((double)bufferHeight, 2)) / 1.5);

        int xOffset = (int)((xOffsetProp + 100) / 2);
        int yOffset = (int)((yOffsetProp + 100) / 2);

        int cx = xOffset * bufferWidth / 100 + minX;
        int cy = (100 - yOffset) * bufferHeight / 100 + minY;
        int localSteps = (int)(GetMaxSteps(cx, cy) * 1.41);

        xOffset = (int)(BankersRound(ScaleCurveToValue(xOffset, -bufferWidth, bufferWidth)) / 2);
        yOffset = (int)(BankersRound(ScaleCurveToValue(yOffset, bufferHeight, -bufferHeight)) / 2);

        pulsePercent = (int)(bufferWidth * (pulsePercentProp / 100));
        if(wipeMovement == WipeMovement::Movement) localSteps += pulsePercent;

        for(int i = 0; i <= localSteps; i++)
        {
            std::vector<int> elements;
            for(const LocatedLeaf& n : nodes)
            {
                /* Down/Left or Up/Right directions */
                int loc = (n.y - minY + yOffset) - (n.x - minX + xOffset) + (bufferWidth - bufferHeight) / 2;
                if(loc < 0) loc = -loc;
                if(loc == i &&
                   ((maxY - midY - yOffset - n.y) <= i && (maxX - midX - xOffset - n.x) <= i) &&
                   (n.y - minY - midY + yOffset) <= i && (n.x - minX - midX + xOffset) <= i)
                {
                    elements.push_back(n.col);
                }

                /* Down/Right or Up/Left directions */
                loc = (n.x + xOffset - minX + n.y + yOffset - minY) - (bufferWidth + bufferHeight) / 2;
                if(loc < 0) loc = -loc;
                if(loc == i &&
                   ((maxY - midY - n.y - yOffset) <= i && (maxX - midX - n.x - xOffset) <= i) &&
                   (n.y + yOffset - minY - midY) <= i && (n.x + xOffset - minX - midX) <= i)
                {
                    elements.push_back(n.col);
                }
            }
            groups.push_back(elements);
        }
        return Order(groups, !reverseDirection || wipeMovement == WipeMovement::Movement);
    }

    Groups GetRenderedRectangle(const std::vector<LocatedLeaf>& nodes)
    {
        Groups groups;
        steps = std::max(bufferWidth, bufferHeight) / 2;

        int xOffset = (int)((xOffsetProp + 100) / 2);
        int yOffset = (int)((yOffsetProp + 100) / 2);

        int cx = xOffset * bufferWidth / 100 + minX;
        int cy = yOffset * bufferHeight / 100 + minY;
        int localSteps = GetMaxSteps(cx, cy);

        xOffset = (int)BankersRound(ScaleCurveToValue(xOffset, -bufferWidth, bufferWidth)) / 2;
        yOffset = (int)BankersRound(ScaleCurveToValue(yOffset, bufferHeight, -bufferHeight)) / 2;

        pulsePercent = (int)(bufferWidth * (pulsePercentProp / 100));
        if(wipeMovement == WipeMovement::Movement) localSteps += pulsePercent;

        for(int i = 0; i <= localSteps; i++)
        {
            std::vector<int> elements;
            for(const LocatedLeaf& n : nodes)
            {
                int dy = maxY - midY - n.y - yOffset;
                int dx = maxX - midX - n.x - xOffset;

                /* Left and right sides of the burst */
                if(dy <= i && dy >= -i && (dx == i || dx == -i)) elements.push_back(n.col);

                /* Top and bottom sides of the burst */
                if(dx <= i && dx >= -i && (dy == i || dy == -i)) elements.push_back(n.col);
            }
            groups.push_back(elements);
        }
        return Order(groups, !reverseDirection || wipeMovement == WipeMovement::Movement);
    }

    Groups GetRenderedDiagonal(const std::vector<LocatedLeaf>& nodes)
    {
        Groups groups;
        steps = (int)(std::sqrt(std::pow((double)bufferWidth, 2) + std::pow((double)bufferHeight, 2)) * 1.41);
        pulsePercent = (int)(bufferWidth * (pulsePercentProp / 100));
        if(wipeMovement == WipeMovement::Movement) steps += pulsePercent;

        for(int i = 0; i <= steps; i++)
        {
            std::vector<int> elements;
            for(const LocatedLeaf& n : nodes)
            {
                if(reverseDirection || wipeMovement == WipeMovement::Movement)
                {
                    if(direction == WipeDirection::DiagonalUp)
                    {
                        if(n.x - minX + n.y - minY == steps - i) elements.push_back(n.col);
                    }
                    else
                    {
                        if((n.y - minY) - (n.x - minX) + bufferWidth == i) elements.push_back(n.col);
                    }
                }
                else
                {
                    if(direction == WipeDirection::DiagonalUp)
                    {
                        if((n.x - minX) - (n.y - minY) + bufferHeight == i) elements.push_back(n.col);
                    }
                    else
                    {
                        if((n.x - minX) + (n.y - minY) == i) elements.push_back(n.col);
                    }
                }
            }
            groups.push_back(elements);
        }
        return groups;
    }

    Groups GetRenderedLRUD(const std::vector<LocatedLeaf>& nodes)
    {
        Groups groups;
        steps = 0;

        pulsePercent = direction == WipeDirection::Vertical
            ? (int)(bufferHeight * (pulsePercentProp / 100))
            : (int)(bufferWidth * (pulsePercentProp / 100));

        if(direction == WipeDirection::Vertical)   steps = bufferHeight;
        if(direction == WipeDirection::Horizontal) steps = bufferWidth;

        if(wipeMovement == WipeMovement::Movement) steps += pulsePercent;

        for(int i = 0; i <= steps; i++)
        {
            std::vector<int> elements;
            for(const LocatedLeaf& n : nodes)
            {
                if(direction == WipeDirection::Vertical)
                {
                    if(bufferHeight - (n.y - minY) == i) elements.push_back(n.col);
                }
                else
                {
                    if(bufferWidth - (n.x - minX) == i) elements.push_back(n.col);
                }
            }
            groups.push_back(elements);
        }
        return Order(groups, reverseDirection || wipeMovement == WipeMovement::Movement);
    }

    /*-----------------------------------------------------*\
    | Emit PulseRenderer segments for one LED at an offset  |
    \*-----------------------------------------------------*/
    void EmitSegs(int col, const std::vector<PulseSeg>& segs, double offsetMs)
    {
        std::vector<int> cols = {col};
        for(const PulseSeg& s : segs)
        {
            AddIntentLeaves(cols, offsetMs + s.startMs, s.durMs, s.c0, s.c1, s.i0, s.i1);
        }
    }

    /* PulseRenderer.GenerateStartingStaticPulse for each intent */
    void EmitStartingStatic(int col, const std::vector<PulseSeg>& segs, double offsetMs)
    {
        std::vector<int> cols = {col};
        for(const PulseSeg& s : segs)
        {
            double start = offsetMs + s.startMs;
            if(start <= 0) continue;
            if(s.i0 > 0) AddIntentLeaves(cols, 0, start, s.c0, s.c0, s.i0, s.i0);
        }
    }

    /* PulseRenderer.GenerateExtendedStaticPulse for each intent */
    void EmitExtendedStatic(int col, const std::vector<PulseSeg>& segs, double offsetMs)
    {
        std::vector<int> cols = {col};
        for(const PulseSeg& s : segs)
        {
            double end = offsetMs + s.startMs + s.durMs;
            if(end >= TimeSpanMs) continue;
            if(s.i1 > 0) AddIntentLeaves(cols, end, TimeSpanMs - end, s.c1, s.c1, s.i1, s.i1);
        }
    }

    double PositionWithinGroup(double effectTime, double segmentPulse, int passes) const
    {
        double p = 1.0 / (TimeSpanMs - segmentPulse) * effectTime;
        if(colorPerCount) p = std::fmod(p * passes, 1.0);
        if(!std::isfinite(p)) p = 0;
        return p;
    }

    void RenderPulseLength(const Groups& renderNodes)
    {
        double effectTime   = 0;
        double intervals    = (double)pulseTime / renderNodes.size();
        double intervalTime = std::max(TruncTicks(intervals), 5.0);
        double segmentPulse = pulseTime;

        std::vector<PulseSeg> wholeSegs = PulseSegments(curve, gradient, segmentPulse);

        while(effectTime < TimeSpanMs)
        {
            for(const std::vector<int>& item : renderNodes)
            {
                if(Cancelled()) return;
                if(!item.empty())
                {
                    if(colorHandling == ColorHandling::GradientThroughWholeEffect)
                    {
                        for(int col : item) EmitSegs(col, wholeSegs, effectTime);
                    }
                    else
                    {
                        double pos = PositionWithinGroup(effectTime, segmentPulse, passCount);
                        std::vector<PulseSeg> segs = PulseSegments(curve, ColorGradient(gradient.GetColorAt(pos)), segmentPulse);
                        for(int col : item) EmitSegs(col, segs, effectTime);
                    }
                }
                effectTime += intervalTime;
                if(effectTime >= TimeSpanMs) return;
            }
        }
    }

    void RenderCount(const Groups& renderNodes)
    {
        int passes = std::max(passCount, 1);
        double effectTime   = 0;
        double count        = (double)renderNodes.size();
        double pulseSegment = (TimeSpanMs * ((pulsePercentProp * ((double)steps / count)) / 100)) / passes;
        double intervalTime = TruncTicks((TimeSpanMs - pulseSegment) / (count * passes));
        double segmentPulse = TruncTicks(pulseSegment);

        std::vector<PulseSeg> wholeSegs = PulseSegments(curve, gradient, segmentPulse);

        for(int pass = 0; pass < passes; pass++)
        {
            for(const std::vector<int>& item : renderNodes)
            {
                if(Cancelled()) return;
                if(!item.empty())
                {
                    std::vector<PulseSeg> segs;
                    if(colorHandling == ColorHandling::GradientThroughWholeEffect)
                    {
                        segs = wholeSegs;
                    }
                    else
                    {
                        double pos = PositionWithinGroup(effectTime, segmentPulse, passes);
                        segs = PulseSegments(curve, ColorGradient(gradient.GetColorAt(pos)), segmentPulse);
                    }

                    for(int col : item)
                    {
                        EmitSegs(col, segs, effectTime);
                        if(wipeOff && pass == 0) EmitStartingStatic(col, segs, effectTime);
                        if(wipeOn && pass == passes - 1) EmitExtendedStatic(col, segs, effectTime);
                    }
                }
                effectTime += intervalTime;
            }
        }
    }

    void RenderMovement(const Groups& renderNodes)
    {
        struct WipeClass
        {
            int     elementIndex;
            double  startTime;
            double  duration;
            int     reverseColorDirection = 0;
        };

        double previousMovement = 2.0;
        double startTime = 0;
        int    intervals = (int)std::ceil(TimeSpanMs / timeInterval);
        int    burst     = direction != WipeDirection::DiagonalUp ? 0 : pulsePercent - 1;
        int    count     = (int)renderNodes.size();

        std::vector<WipeClass> renderElements;
        for(int i = 0; i < intervals; i++)
        {
            double position = (double)100 / intervals * i;
            double movement = movementCurve.GetValue(position) / 100;
            if(previousMovement != movement)
            {
                if(!renderElements.empty()) renderElements.back().duration = startTime - renderElements.back().startTime;

                WipeClass wc;
                wc.elementIndex = (int)((count - 1) * movement);
                wc.startTime    = startTime;
                wc.duration     = TimeSpanMs - startTime;
                if(reverseColorDir)
                {
                    wc.reverseColorDirection = previousMovement < movement ? 0 : 1;
                }
                renderElements.push_back(wc);
            }
            previousMovement = movement;
            startTime += timeInterval;
        }

        double pos = ((double)100 / pulsePercent) / 100;
        for(const WipeClass& wipeNode : renderElements)
        {
            for(int i = 0; i < pulsePercent; i++)
            {
                double position = wipeNode.reverseColorDirection - pos * i;
                if(position < 0) position = -position;
                Color  color      = gradient.GetColorAt(position);
                double curveValue = curve.GetValue(position * 100) / 100;

                int idx = wipeNode.elementIndex - i + burst;
                if(wipeNode.elementIndex - i >= 0 && idx < count)
                {
                    if(Cancelled()) return;
                    if(curveValue <= 0) continue;
                    AddIntentLeaves(renderNodes[idx], wipeNode.startTime, wipeNode.duration, color, color, curveValue, curveValue);
                }
            }
        }
    }
};

SEQ_REGISTER_EFFECT(FxWipe, "Wipe", "Wipe", "Basic Lighting", 140, 220, 255,
                    "Will wipe a colour gradient in a given direction across the elements.")

}
