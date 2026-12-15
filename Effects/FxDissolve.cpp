/*---------------------------------------------------------*\
| FxDissolve.cpp                                            |
|                                                           |
|   Port of Vixen 3 VixenModules.Effect.Dissolve: elements  |
|   (or groups of elements) appear or disappear over time,  |
|   randomly or sequentially, following a density curve or  |
|   the marks of a mark collection.                         |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <set>

namespace Seq
{

namespace
{

enum DissolveModeE
{
    DisTimeInterval   = 0,
    DisMarkCollection = 1
};

enum DissolveMarkTypeE
{
    DisPerMark          = 0,
    DisPerMarkFill      = 1,
    DisPerMarkDissolve  = 2,
    DisMarkLabelValue   = 3,
    DisMarkLabelPixels  = 4
};

/*---------------------------------------------------------*\
| GradientLevelPair item schema                             |
\*---------------------------------------------------------*/
void DissolveGradientLevelPairSchema(PropertySchema& s)
{
    s.Gradient("ColorGradient", "Colour Gradient", "Colour", ColorGradient(Colors::White));
    s.CurveP("Curve", "Brightness", "Colour", Curve(Curve::Type::Flat100));
}

BagPtr DissolveMakePair(const Color& c)
{
    auto sub = std::make_shared<PropertySchema>();
    DissolveGradientLevelPairSchema(*sub);
    auto bag = std::make_shared<PropertyBag>(sub);
    bag->Set("ColorGradient", ColorGradient(c));
    bag->Set("Curve", Curve(Curve::Type::Flat100));
    return bag;
}

/*---------------------------------------------------------*\
| IMarkCollection.MarksInclusiveOfTime                      |
\*---------------------------------------------------------*/
std::vector<Mark> DissolveMarksInclusive(const MarkCollection& mc, double start, double end)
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

/*---------------------------------------------------------*\
| int.TryParse (NumberStyles.Integer, invariant): optional  |
| surrounding whitespace and a leading sign; 0 on failure.  |
\*---------------------------------------------------------*/
int DissolveTryParseInt(const std::string& s)
{
    size_t i = 0, n = s.size();
    while(i < n && std::isspace((unsigned char)s[i])) i++;
    while(n > i && std::isspace((unsigned char)s[n - 1])) n--;
    if(i >= n) return 0;
    bool neg = false;
    if(s[i] == '+' || s[i] == '-') { neg = s[i] == '-'; i++; }
    if(i >= n) return 0;
    long long v = 0;
    for(; i < n; i++)
    {
        if(!std::isdigit((unsigned char)s[i])) return 0;
        v = v * 10 + (s[i] - '0');
        if(v > (long long)INT_MAX + 1) return 0;
    }
    if(neg) v = -v;
    if(v > INT_MAX || v < INT_MIN) return 0;
    return (int)v;
}

/* (int)Math.Ceiling(x), saturating like .NET 9+ conversions */
int DissolveCeilInt(double x)
{
    if(std::isnan(x)) return 0;
    double c = std::ceil(x);
    if(c >= (double)INT_MAX) return INT_MAX;
    if(c <= (double)INT_MIN) return INT_MIN;
    return (int)c;
}

struct DissolveClass
{
    int     ElementIndex = 0;
    int     ColorIndex   = 0;
    double  StartTime    = 0;
    double  Duration     = 0;
    double  EndTime      = 0;
};

struct TempClass
{
    int     ElementIndex = 0;
    int     ColorIndex   = 0;
};

}

