/*---------------------------------------------------------*\
| Fire                                                      |
|   Ported from Vixen 3 Fire module (Jeff Uchitjil).        |
|   Copyright Vixen Team, BSD-style licence; see            |
|   THIRD_PARTY_NOTICES.md.                                 |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>

namespace Seq
{

namespace
{

enum class FireDirection { Bottom = 0, Top = 1, Left = 2, Right = 3 };
enum class FireTargetNodeSelection { Group = 0, Individual = 1 };

Curve FireFlatCurve(double v)
{
    return Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{v, v});
}

/*---------------------------------------------------------*\
| FirePalette: 100 reds black->red, then 100 hues to yellow |
| (float constants as Vixen, HSV fields are doubles)        |
\*---------------------------------------------------------*/
const std::vector<HSV>& FirePalette()
{
    static const std::vector<HSV> palette = []()
    {
        std::vector<HSV> p;
        double h = 0.0;
        double s = 1.0;
        double v = 0.0;
        for(int i = 0; i < 100; i++)
        {
            v = i / 100.0f;
            p.emplace_back(h, s, v);
        }
        v = 1.0f;
        for(int i = 0; i < 100; i++)
        {
            p.emplace_back(h, s, v);
            h += (double)0.00166666f;
        }
        return p;
    }();
    return palette;
}

struct FireFrameState
{
    double  Level;
    double  HueShift;
    int     Step;
};

}

class FxFire : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        s.Enum("Location", "Location", "Configuration", (int)FireDirection::Bottom, {"Bottom", "Top", "Left", "Right"}).description =
            "Controls the location.";
        s.CurveP("Height", "Height", "Configuration", FireFlatCurve(50.0)).description = "Controls the height of the fire.";

        s.CurveP("HueShiftCurve", "Hue Shift", "Color", FireFlatCurve(0.0)).description = "Controls the colour of the effect.";

        s.CurveP("LevelCurve", "Intensity", "Brightness", FireFlatCurve(100.0)).description =
            "Controls the brightness of the effect.";

        PropDesc& tnh = s.Enum("TargetNodeHandling", "Fire", "Behavior", (int)FireTargetNodeSelection::Group,
               {"Across Elements/Groups", "Each Element/Group"});
        tnh.description = "Determines how the Fire effect is applied across the target elements that are presented to the effect.";
        tnh.visible = [](const PropertyBag&) { return EditContext::DeepTarget(); };
        PropDesc& d = s.Int("DepthOfEffect", "Levels Deep", "Depth", 0, 0, 20);
        d.description = "Indicates how many levels deep the effect should be grouped.";
        d.visible = [](const PropertyBag& b) { return b.I("TargetNodeHandling") == (int)FireTargetNodeSelection::Individual && EditContext::DeepTarget(); };
    }

protected:
    /*-----------------------------------------------------*\
    | Port of Fire.GetRenderGroups: either one simulation   |
    | over the whole target, or one per node at the chosen  |
    | depth, each with its own buffer.                      |
    \*-----------------------------------------------------*/
    void DoRender() override
    {
        location = (FireDirection)P->I("Location");

        FireTargetNodeSelection handling = (FireTargetNodeSelection)P->I("TargetNodeHandling");
        int depth = DetermineDepth();

        /* UpdateTargetingAttributes normalisation */
        bool handlingVisible = depth > 2;
        if(!handlingVisible) handling = FireTargetNodeSelection::Group;

        if(handling == FireTargetNodeSelection::Group)
        {
            PixelEffect::DoRender();
            return;
        }

        int depthOfEffect = P->I("DepthOfEffect");
        if(!(depthOfEffect > 0 && depthOfEffect < depth - 1))
        {
            depthOfEffect = depth > 2 ? 1 : 0;
        }

        std::vector<NodeId> groups = GetNodesAtEffectDepth(TargetNodes.front(), depthOfEffect);

        EffectFrames*                fullOut     = Out;
        std::vector<NodeId>          fullTargets = TargetNodes;
        std::unordered_map<int, int> fullMap     = LeafToCol;

        for(const NodeId& g : groups)
        {
            if(Cancelled()) break;

            EffectFrames sub;
            sub.frames  = fullOut->frames;
            sub.frameMs = fullOut->frameMs;
            for(int leaf : Tree->LeafIndices(g))
            {
                if(fullMap.count(leaf)) sub.leaves.push_back(leaf);
            }
            if(sub.leaves.empty()) continue;
            sub.px.assign((size_t)sub.frames * sub.leaves.size(), Colors::Empty);

            Out         = &sub;
            TargetNodes = {g};
            LeafToCol.clear();
            for(size_t i = 0; i < sub.leaves.size(); i++) LeafToCol[sub.leaves[i]] = (int)i;

            PixelEffect::DoRender();

            /* Merge back; overlapping groups combine highest-takes-precedence */
            for(size_t i = 0; i < sub.leaves.size(); i++)
            {
                int col = fullMap[sub.leaves[i]];
                for(int f = 0; f < sub.frames; f++)
                {
                    Color c = sub.At(f, (int)i);
                    if(c.a == 0) continue;
                    Color& dst = fullOut->At(f, col);
                    if(dst.a == 0) dst = c;
                    else           dst = Color(255, std::max(dst.r, c.r), std::max(dst.g, c.g), std::max(dst.b, c.b));
                }
            }
        }

        Out         = fullOut;
        TargetNodes = fullTargets;
        LeafToCol   = fullMap;
    }

    void SetupRender() override
    {
        fireBuffer.assign((size_t)std::max(1, BufferWi * BufferHt), 0);
    }

    void CleanUpRender() override
    {
        fireBuffer.clear();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        int maxWi, maxHt;
        GetSimulationDimensions(maxWi, maxHt);
        FireFrameState state = CreateFrameState(frame, maxHt);
        GenerateFireBuffer(maxWi, maxHt, state.Step);
        for(int y = 0; y < maxHt; y++)
        {
            for(int x = 0; x < maxWi; x++)
            {
                HSV hsv;
                if(!TryGetFireColor(x, y, maxWi, maxHt, state, hsv)) continue;
                int xp = x;
                int yp = y;
                if(location == FireDirection::Top || location == FireDirection::Right)
                {
                    yp = maxHt - y - 1;
                }
                if(location == FireDirection::Left || location == FireDirection::Right)
                {
                    int t = xp;
                    xp = yp;
                    yp = t;
                }
                frameBuffer.SetPixel(xp, yp, hsv);
            }
        }
    }

