/*---------------------------------------------------------*\
| FxStageChases.cpp                                         |
|                                                           |
|   Stage effects that move through the LEDs: Phaser,      |
|   Wing chase, Shuffle chase and Colour bump. Modelled on  |
|   how concert consoles spread one pattern over many      |
|   fixtures (phase spread, groups, blocks and wings).      |
|                                                           |
|   Original code for this plugin.                          |
\*---------------------------------------------------------*/

#include "StageEffect.h"

namespace Seq
{

namespace
{

const char* kStage = "Stage";

/*---------------------------------------------------------*\
| Distribution: where an LED sits in the pattern (0..1)     |
\*---------------------------------------------------------*/
const std::vector<std::string>& DistributionNames()
{
    static const std::vector<std::string> n = {"Whole length", "Groups of 2", "Groups of 3", "Groups of 4",
                                               "Wings 2 (mirror)", "Wings 3", "Wings 4", "Blocks of 2", "Blocks of 4", "Blocks of 8"};
    return n;
}

double Distribute(const StageLed& L, int mode, double (*fold)(double, int))
{
    switch(mode)
    {
        case 1: case 2: case 3:
        {
            const int g = mode + 1;
            return (double)(L.idx % g) / g;
        }
        case 4: case 5: case 6:
            return fold(L.u, mode - 2);
        case 7: case 8: case 9:
        {
            const int b = mode == 7 ? 2 : (mode == 8 ? 4 : 8);
            const int blocks = std::max(1, (L.n + b - 1) / b);
            const int blk = std::min(blocks - 1, (int)std::floor(L.u * L.n / b));
            return blocks > 1 ? (double)blk / (L.ring ? blocks : blocks - 1) : 0.5;
        }
        default:
            return L.u;
    }
}

}

/*---------------------------------------------------------*\
| Phaser                                                    |
\*---------------------------------------------------------*/
class FxPhaser : public StageEffect
{
public:
    void StageSchema(PropertySchema& s) override
    {
        s.Double("Cycle", "Cycle length (beats)", "Effect", 2, 0.125, 64, 3).description =
            "How many beats one wave takes to pass each LED.";
        s.Int("Spread", "Phase spread (degrees)", "Effect", 360, 0, 1440).description =
            "How far apart in the wave the first and last LEDs are. 0 makes every LED move together; 360 puts one "
            "whole wave across the target; 720 puts two.";
        s.Enum("Shape", "Wave shape", "Effect", 0, {"Sine", "Ramp up", "Ramp down", "Square", "Triangle"}).description =
            "The brightness shape each LED follows.";
        s.Int("Width", "Square width (%)", "Effect", 50, 1, 99).visible =
            [](const PropertyBag& b) { return b.I("Shape") == 3; };
        s.Enum("Distribution", "Spread over", "Effect", 0, DistributionNames()).description =
            "Groups: every 2nd/3rd/4th LED moves together (interleaved). Wings: the pattern is mirrored. "
            "Blocks: neighbouring LEDs move as one.";
        s.Int("Floor", "Minimum level (%)", "Effect", 6, 0, 100).description =
            "Brightness at the bottom of the wave, so the LEDs never go fully dark.";
        s.Double("ColourSpread", "Colour spread", "Colour", 0.5, 0, 4, 2).description =
            "How much of the colour list spans the target. 0 uses one colour everywhere.";
        s.Double("ColourDrift", "Colour drift (per beat)", "Colour", 0.03, 0, 1, 3).description =
            "How fast the colours cycle over time.";
    }

    Rgb Shade(const StageLed& L, double, double beat) override
    {
        const double pos = Distribute(L, P->I("Distribution"), &StageEffect::Fold);
        const double ph = Fract(beat / std::max(0.01, P->D("Cycle")) - pos * P->I("Spread") / 360.0);
        double v = 0;
        switch(P->I("Shape"))
        {
            case 1: v = ph; break;
            case 2: v = 1 - ph; break;
            case 3: v = ph < P->I("Width") / 100.0 ? 1 : 0; break;
            case 4: v = 1 - std::fabs(2 * ph - 1); break;
            default: v = 0.5 - 0.5 * std::cos(ph * PI2); break;
        }
        const double fl = P->I("Floor") / 100.0;
        return At(pos * P->D("ColourSpread") + beat * P->D("ColourDrift")) * (fl + (1 - fl) * v);
    }
};

/*---------------------------------------------------------*\
| Wing chase                                                |
\*---------------------------------------------------------*/
class FxWingChase : public StageEffect
{
public:
    void StageSchema(PropertySchema& s) override
    {
        s.Enum("Steps", "Steps per beat", "Effect", 1, {"1/2", "1", "2", "4"}).description =
            "How often the chase moves on, locked to the beat.";
        s.Int("Cells", "Cells", "Effect", 8, 2, 64).description = "How many steps one pass takes.";
        s.Int("Tail", "Tail (%)", "Effect", 45, 0, 100).description = "How much the cells behind the head stay lit.";
        s.Enum("Direction", "Direction", "Effect", 2, {"Start to end", "End to start", "Centre out", "Ends in", "Bounce"}).description =
            "Centre out and Ends in mirror the chase, like a console's wings.";
        s.Bool("ColourPerPass", "New colour each pass", "Colour", true);
        s.Int("Floor", "Minimum level (%)", "Effect", 3, 0, 100);
    }

