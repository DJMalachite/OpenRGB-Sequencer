/*---------------------------------------------------------*\
| StageEffect.cpp                                           |
|                                                           |
|   Shared base for the "Stage" effects.                    |
|                                                           |
|   Original code for this plugin.                          |
\*---------------------------------------------------------*/

#include "StageEffect.h"
#include <algorithm>
#include <set>

namespace Seq
{

namespace
{

enum RunOver   { RunWhole = 0, RunEachChild = 1 };
enum OrderFrom { OrderPosition = 0, OrderLeds = 1 };

}

void StageEffect::BuildSchema(PropertySchema& s)
{
    StageSchema(s);

    if(UsesPalette())
    {
        s.ColorList("Colours", "Colours", "Colour",
                    {Color::FromRgb(0x2f, 0xfe, 0xf8), Color::FromRgb(0xfe, 0x13, 0xd1),
                     Color::FromRgb(0x70, 0x21, 0xf8), Color::FromRgb(0x49, 0x82, 0xf3)})
            .description = "The colours the effect steps or blends through, in order.";
    }

    s.Enum("RunOver", "Run over", "Layout", RunWhole, {"Whole target", "Each child element"}).description =
        "Whole target: one pattern across everything. Each child element: every zone, fan or group member "
        "under the target runs its own copy.";
    PropDesc& rings = s.Bool("Rings", "Children are rings (fans)", "Layout", false);
    rings.description = "Treat each child as a ring, so patterns wrap round a fan instead of stopping at its ends.";
    rings.visible = [](const PropertyBag& b) { return b.I("RunOver") == RunEachChild; };
    s.Enum("OrderFrom", "Order from", "Layout", OrderPosition, {"Position (Display setup)", "LED order"}).description =
        "Position follows where the LEDs sit in Display setup and Preview; LED order follows the element tree.";

    s.Bool("FollowGrid", "Follow beat grid", "Tempo", true).description =
        "Use the sequence's beat grid for tempo and beat positions. Without a grid, the tempo below is used, "
        "counted from the start of the effect.";
    s.Double("Bpm", "Tempo (BPM)", "Tempo", 120, 20, 300, 1).description =
        "Beats per minute when there is no beat grid or Follow beat grid is off. 60 makes one beat a second.";
}

/*---------------------------------------------------------*\
| Geometry                                                  |
\*---------------------------------------------------------*/
void StageEffect::BuildLeds()
{
    leds.clear();
    const int cols = (int)Out->leaves.size();
    const bool perChild = P->I("RunOver") == RunEachChild;
    const bool rings = perChild && P->B("Rings");
    const bool byPos = P->I("OrderFrom") == OrderPosition;

    /* runs: lists of columns, in tree order */
    std::vector<std::vector<int>> runs;
    std::vector<bool> used(cols, false);
    if(perChild)
    {
        const ElementNode* t = Tree->Find(Ctx->target);
        if(t)
        {
            for(const NodeId& c : t->children)
            {
                std::vector<int> run;
                for(int col : ColsForNode(c))
                {
                    if(col < 0 || used[col]) continue;
                    used[col] = true;
                    run.push_back(col);
                }
                if(!run.empty()) runs.push_back(run);
            }
        }
    }
    {
        std::vector<int> rest;
        for(int c = 0; c < cols; c++) if(!used[c]) rest.push_back(c);
        if(!rest.empty()) runs.push_back(rest);
    }
    /* children that are all single LEDs: treat the whole target as one run */
    bool allSingles = runs.size() > 1;
    for(const auto& r : runs) if(r.size() != 1) { allSingles = false; break; }
    if(allSingles)
    {
        std::vector<int> all;
        for(const auto& r : runs) all.push_back(r.front());
        runs = {all};
    }

    const int segN = (int)runs.size();
    for(int s = 0; s < segN; s++)
    {
        const std::vector<int>& run = runs[s];
        double minX = 1e18, maxX = -1e18, minY = 1e18, maxY = -1e18;
        std::vector<std::pair<int,int>> loc(run.size());
        for(size_t k = 0; k < run.size(); k++)
        {
            const ElementNode* n = Tree->Find(Tree->leaves[Out->leaves[run[k]]]);
            loc[k] = n ? std::make_pair(n->locX, n->locY) : std::make_pair((int)k, 0);
            minX = std::min(minX, (double)loc[k].first);  maxX = std::max(maxX, (double)loc[k].first);
            minY = std::min(minY, (double)loc[k].second); maxY = std::max(maxY, (double)loc[k].second);
        }
        const double spanX = maxX - minX, spanY = maxY - minY;
        const int n = (int)run.size();
        for(int k = 0; k < n; k++)
        {
            StageLed L;
            L.col  = run[k];
            L.idx  = k;
            L.n    = n;
            L.seg  = s;
            L.segN = segN;
            L.ring = rings;
            L.x    = spanX > 0 ? (loc[k].first - minX) / spanX : 0.5;
            L.y    = spanY > 0 ? (loc[k].second - minY) / spanY : 0.5;
            L.asp  = (spanX + 1) / (spanY + 1);
            if(rings)               L.u = (double)k / n;
            else if(n == 1)         L.u = 0.5;
            else if(!byPos)         L.u = (double)k / (n - 1);
            else                    L.u = spanX >= spanY ? L.x : L.y;
            leds.push_back(L);
        }
    }
}

void StageEffect::DoRender()
{
    /* palette */
    pal.clear();
    if(UsesPalette() && P->Has("Colours"))
    {
        for(const Color& c : P->CL("Colours")) pal.push_back({c.r / 255.0, c.g / 255.0, c.b / 255.0});
    }
    if(pal.empty()) pal.push_back({1, 1, 1});

    /* tempo */
    const bool grid = P->B("FollowGrid") && Ctx->gridBpm > 0;
    bpm          = grid ? Ctx->gridBpm : std::max(1.0, P->D("Bpm"));
    beatOffsetMs = grid ? Ctx->gridOffsetMs : Ctx->startMs;
    beatsPerBar  = grid ? std::max(1, Ctx->gridBeatsPerBar) : 4;
    seed         = Rand.NextDouble() * 1000.0;

    BuildLeds();
    Prepare();

    const double beatMs = 60000.0 / bpm;
    for(int f = 0; f < Out->frames; f++)
    {
        if(Cancelled()) return;
        const double tMs = (double)f * FrameTime;
        const double t = tMs / 1000.0;
        const double beat = (Ctx->startMs + tMs - beatOffsetMs) / beatMs;
        for(const StageLed& L : leds)
        {
            Rgb c = Shade(L, t, beat);
            Put(f, L.col, Color::FromRgb((int)std::lround(Clamp01(c.r) * 255),
                                         (int)std::lround(Clamp01(c.g) * 255),
                                         (int)std::lround(Clamp01(c.b) * 255)));
        }
    }
}

/*---------------------------------------------------------*\
| Helpers                                                   |
\*---------------------------------------------------------*/
Rgb StageEffect::Stop(long long k) const
{
    const long long n = (long long)pal.size();
    return pal[(size_t)(((k % n) + n) % n)];
}

Rgb StageEffect::At(double p) const
{
    const double s = Fract(p) * pal.size();
    const long long i = (long long)std::floor(s);
    const double f = s - i;
    const Rgb a = Stop(i), b = Stop(i + 1);
    return {a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f};
}

double StageEffect::Hash(double a, double b) const
{
    return Fract(std::sin(a * 127.1 + b * 311.7 + seed * 0.731 + 0.123) * 43758.5453);
}

double StageEffect::Fold(double u, int k)
{
    if(k <= 1) return u;
    const double s = u * k;
    const int g = std::min((int)std::floor(s), k - 1);
    const double f = s - g;
    return (g % 2) ? 1 - f : f;
}

double StageEffect::CircDist(double a, double b, bool ring)
{
    const double d = std::fabs(a - b);
    return ring ? std::min(d, 1 - d) : d;
}

double StageEffect::Dist(const StageLed& L, double ox, double oy)
{
    if(L.ring) return CircDist(L.u, ox, true) * 2;
    const double asp = std::max(1.0, L.asp);
    if(L.asp >= 1) return std::hypot((L.x - ox) * asp, L.y - oy) / (asp * 0.5);
    const double inv = 1.0 / L.asp;     /* tall run */
    return std::hypot(L.x - ox, (L.y - oy) * inv) / (inv * 0.5);
}

}
