/*---------------------------------------------------------*\
| FxStageHits.cpp                                           |
|                                                           |
|   Stage effects built on hits and beams: Build and drop,  |
|   Blinder hit, Fan rays and Centre burst.                 |
|                                                           |
|   Original code for this plugin.                          |
\*---------------------------------------------------------*/

#include "StageEffect.h"

namespace Seq
{

namespace
{

const char* kStage = "Stage";

}

/*---------------------------------------------------------*\
| Build and drop                                            |
\*---------------------------------------------------------*/
class FxBuildDrop : public StageEffect
{
public:
    void StageSchema(PropertySchema& s) override
    {
        s.Int("DropAt", "Drop at (% of effect)", "Effect", 70, 5, 98).description =
            "The build runs until here; then the gap, then the hit fills the rest of the effect.";
        s.Double("Gap", "Blackout before the hit (s)", "Effect", 0.4, 0, 3, 2);
        s.Double("StartRate", "Strobe at start (flashes/s)", "Effect", 2, 0.25, 30, 2);
        s.Double("EndRate", "Strobe at drop (flashes/s)", "Effect", 20, 0.25, 40, 2);
        s.Int("Duty", "Flash on time (%)", "Effect", 35, 5, 95);
        s.Bool("Fill", "Fill out from the centre", "Effect", true).description =
            "The lit area grows from the middle to the edges during the build.";
        s.Double("HitFade", "Hit fade half-life (s)", "Effect", 0.9, 0.05, 10, 2);
    }

    Rgb Shade(const StageLed& L, double t, double) override
    {
        const double dur = TimeSpanMs / 1000.0;
        const double B = dur * P->I("DropAt") / 100.0, gap = P->D("Gap");
        if(t < B)
        {
            const double p = t / std::max(0.001, B);
            const double f0 = P->D("StartRate"), f1 = P->D("EndRate");
            const double phase = B * (f0 * p + (f1 - f0) * p * p * p / 3.0);
            const bool on = Fract(phase) < P->I("Duty") / 100.0;
            const bool inside = !P->B("Fill") || std::min(1.0, Dist(L)) <= p * 1.05 + 0.05;
            return Stop(0) * (on && inside ? 0.25 + 0.75 * p : 0.03 * p);
        }
        if(t < B + gap) return {};
        const double v = std::pow(0.5, (t - B - gap) / std::max(0.01, P->D("HitFade")));
        const Rgb c = Stop(1);
        return Rgb(c.r + (1 - c.r) * v, c.g + (1 - c.g) * v, c.b + (1 - c.b) * v) * v;
    }
};

/*---------------------------------------------------------*\
| Blinder hit                                               |
\*---------------------------------------------------------*/
class FxBlinderHit : public StageEffect
{
public:
    void StageSchema(PropertySchema& s) override
    {
        s.Enum("Every", "Hit every", "Effect", 1, {"Beat", "2 beats", "Bar", "2 bars"});
        s.Double("Glow", "Glow half-life (s)", "Effect", 0.45, 0.02, 5, 2).description =
            "How long the glow takes to fall to half brightness after each hit.";
        s.Enum("Pattern", "Pattern", "Effect", 0, {"All together", "Alternate halves", "Random fixtures", "Chase across fixtures"});
        PropDesc& fx = s.Int("Fixtures", "Fixtures", "Effect", 6, 2, 32);
        fx.description = "How many blinder 'fixtures' the target is split into. With Each child element, each child is one fixture.";
        s.Bool("Tungsten", "Tungsten fade", "Colour", true).description =
            "Fade from white through amber to red, like a filament lamp cooling. Off: fade the first colour in the list.";
    }

    Rgb Shade(const StageLed& L, double, double beat) override
    {
        static const double every[] = {1, 2, 0, 0};
        const int e = std::clamp(P->I("Every"), 0, 3);
        const double per = e == 2 ? BeatsPerBar() : (e == 3 ? 2.0 * BeatsPerBar() : every[e]);
        const int cellsN = L.segN > 1 ? L.segN : std::max(2, P->I("Fixtures"));
        const int cell = L.segN > 1 ? L.seg : std::min(cellsN - 1, (int)std::floor(L.u * cellsN));
        const int pat = P->I("Pattern");
        auto active = [&](long long j)
        {
            switch(pat)
            {
                case 1: return (cell < cellsN / 2 ? 0 : 1) == (int)(((j % 2) + 2) % 2);
                case 2: return Hash(cell, (double)j) < 0.45;
                case 3: return cell == (int)(((j % cellsN) + cellsN) % cellsN);
                default: return true;
            }
        };
        const long long k = (long long)std::floor(beat / per);
        double ageBeats = 1e9;
        for(long long j = k; j > k - 64; j--)
        {
            if(active(j)) { ageBeats = beat - j * per; break; }
        }
        const double half = P->D("Glow") * (0.9 + 0.2 * Hash(cell, 3));
        const double v = ageBeats < 0 ? 0 : std::pow(0.5, ageBeats * BeatSec() / std::max(0.005, half));
        if(P->B("Tungsten"))
        {
            const double a = std::pow(v, 0.8);
            return Rgb(a, a * (0.3 + 0.7 * std::pow(v, 0.6)), a * (0.04 + 0.96 * std::pow(v, 1.6)));
        }
        return Stop(0) * v;
    }
};

/*---------------------------------------------------------*\
| Fan rays                                                  |
\*---------------------------------------------------------*/
class FxFanRays : public StageEffect
{
public:
    void StageSchema(PropertySchema& s) override
    {
        s.Int("Rays", "Rays", "Effect", 5, 1, 16);
        s.Enum("Motion", "Motion", "Effect", 0, {"Fan open and close", "Sweep side to side", "Rotate"}).description =
            "Rotate suits fans (with Each child element and rings) and round layouts.";
        s.Double("Cycle", "Cycle length (beats)", "Effect", 2, 0.25, 64, 2);
        s.Int("Opening", "Widest opening (degrees)", "Effect", 140, 10, 340);
        s.Double("RayWidth", "Ray width (degrees)", "Effect", 6, 1, 60, 1);
        s.Enum("Pivot", "Beams come from", "Effect", 0, {"Below", "Above", "Centre"});
        s.Int("Floor", "Minimum level (%)", "Effect", 3, 0, 100);
    }