    Rgb Shade(const StageLed& L, double, double beat) override
    {
        static const double sp[] = {0.5, 1, 2, 4};
        const long long step = (long long)std::floor(beat * sp[std::clamp(P->I("Steps"), 0, 3)] + 1e-9);
        const int n = std::max(2, P->I("Cells"));
        const int dir = P->I("Direction");
        double p = L.u;
        if(dir == 1) p = 1 - L.u;
        else if(dir == 2) p = 1 - Fold(L.u, 2);
        else if(dir == 3) p = Fold(L.u, 2);
        const int cell = std::min(n - 1, (int)std::floor(p * n));
        long long age;
        if(dir == 4)
        {
            const long long per = 2LL * (n - 1);
            const long long m = ((step % per) + per) % per;
            const long long head = m < n ? m : per - m;
            age = std::llabs(head - cell);
        }
        else
        {
            const long long head = ((step % n) + n) % n;
            age = ((head - cell) % n + n) % n;
        }
        const double tail = P->I("Tail") / 100.0 * 0.85;
        const double v = age == 0 ? 1 : (tail > 0 ? std::pow(tail, (double)age) : 0);
        const long long pass = (long long)std::floor((double)step / n);
        const double fl = P->I("Floor") / 100.0;
        return (P->B("ColourPerPass") ? Stop(pass) : Stop(0)) * (fl + (1 - fl) * v);
    }
};

/*---------------------------------------------------------*\
| Shuffle chase                                             |
\*---------------------------------------------------------*/
class FxShuffleChase : public StageEffect
{
public:
    void StageSchema(PropertySchema& s) override
    {
        s.Double("Cycle", "Cycle length (beats)", "Effect", 4, 0.25, 64, 2).description =
            "Every flash happens once in this time, in a random order.";
        s.Int("Block", "LEDs per flash", "Effect", 2, 1, 64).description = "Neighbouring LEDs that flash together.";
        s.Double("Fade", "Fade half-life (s)", "Effect", 0.15, 0.01, 3, 2).description =
            "How long a flash takes to fall to half brightness.";
        s.Bool("RandomColours", "Random colour per flash", "Colour", true);
        s.Int("Floor", "Minimum level (%)", "Effect", 2, 0, 100);
    }

    Rgb Shade(const StageLed& L, double, double beat) override
    {
        const double T = std::max(0.01, P->D("Cycle"));
        const double cell = std::floor((double)L.idx / std::max(1, P->I("Block"))) + L.seg * 1000.0;
        const double c = std::floor(beat / T), loc = beat / T - c;
        const double h = Hash(cell + 0.37, c), h2 = Hash(cell + 0.37, c - 1);
        const double ageBeats = loc >= h ? (loc - h) * T : (loc + 1 - h2) * T;
        const double v = std::pow(0.5, ageBeats * BeatSec() / std::max(0.005, P->D("Fade")));
        const double fl = P->I("Floor") / 100.0;
        const double which = loc >= h ? c : c - 1;
        const Rgb col = P->B("RandomColours") ? At(Hash(cell, which + 7)) : Stop(0);
        return col * (fl + (1 - fl) * v);
    }
};

/*---------------------------------------------------------*\
| Colour bump                                               |
\*---------------------------------------------------------*/
class FxColourBump : public StageEffect
{
public:
    void StageSchema(PropertySchema& s) override
    {
        s.Enum("Every", "Change every", "Effect", 1, {"1/2 beat", "Beat", "2 beats", "Bar"}).description =
            "How often the colour moves to the next one in the list.";
        s.Int("Fade", "Crossfade (%)", "Effect", 25, 0, 100).description =
            "0 cuts straight to the next colour; 100 blends for the whole step.";
        s.Enum("Split", "Split", "Effect", 3, {"All the same", "Odd / even", "Start / end halves", "Cascade from centre", "Cascade from start"}).description =
            "Odd/even and halves show two neighbouring colours at once; cascades ripple each change across the LEDs.";
        s.Double("Cascade", "Cascade length (steps)", "Effect", 0.75, 0.05, 4, 2).visible =
            [](const PropertyBag& b) { return b.I("Split") >= 3; };
    }

    Rgb Shade(const StageLed& L, double, double beat) override
    {
        static const double every[] = {0.5, 1, 2, 0};
        int e = std::clamp(P->I("Every"), 0, 3);
        const double perStep = e == 3 ? BeatsPerBar() : every[e];
        double s = beat / perStep;
        long long extra = 0;
        switch(P->I("Split"))
        {
            case 1: extra = L.idx % 2; break;
            case 2: extra = L.u < 0.5 ? 0 : 1; break;
            case 3: s -= (1 - Fold(L.u, 2)) * P->D("Cascade"); break;
            case 4: s -= L.u * P->D("Cascade"); break;
            default: break;
        }
        const long long idx = (long long)std::floor(s) + extra;
        const double f = Fract(s), w = P->I("Fade") / 100.0;
        const double m = w <= 0 ? 0 : Smooth(Clamp01((f - (1 - w)) / w));
        const Rgb a = Stop(idx), b = Stop(idx + 1);
        return a * (1 - m) + b * m;
    }
};

SEQ_REGISTER_EFFECT(FxPhaser, "StagePhaser", "Phaser", kStage, 47, 254, 248,
                    "One wave shape rolling through the LEDs with a phase spread, split into groups, blocks or mirrored wings, "
                    "as on a concert console.")
SEQ_REGISTER_EFFECT(FxWingChase, "StageWingChase", "Wing chase", kStage, 254, 19, 209,
                    "A hard-edged step chase locked to the beat, running across, out from the centre, in from the ends or bouncing.")
SEQ_REGISTER_EFFECT(FxShuffleChase, "StageShuffleChase", "Shuffle chase", kStage, 179, 134, 240,
                    "Every LED (or block) flashes once per cycle in a random order, then fades.")
SEQ_REGISTER_EFFECT(FxColourBump, "StageColourBump", "Colour bump", kStage, 73, 130, 243,
                    "Steps through the colour list on the beat, from a hard cut to a crossfade, all together or split.")

}
