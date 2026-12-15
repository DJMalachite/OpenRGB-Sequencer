/*---------------------------------------------------------*\
| StageEffect.h                                             |
|                                                           |
|   Shared base for the "Stage" effects: looks taken from   |
|   concert lighting consoles (phasers, wing chases,        |
|   blinder hits...). Each LED's colour is worked out from  |
|   its place in the target and the time alone, so          |
|   scrubbing, reverse and copies stay exact. Timing is in  |
|   beats, from the sequence's beat grid when it has one.   |
|                                                           |
|   Original code for this plugin.                          |
\*---------------------------------------------------------*/

#pragma once

#include "EffectBase.h"

namespace Seq
{

struct Rgb
{
    double r = 0, g = 0, b = 0;
    Rgb() = default;
    Rgb(double R, double G, double B) : r(R), g(G), b(B) {}
    Rgb operator*(double k) const { return {r * k, g * k, b * k}; }
    Rgb operator+(const Rgb& o) const { return {r + o.r, g + o.g, b + o.b}; }
};

/*---------------------------------------------------------*\
| One LED as the stage effects see it                       |
\*---------------------------------------------------------*/
struct StageLed
{
    int     col  = 0;       /* output column                                   */
    int     idx  = 0;       /* index along its run (whole target or one child) */
    int     n    = 1;       /* LEDs in that run                                */
    double  u    = 0.5;     /* 0..1 along the run (position or LED order)      */
    double  x    = 0.5;     /* 0..1 across the run's bounding box              */
    double  y    = 0.5;     /* 0..1 down it (0 is the top)                     */
    double  asp  = 1;       /* bounding box width / height                     */
    int     seg  = 0;       /* which run: child element index, else 0          */
    int     segN = 1;
    bool    ring = false;   /* u wraps round (fans)                            */
};

class StageEffect : public Effect
{
public:
    void    BuildSchema(PropertySchema& s) override;

protected:
    /* Per-effect properties; category "Effect" */
    virtual void    StageSchema(PropertySchema& s) = 0;
    /* Colour of one LED at effect time t (seconds) and beat b */
    virtual Rgb     Shade(const StageLed& L, double t, double beat) = 0;
    /* Called once before the frames, after the LEDs are known */
    virtual void    Prepare() {}
    /* Effects that pick their own colours hide the colour list */
    virtual bool    UsesPalette() const { return true; }

    void    DoRender() override;

    /* palette */
    Rgb     At(double p) const;             /* smooth, wraps round */
    Rgb     Stop(long long k) const;        /* k-th colour, wraps round */

    /* tempo */
    double  Bpm() const { return bpm; }
    double  BeatSec() const { return 60.0 / bpm; }
    int     BeatsPerBar() const { return beatsPerBar; }

    /* maths */
    double  Hash(double a, double b = 0) const;
    static double Fract(double v) { return v - std::floor(v); }
    static double Clamp01(double v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
    static double Smooth(double f) { return f * f * (3 - 2 * f); }
    static double Fold(double u, int k);                    /* mirror u into k wings */
    static double CircDist(double a, double b, bool ring);
    /* distance from (ox, oy), 1 at the far edge of a wide run */
    static double Dist(const StageLed& L, double ox = 0.5, double oy = 0.5);

    std::vector<StageLed>   leds;
    double                  seed = 0;

private:
    std::vector<Rgb>    pal;
    double              bpm = 120;
    double              beatOffsetMs = 0;
    int                 beatsPerBar = 4;
    void    BuildLeds();
};

}
