/*---------------------------------------------------------*\
| FxAlternating.cpp                                         |
|                                                           |
|   Port of Vixen 3 VixenModules.Effect.Alternating:        |
|   groups of elements cycle through a list of colour       |
|   gradient / brightness curve pairs, either on a fixed    |
|   time interval or at the marks of a mark collection.     |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace Seq
{

namespace
{

enum AlternatingMode
{
    AltTimeInterval   = 0,
    AltMarkCollection = 1
};

/*---------------------------------------------------------*\
| GradientLevelPair item schema                             |
\*---------------------------------------------------------*/
void GradientLevelPairSchema(PropertySchema& s)
{
    s.Gradient("ColorGradient", "Colour Gradient", "Colour", ColorGradient(Colors::White));
    s.CurveP("Curve", "Brightness", "Colour", Curve(Curve::Type::Flat100));
}

BagPtr MakePair(const Color& c)
{
    auto sub = std::make_shared<PropertySchema>();
    GradientLevelPairSchema(*sub);
    auto bag = std::make_shared<PropertyBag>(sub);
    bag->Set("ColorGradient", ColorGradient(c));
    bag->Set("Curve", Curve(Curve::Type::Flat100));
    return bag;
}

/*---------------------------------------------------------*\
| IMarkCollection.MarksInclusiveOfTime, with Vixen's        |
| "first collection" fallback when no collection is set.    |
\*---------------------------------------------------------*/
const MarkCollection* ResolveMarks(const RenderContext& ctx, const std::string& id)
{
    const MarkCollection* mc = ctx.FindMarks(id);
    if(!mc && !ctx.marks.empty()) mc = &ctx.marks.front();
    return mc;
}

std::vector<Mark> MarksInclusiveOfTime(const MarkCollection& mc, double start, double end)
{
    std::vector<Mark> sorted = mc.marks;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Mark& a, const Mark& b) { return a.startMs < b.startMs; });
    std::vector<Mark> out;
    for(const Mark& m : sorted)
    {
        if(m.startMs + m.durationMs < start) continue;
        if(m.startMs > end) break;
        out.push_back(m);
    }
    return out;
}

}

class FxAlternating : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        /*-------------------------------------------------*\
        | Configuration                                     |
        \*-------------------------------------------------*/
        s.Enum("AlternatingMode", "Timing Source", "Configuration", AltTimeInterval,
               {"Time Interval", "Mark Collection"}).description = "Selects what source is used to determine change.";

        PropDesc& mc = s.MarkCollection("MarkCollectionId", "Mark Collection", "Configuration");
        mc.description = "Mark collection whose marks trigger each change.";
        mc.visible = [](const PropertyBag& b) { return b.I("AlternatingMode") == AltMarkCollection; };

        PropDesc& st = s.Bool("EnableStatic", "Static Effect", "Configuration", false);
        st.description = "Indicates that the effect should be the same on all elements.";
        st.visible = [](const PropertyBag& b) { return b.I("AlternatingMode") == AltTimeInterval; };

        s.Int("GroupLevel", "Group Level", "Configuration", 1, 1, 5000).description =
            "Controls the grouping together of elements that will be in the same state.";

        PropDesc& iv = s.Int("Interval", "Change Interval", "Configuration", 500, 0, 10000);
        iv.description = "Specifies how often the effect should switch in milliseconds.";
        iv.visible = [](const PropertyBag& b) { return b.I("AlternatingMode") == AltTimeInterval && !b.B("EnableStatic"); };

        PropDesc& sk = s.Int("IntervalSkipCount", "Colour Offset", "Configuration", 1, 1, 10);
        sk.description = "Controls the offset into the colour list for the alternate state in the effect. "
                         "One is the default and would shift the colours back and forth by one.";
        sk.visible = [](const PropertyBag& b) { return !b.B("EnableStatic"); };

        /*-------------------------------------------------*\
        | Colour                                            |
        \*-------------------------------------------------*/
        PropDesc& cl = s.ObjectList("Colors", "Gradients", "Colour", "Colour & Brightness", GradientLevelPairSchema);
        cl.description = "Controls the colour gradient and brightness curve that are associated together "
                         "to provide the colour(s) for the effect.";
        BagList defList;
        defList.items.push_back(MakePair(Colors::Red));
        defList.items.push_back(MakePair(Colors::Lime));
        cl.def = defList;

        /*-------------------------------------------------*\
        | Depth                                             |
        \*-------------------------------------------------*/
        s.Bool("EnableDepth", "Effect Depth", "Depth", false).description =
            "Controls whether each individual element is alternated independently or controlled by the depth of the effect.";

        PropDesc& dp = s.Int("DepthOfEffect", "Levels Deep", "Depth", 0, 0, 20);
        dp.description = "Indicates how many levels deep the effect should be grouped.";
        dp.visible = [](const PropertyBag& b) { return b.B("EnableDepth"); };
    }