    Rgb Shade(const StageLed& L, double, double beat) override
    {
        const int n = std::max(1, P->I("Rays"));
        const int motion = P->I("Motion");
        const double cyc = beat / std::max(0.01, P->D("Cycle"));
        const double open = P->I("Opening");
        double ang;     /* degrees, 0 straight out from the pivot */
        if(L.ring)
        {
            ang = L.u * 360.0;
            if(ang > 180) ang -= 360;
        }
        else
        {
            const double X = (L.x - 0.5) * std::max(1.0, L.asp);
            const int pv = P->I("Pivot");
            const double dy = pv == 0 ? 1.5 - L.y : (pv == 1 ? L.y + 0.5 : 0.5 - L.y);
            ang = std::atan2(X, dy) * 180.0 / PI;
        }
        double best = 0;
        int bestK = 0;
        for(int k = 0; k < n; k++)
        {
            const double spread = n == 1 ? 0 : (double)k / (n - 1) - 0.5;
            double base;
            if(motion == 2)      base = (double)k / n * 360.0 + cyc * 360.0;
            else if(motion == 1) base = spread * open * 0.5 + std::sin(cyc * PI2) * open * 0.25;
            else                 base = spread * open * (0.5 + 0.5 * std::sin(cyc * PI2));
            double d = std::fmod(std::fabs(ang - base), 360.0);
            if(d > 180) d = 360 - d;
            const double v = std::exp(-std::pow(d / std::max(0.5, P->D("RayWidth")), 2));
            if(v > best) { best = v; bestK = k; }
        }
        const double fl = P->I("Floor") / 100.0;
        return At((double)bestK / n) * (fl + (1 - fl) * best);
    }
};

/*---------------------------------------------------------*\
| Centre burst                                              |
\*---------------------------------------------------------*/
class FxCentreBurst : public StageEffect
{
public:
    void StageSchema(PropertySchema& s) override
    {
        s.Double("Every", "Burst every (beats)", "Effect", 1, 0.125, 64, 3);
        s.Int("Width", "Ring width (%)", "Effect", 18, 2, 100);
        s.Double("Travel", "Distance travelled", "Effect", 1.4, 0.2, 4, 2).description =
            "How far a ring gets before the next burst; 1 is the edge of the target.";
        s.Enum("Origin", "Bursts from", "Effect", 0, {"Centre", "Random point", "Start", "End"});
        s.Bool("FadeOut", "Fade as it travels", "Effect", true);
        s.Enum("ColourMode", "Colour per burst", "Colour", 0, {"Next in the list", "Random from the list"});
        s.Int("Floor", "Minimum level (%)", "Effect", 3, 0, 100);
    }

    Rgb Shade(const StageLed& L, double, double beat) override
    {
        const double rate = beat / std::max(0.01, P->D("Every"));
        const long long k = (long long)std::floor(rate);
        const double age = rate - k;
        double ox = 0.5, oy = 0.5;
        switch(P->I("Origin"))
        {
            case 1: ox = Hash((double)k, 1); oy = Hash((double)k, 2); break;
            case 2: ox = 0; break;
            case 3: ox = 1; break;
            default: break;
        }
        const double d = Dist(L, ox, oy);
        const double r = age * P->D("Travel");
        double v = std::exp(-std::pow((d - r) / (P->I("Width") / 100.0), 2));
        if(P->B("FadeOut")) v *= std::sqrt(1 - age);
        const Rgb c = P->I("ColourMode") == 1 ? At(Hash((double)k, 3)) : Stop(k);
        const double fl = P->I("Floor") / 100.0;
        return c * (fl + (1 - fl) * v);
    }
};

SEQ_REGISTER_EFFECT(FxBuildDrop, "StageBuildDrop", "Build and drop", kStage, 255, 120, 60,
                    "A strobe that speeds up while the light fills out from the centre, a moment of black, then a full hit that fades.")
SEQ_REGISTER_EFFECT(FxBlinderHit, "StageBlinderHit", "Blinder hit", kStage, 255, 200, 120,
                    "White hits on the beat that cool through amber to red like tungsten blinders, all together, alternating, random or chasing.")
SEQ_REGISTER_EFFECT(FxFanRays, "StageFanRays", "Fan rays", kStage, 112, 33, 248,
                    "Narrow beams that fan open and closed, sweep, or rotate, like moving heads in haze.")
SEQ_REGISTER_EFFECT(FxCentreBurst, "StageCentreBurst", "Centre burst", kStage, 47, 200, 254,
                    "Rings of light burst out from the centre, a random point or one end, once per beat or as often as you set.")

}