private:
    FireDirection       location = FireDirection::Bottom;
    std::vector<int>    fireBuffer;

    int GetFireBuffer(int x, int y, int maxWi, int maxHt) const
    {
        if(x >= 0 && x < maxWi && y >= 0 && y < maxHt)
        {
            return fireBuffer[(size_t)y * maxWi + x];
        }
        return -1;
    }

    void GetSimulationDimensions(int& maxWi, int& maxHt) const
    {
        maxHt = BufferHt;
        maxWi = BufferWi;
        if(location == FireDirection::Left || location == FireDirection::Right)
        {
            maxHt = BufferWi;
            maxWi = BufferHt;
        }
    }

    FireFrameState CreateFrameState(int frame, int maxHt) const
    {
        double intervalPosFactor = GetEffectTimeIntervalPosition(frame) * 100;
        int effectiveHeight = (int)P->Cv("Height").GetValue(intervalPosFactor);
        if(effectiveHeight <= 0)
        {
            effectiveHeight = 1;
        }
        FireFrameState s;
        s.Level    = P->Cv("LevelCurve").GetValue(intervalPosFactor) / 100;
        s.HueShift = ScaleCurveToValue(P->Cv("HueShiftCurve").GetValue(intervalPosFactor), 100, 0);
        s.Step     = 255 * 100 / maxHt / effectiveHeight;
        return s;
    }

    void GenerateFireBuffer(int maxWi, int maxHt, int step)
    {
        const int paletteCount = (int)FirePalette().size();
        for(int x = 0; x < maxWi; x++)
        {
            int r = x % 2 == 0 ? 190 + (Rand.Next() % 10) : 100 + (Rand.Next() % 50);
            fireBuffer[x] = r;
        }
        for(int y = 1; y < maxHt; y++)
        {
            for(int x = 0; x < maxWi; x++)
            {
                int v1 = GetFireBuffer(x - 1, y - 1, maxWi, maxHt);
                int v2 = GetFireBuffer(x + 1, y - 1, maxWi, maxHt);
                int v3 = GetFireBuffer(x, y - 1, maxWi, maxHt);
                int v4 = GetFireBuffer(x, y - 1, maxWi, maxHt);
                int n = 0;
                int sum = 0;
                if(v1 >= 0) { sum += v1; n++; }
                if(v2 >= 0) { sum += v2; n++; }
                if(v3 >= 0) { sum += v3; n++; }
                if(v4 >= 0) { sum += v4; n++; }
                int newIndex = n > 0 ? sum / n : 0;
                if(newIndex > 0)
                {
                    newIndex += (Rand.Next() % 100 < 20) ? step : -step;
                    if(newIndex < 0) newIndex = 0;
                    if(newIndex >= paletteCount) newIndex = paletteCount - 1;
                }
                fireBuffer[(size_t)y * maxWi + x] = newIndex;
            }
        }
    }

    bool TryGetFireColor(int x, int y, int maxWi, int maxHt, const FireFrameState& state, HSV& hsv) const
    {
        int colorIndex = GetFireBuffer(x, y, maxWi, maxHt);
        if(colorIndex == 0)
        {
            return false;
        }
        if(colorIndex < 0 || colorIndex >= (int)FirePalette().size())
        {
            return false;
        }
        hsv = FirePalette()[colorIndex];
        if(state.HueShift > 0) hsv.H = hsv.H + state.HueShift / 100.0f;
        hsv.V *= state.Level;
        return true;
    }
};

SEQ_REGISTER_EFFECT(FxFire, "Fire", "Fire", "Pixel Lighting", 255, 110, 30,
                    "Applies a fire-like effect to pixel elements.")

}