protected:
    /*-----------------------------------------------------*\
    | GetNodesToRenderOn                                    |
    \*-----------------------------------------------------*/
    std::vector<NodeId> NodesToRenderOn() const
    {
        auto leaves = [&]()
        {
            std::vector<NodeId> out;
            std::set<NodeId> seen;
            for(const NodeId& t : TargetNodes)
            {
                for(const NodeId& l : Tree->LeafNodes(t))
                {
                    if(seen.insert(l).second) out.push_back(l);
                }
            }
            return out;
        };

        std::vector<NodeId> render = TargetNodes;
        if(!P->B("EnableDepth"))
        {
            render = leaves();
        }
        else
        {
            /*---------------------------------------------*\
            | TargetNodesChanged: a depth past the tree     |
            | resets to 0. Vixen's GetMaxChildDepth counts  |
            | a leaf as 1; the framework's MaxChildDepth    |
            | counts it as 0, so Vixen's "MaxChildDepth - 1"|
            | is the framework value itself.                |
            \*---------------------------------------------*/
            int depth = P->I("DepthOfEffect");
            if(!TargetNodes.empty() && depth > Tree->MaxChildDepth(TargetNodes.front())) depth = 0;

            for(int i = 0; i < depth; i++)
            {
                std::vector<NodeId> next;
                std::set<NodeId> seen;
                for(const NodeId& n : render)
                {
                    const ElementNode* e = Tree->Find(n);
                    if(!e) continue;
                    for(const NodeId& c : e->children)
                    {
                        if(seen.insert(c).second) next.push_back(c);
                    }
                }
                render = next;
            }
        }

        if(render.empty()) render = leaves();
        return render;
    }

    void DoRender() override
    {
        const BagList& colors = P->L("Colors");
        int colorCount = (int)colors.items.size();
        if(colorCount == 0) return;

        std::vector<NodeId> nodes = NodesToRenderOn();

        int    group     = std::max(1, P->I("GroupLevel"));
        int    skip      = P->I("IntervalSkipCount");
        int    mode      = P->I("AlternatingMode");
        int    interval  = P->I("Interval");
        bool   isStatic  = P->B("EnableStatic");

        int    intervals = 1;
        int    gradientLevelItem = 0;
        int    startIndexOffset  = 0;
        double intervalTime = TimeSpanMs;
        std::vector<double> markInterval;

        if(mode == AltMarkCollection)
        {
            const MarkCollection* mc = ResolveMarks(*Ctx, P->S("MarkCollectionId"));
            if(mc)
            {
                for(const Mark& m : MarksInclusiveOfTime(*mc, Ctx->startMs, Ctx->startMs + TimeSpanMs))
                {
                    markInterval.push_back(m.startMs - Ctx->startMs);
                }
            }
            markInterval.push_back(TimeSpanMs);
            intervals = (int)markInterval.size();
        }
        else if(!isStatic)
        {
            /* Vixen divides by Interval; a zero interval would throw there */
            if(interval > 0)
            {
                intervals = (int)std::ceil(TimeSpanMs / interval);
                if(intervals >= 1) intervalTime = interval;
            }
        }

        /* Group the render nodes: index / group */
        std::vector<std::vector<NodeId>> groups;
        for(size_t i = 0; i < nodes.size(); i++)
        {
            size_t g = i / (size_t)group;
            if(g >= groups.size()) groups.emplace_back();
            groups[g].push_back(nodes[i]);
        }

        double startTime = 0;
        for(int i = 0; i < intervals; i++)
        {
            if(Cancelled()) return;
            if(mode == AltMarkCollection) intervalTime = markInterval[i] - startTime;

            for(const std::vector<NodeId>& elementGroup : groups)
            {
                const BagPtr& glp = colors.items[gradientLevelItem];
                if(glp)
                {
                    for(const NodeId& element : elementGroup)
                    {
                        RenderElement(*glp, startTime, intervalTime - 1, element);
                    }
                }
                gradientLevelItem = (gradientLevelItem + 1) % colorCount;
            }

            startIndexOffset  = ((skip + startIndexOffset) % colorCount + colorCount) % colorCount;
            gradientLevelItem = startIndexOffset;

            startTime = mode == AltTimeInterval ? startTime + intervalTime : markInterval[i];
        }
    }

private:
    void RenderElement(const PropertyBag& glp, double startMs, double durMs, const NodeId& element)
    {
        if(durMs <= 0) return;
        AddPulse(element, startMs, durMs, glp.Cv("Curve"), glp.G("ColorGradient"));
    }
};

SEQ_REGISTER_EFFECT(FxAlternating, "Alternating", "Alternating", "Basic Lighting", 255, 140, 60,
                    "Sets the target elements to an alternating output level and/or colour.")

}