class FxDissolve : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        /*-------------------------------------------------*\
        | Configuration                                     |
        \*-------------------------------------------------*/
        s.Enum("DissolveMode", "Timing Source", "Configuration", DisTimeInterval,
               {"Effect Duration", "Mark Collection"}).description = "Selects what source is used to determine change.";

        PropDesc& mc = s.MarkCollection("MarkCollectionId", "Mark Collection", "Configuration");
        mc.description = "The Mark Collection to align changes to the Dissolve pattern.";
        mc.visible = [](const PropertyBag& b) { return b.I("DissolveMode") == DisMarkCollection; };

        PropDesc& dc = s.CurveP("DissolveCurve", "Density", "Configuration", Curve(std::vector<double>{100.0, 0.0}, std::vector<double>{0.0, 100.0}));
        dc.description = "Adjust the density of the elements.";
        dc.visible = [](const PropertyBag& b)
        {
            return b.I("DissolveMarkType") == DisPerMark || b.I("DissolveMode") == DisTimeInterval;
        };

        PropDesc& mt = s.Enum("DissolveMarkType", "Mark Type", "Configuration", DisPerMark,
                              {"Per Mark", "Per Mark Fill", "Per Mark Dissolve", "Mark Label Value - %", "Mark Label Value - Elements"});
        mt.description = "Can use the Marks to determine how the effect is rendered.";
        mt.visible = [](const PropertyBag& b) { return b.I("DissolveMode") == DisMarkCollection; };

        PropDesc& gl = s.Int("GroupLevel", "Group Level", "Configuration", 1, 1, 50000);
        gl.description = "Controls the grouping together of elements that will be in the same state.";
        gl.visible = [](const PropertyBag& b)
        {
            int t = b.I("DissolveMarkType");
            return b.I("DissolveMode") != DisMarkCollection || !b.B("ColorPerStep") ||
                   (t != DisPerMarkFill && t != DisPerMarkDissolve);
        };

        PropDesc& sn = s.Int("StartingNode", "Starting Element", "Configuration", 1, 1, 50000);
        sn.description = "Starting location where the Dissolve or Fill will commence from.";
        sn.visible = [](const PropertyBag& b) { return !b.B("RandomDissolve"); };

        s.Bool("RandomDissolve", "Random Dissolve", "Configuration", true).description =
            "Generates a random or sequential Dissolve.";

        PropDesc& fl = s.Bool("DissolveFlip", "Dissolve Flip", "Configuration", true);
        fl.description = "Flips the direction of the sequential dissolve.";
        fl.visible = [](const PropertyBag& b) { return !b.B("RandomDissolve"); };

        PropDesc& bd = s.Bool("BothDirections", "Both Directions", "Configuration", false);
        bd.description = "Dissolves or fills the element in both directions one after another.";
        bd.visible = [](const PropertyBag& b) { return !b.B("RandomDissolve"); };

        PropDesc& dt = s.Bool("DirectionsTogether", "Directions Together", "Configuration", false);
        dt.description = "Dissolves or fills the element in both directions at the same time.";
        dt.visible = [](const PropertyBag& b) { return !b.B("RandomDissolve") && b.B("BothDirections"); };

        /*-------------------------------------------------*\
        | Colour                                            |
        \*-------------------------------------------------*/
        PropDesc& cl = s.ObjectList("Colors", "Gradients", "Color", "Colour & Brightness", DissolveGradientLevelPairSchema);
        cl.description = "The colour gradient and brightness curve pairs the elements are drawn with.";
        BagList defList;
        defList.items.push_back(DissolveMakePair(Colors::White));
        cl.def = defList;

        s.Bool("ColorPerStep", "Color Per Step", "Color", true).description =
            "When enabled the colour will change for each step variation.";
        s.Bool("RandomColor", "Random Color Order", "Color", true).description =
            "Generates colours in a random order from the colour collection.";
        s.Bool("GroupColors", "Group Colors", "Color", false).description =
            "Each element will have all colours generated in parallel.";

        /*-------------------------------------------------*\
        | Depth                                             |
        \*-------------------------------------------------*/
        PropDesc& ed = s.Bool("EnableDepth", "Effect Depth", "Depth", false);
        ed.description = "Controls whether each individual element is dissolved independently or controlled by the depth of the effect.";
        ed.visible = [](const PropertyBag& b)
        {
            int t = b.I("DissolveMarkType");
            return !b.B("ColorPerStep") || (t != DisPerMarkFill && t != DisPerMarkDissolve);
        };

        PropDesc& dp = s.Int("DepthOfEffect", "Levels Deep", "Depth", 1, 0, 20);
        dp.description = "Indicates how many levels deep the effect should be grouped.";
        dp.visible = [](const PropertyBag& b) { return b.B("EnableDepth"); };
    }

protected:
    void DoRender() override
    {
        /*-------------------------------------------------*\
        | Properties                                        |
        \*-------------------------------------------------*/
        const BagList& colorList = P->L("Colors");
        colors.clear();
        for(const BagPtr& b : colorList.items)
        {
            if(!b) continue;
            colors.push_back({b->G("ColorGradient"), b->Cv("Curve")});
        }
        if(colors.empty()) return;

        mode               = P->I("DissolveMode");
        markType           = P->I("DissolveMarkType");
        dissolveCurve      = P->Cv("DissolveCurve");
        groupLevel         = std::max(1, P->I("GroupLevel"));
        startingNodeProp   = std::max(1, P->I("StartingNode"));
        randomDissolve     = P->B("RandomDissolve");
        dissolveFlip       = P->B("DissolveFlip");
        bothDirections     = P->B("BothDirections");
        directionsTogether = P->B("DirectionsTogether");
        colorPerStep       = P->B("ColorPerStep");
        randomColor        = P->B("RandomColor");
        groupColors        = P->B("GroupColors");

        /*-------------------------------------------------*\
        | _PreRender                                        |
        \*-------------------------------------------------*/
        std::vector<NodeId> renderNodes = GetNodesToRenderOn();
        int groupSize = groupLevel;
        hasMarks = false;
        marks.clear();

        if(mode == DisMarkCollection)
        {
            SetupMarks();
            if((markType == DisPerMarkFill || markType == DisPerMarkDissolve) && colorPerStep)
            {
                int nodeCount = (int)renderNodes.size();
                int marksPerCount = !hasMarks || marks.size() <= 1 ? 1 : (int)marks.size() - 1;
                int nodesPerGroup = directionsTogether && bothDirections
                    ? nodeCount / marksPerCount / 2
                    : nodeCount / marksPerCount;
                /* Vixen divides by zero here; one node per group instead */
                groupSize = std::max(1, nodesPerGroup);
            }
        }

        elements.clear();
        for(size_t i = 0; i < renderNodes.size(); i++)
        {
            size_t g = i / (size_t)groupSize;
            if(g >= elements.size()) elements.emplace_back();
            elements[g].push_back(renderNodes[i]);
        }

        totalNodes = (int)elements.size();
        pixels = 0;
        nodes.clear();
        tempNodes.clear();
        live.clear();
        renderElements.clear();

        InitializeDissolveClasses(1);
        RenderNode();
    }

private:
    struct Pair
    {
        ColorGradient   gradient;
        Curve           curve;
    };

    static constexpr int timeInterval = 25;

    std::vector<Pair>   colors;
    int     mode               = DisTimeInterval;
    int     markType           = DisPerMark;
    Curve   dissolveCurve;
    int     groupLevel         = 1;
    int     startingNodeProp   = 1;
    bool    randomDissolve     = true;
    bool    dissolveFlip       = true;
    bool    bothDirections     = false;
    bool    directionsTogether = false;
    bool    colorPerStep       = true;
    bool    randomColor        = true;
    bool    groupColors        = false;

    bool                hasMarks = false;   /* _marks != null */
    std::vector<Mark>   marks;
    int                 pixels     = 0;
    int                 totalNodes = 0;
    std::vector<TempClass>      tempNodes;
    std::vector<TempClass>      nodes;
    std::vector<DissolveClass>  live;            /* _elements       */
    std::vector<DissolveClass>  renderElements;
    std::vector<std::vector<NodeId>> elements;  /* grouped render nodes */

    /*-----------------------------------------------------*\
    | GetNodesToRenderOn                                    |
    \*-----------------------------------------------------*/
    std::vector<NodeId> GetNodesToRenderOn() const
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

        /*-------------------------------------------------*\
        | NormalizeDepthOfEffect: Vixen's GetMaxChildDepth  |
        | counts a leaf as 1, the framework's as 0, so the  |
        | Vixen limit "maximumDepth - 1" is ours unchanged. |
        \*-------------------------------------------------*/
        int depth = P->I("DepthOfEffect");
        int maxDepth = INT_MAX;
        for(const NodeId& t : TargetNodes) maxDepth = std::min(maxDepth, Tree->MaxChildDepth(t));
        if(maxDepth == INT_MAX) maxDepth = 0;
        if(depth < 0 || depth > maxDepth) depth = 0;

        std::vector<NodeId> render = TargetNodes;
        if(!P->B("EnableDepth") || depth == 0)
        {
            render = leaves();
        }
        else
        {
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

    /*-----------------------------------------------------*\
    | SetupMarks (with the first-collection fallback)       |
    \*-----------------------------------------------------*/
    void SetupMarks()
    {
        const MarkCollection* mc = Ctx->FindMarks(P->S("MarkCollectionId"));
        if(!mc && !Ctx->marks.empty()) mc = &Ctx->marks.front();
        if(!mc) return;
        hasMarks = true;
        marks = DissolveMarksInclusive(*mc, Ctx->startMs, Ctx->startMs + TimeSpanMs);
    }

    /*-----------------------------------------------------*\
    | InitializeDissolveClasses                             |
    \*-----------------------------------------------------*/
    void InitializeDissolveClasses(int intervals)
    {
        nodes.clear();
        tempNodes.clear();
        int colorCount   = (int)colors.size();
        int startingNode = startingNodeProp - 1;
        int backwardsNode = startingNode - 1;
        std::vector<int> elementIndex;
        for(int node = 0; node < totalNodes; node++) elementIndex.push_back(node);

        int colorIndex = 0;
        for(int x = 0; x < totalNodes; x++)
        {
            int currentNode;
            if(randomDissolve)
            {
                int currentIndex = Rand.Next(0, (int)elementIndex.size());
                currentNode = elementIndex[currentIndex];
                elementIndex.erase(elementIndex.begin() + currentIndex);
            }
            else
            {
                if(startingNode < 0) startingNode = 0;
                if(backwardsNode < 0) backwardsNode = totalNodes - 1;
                if(bothDirections)
                {
                    if(x % 2 == 0)
                    {
                        currentNode = backwardsNode % totalNodes;
                        backwardsNode--;
                    }
                    else
                    {
                        currentNode = startingNode % totalNodes;
                        startingNode++;
                    }
                }
                else
                {
                    currentNode = startingNode % totalNodes;
                    startingNode++;
                }
            }

            if(markType == DisPerMark && colorPerStep && mode == DisMarkCollection)
            {
                if(randomColor)
                {
                    if(x == 0) colorIndex = Rand.Next(0, colorCount);
                }
                else
                {
                    colorIndex = intervals % colorCount;
                }
            }
            else
            {
                colorIndex = randomColor ? Rand.Next(0, colorCount) : currentNode % colorCount;
            }

            nodes.push_back({currentNode, colorIndex});
        }

        if(!dissolveFlip) std::reverse(nodes.begin(), nodes.end());
    }

    void CopyElements()
    {
        renderElements.insert(renderElements.end(), live.begin(), live.end());
        live.clear();
    }

    /*-----------------------------------------------------*\
    | RenderNode                                            |
    \*-----------------------------------------------------*/
    void RenderNode()
    {
        const double timeSpan = TimeSpanMs;
        double intervalTime = timeSpan;
        std::vector<double> markInterval;
        std::vector<std::string> markPercentage;
        int pixelCount = (int)nodes.size();
        double startTime = 0;
        int intervals;
        double interval = 1;
        int totalPixelCount = 0;
        bool perMarkMode = mode == DisMarkCollection && markType == DisPerMark;

        if(mode == DisMarkCollection)
        {
            if(hasMarks)
            {
                for(const Mark& m : marks)
                {
                    markInterval.push_back(m.startMs - Ctx->startMs);
                    markPercentage.push_back(m.text);
                }
            }
            markInterval.push_back(timeSpan);
            intervals = (int)markInterval.size();
            if(markType != DisPerMark) intervals--;
        }
        else
        {
            intervals = (int)std::ceil(timeSpan / timeInterval);
            if(intervals >= 1) intervalTime = timeInterval;
        }

        double endTime = timeSpan;
        for(int i = 0; i < intervals; i++)
        {
            if(Cancelled()) return;

            if(perMarkMode)
            {
                interval = (markInterval[i] - startTime) / timeInterval;
                endTime  = markInterval[i];
            }

            for(int j = 0; j < interval; j++)
            {
                double position = mode == DisTimeInterval || markType != DisPerMark
                    ? (double)100 / intervals * i
                    : 100 / interval * j;

                /*-----------------------------------------*\
                | Number of pixels to add or remove         |
                \*-----------------------------------------*/
                if(mode == DisMarkCollection && markType != DisPerMark)
                {
                    switch(markType)
                    {
                        case DisMarkLabelValue:
                        {
                            int percentage = DissolveTryParseInt(markPercentage[i]);
                            pixels = DissolveCeilInt((double)pixelCount * percentage / 100) - totalPixelCount;
                            break;
                        }
                        case DisMarkLabelPixels:
                        {
                            int px = DissolveTryParseInt(markPercentage[i]);
                            pixels = DissolveCeilInt((double)px) - totalPixelCount;
                            break;
                        }
                        case DisPerMarkFill:
                            pixels = !colorPerStep
                                ? DissolveCeilInt((double)pixelCount / (intervals - 1) * (i + 1)) - totalPixelCount
                                : 1;
                            break;
                        case DisPerMarkDissolve:
                            if(colorPerStep)
                            {
                                pixels = i == 0 ? (int)marks.size() - 1 : -1;
                            }
                            else
                            {
                                pixels = DissolveCeilInt((double)pixelCount / (intervals - 1) * (intervals - i - 1)) - totalPixelCount;
                            }
                            break;
                    }
                }
                else
                {
                    pixels = DissolveCeilInt(pixelCount * dissolveCurve.GetValue(position) / 100) - totalPixelCount;
                }

                int together = 1;
                int bothTogether = 1;
                if(colorPerStep)
                {
                    if(mode == DisMarkCollection)
                    {
                        if(markType == DisPerMark && bothDirections && directionsTogether)
                        {
                            together = 2;
                            bothTogether = 2;
                        }
                        else if(markType == DisPerMarkFill || markType == DisPerMarkDissolve)
                        {
                            together = 1;
                            bothTogether = bothDirections && !randomDissolve && directionsTogether ? 2 : together;
                        }
                        pixels = pixels / together;
                    }
                    else
                    {
                        if(!bothDirections)
                        {
                            together = 1;
                            bothTogether = together;
                        }
                        else
                        {
                            together = !directionsTogether && bothDirections ? 1 : 2;
                            bothTogether = together;
                        }
                        pixels = pixels / together;
                    }
                }
                else
                {
                    together = !directionsTogether && bothDirections ? 1 : 2;
                    bothTogether = together;
                    pixels = pixels / together;
                }

                if(pixels >= 0)
                {
                    /* Adds displayed pixels */
                    for(int pixel = 0; pixel < pixels; pixel++)
                    {
                        for(int k = 0; k < bothTogether; k++)
                        {
                            if(nodes.empty()) break;
                            totalPixelCount++;

                            DissolveClass m;
                            m.StartTime    = startTime;
                            m.EndTime      = endTime;
                            m.Duration     = endTime - startTime;
                            m.ColorIndex   = nodes[0].ColorIndex;
                            m.ElementIndex = nodes[0].ElementIndex;
                            live.push_back(m);

                            if(randomDissolve) tempNodes.push_back(nodes[0]);
                            else               tempNodes.insert(tempNodes.begin(), nodes[0]);

                            nodes.erase(nodes.begin());
                        }
                    }
                }
                else
                {
                    /* Removes displayed pixels */
                    for(int pixel = 0; pixel < -pixels; pixel++)
                    {
                        for(int k = 0; k < bothTogether; k++)
                        {
                            if(tempNodes.empty()) break;
                            totalPixelCount--;

                            for(size_t ii = 0; ii < live.size(); ii++)
                            {
                                if(live[ii].ElementIndex == tempNodes[0].ElementIndex &&
                                   live[ii].StartTime + live[ii].Duration > startTime)
                                {
                                    DissolveClass m;
                                    m.Duration     = startTime - live[ii].StartTime - 1.0;
                                    m.StartTime    = live[ii].StartTime;
                                    m.EndTime      = live[ii].EndTime;
                                    m.ColorIndex   = live[ii].ColorIndex;
                                    m.ElementIndex = live[ii].ElementIndex;
                                    renderElements.push_back(m);
                                    live.erase(live.begin() + ii);
                                    break;
                                }
                            }

                            if(randomDissolve) nodes.push_back(tempNodes[0]);
                            else               nodes.insert(nodes.begin(), tempNodes[0]);

                            tempNodes.erase(tempNodes.begin());
                        }
                    }
                }

                if(perMarkMode) startTime += timeInterval;
            }

            startTime = mode == DisTimeInterval ? startTime + intervalTime
                      : markType != DisPerMark ? markInterval[i + 1] : markInterval[i];

            if(perMarkMode)
            {
                InitializeDissolveClasses(i);
                totalPixelCount = 0;
                CopyElements();
            }
        }

        CopyElements();

        /*-------------------------------------------------*\
        | Now render the elements                           |
        \*-------------------------------------------------*/
        for(const DissolveClass& d : renderElements)
        {
            if(Cancelled()) return;
            if(d.ElementIndex < 0 || d.ElementIndex >= (int)elements.size()) continue;
            for(const NodeId& element : elements[d.ElementIndex])
            {
                if(groupColors)
                {
                    for(const Pair& p : colors) RenderElement(p, d.StartTime, d.Duration, element);
                }
                else if(d.ColorIndex >= 0 && d.ColorIndex < (int)colors.size())
                {
                    RenderElement(colors[d.ColorIndex], d.StartTime, d.Duration, element);
                }
            }
        }
    }

    void RenderElement(const Pair& p, double startTime, double duration, const NodeId& element)
    {
        if(duration <= 0) return;
        AddPulse(element, startTime, duration, p.curve, p.gradient);
    }
};

SEQ_REGISTER_EFFECT(FxDissolve, "Dissolve", "Dissolve", "Basic Lighting", 200, 160, 255,
                    "Sets the target elements to dissolve element over time.")

}
