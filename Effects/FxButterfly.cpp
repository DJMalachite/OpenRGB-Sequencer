/*---------------------------------------------------------*\
| Butterfly                                                 |
|   Ported from Vixen 3 VixenModules.Effect.Butterfly       |
|   (Butterfly.cs, ButterflyData.cs, ButterflyType.cs,      |
|   ColorScheme.cs, Direction.cs, MovementType.cs).         |
|                                                           |
|   Vixen 3 is Copyright Vixen Team, BSD-style licence;     |
|   see THIRD_PARTY_NOTICES.md.                             |
\*---------------------------------------------------------*/

#include "EffectBase.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace Seq
{

namespace
{

/* Enum order matches Vixen's ButterflyType declaration */
enum ButterflyType
{
    BT_Type2 = 0,   /* Pulsing Circle              */
    BT_Type3,       /* Pulsing Grid of Circles     */
    BT_Type1,       /* Diagonal Boxes              */
    BT_Type4,       /* Alternating Inverted Boxes  */
    BT_Type5        /* Flapping Wings              */
};

enum ButterflyColorScheme
{
    BCS_Gradient = 0,
    BCS_Rainbow  = 1
};

enum ButterflyDirection
{
    BDIR_Forward   = 0,
    BDIR_Backwards = 1
};

enum ButterflyMovementType
{
    BMT_Iterations = 0,
    BMT_Speed      = 1
};

constexpr double ButterflyPi2 = 6.283185307;

/* C# unchecked int multiply (wraps on overflow) */
inline int MulWrap(int a, int b)
{
    return (int)(int32_t)((uint32_t)a * (uint32_t)b);
}

/*---------------------------------------------------------*\
| Exact port of Common.Controls.ColorManagement.ColorModels |
| HSV as used by this effect: H, S and V clamp to 0..1 and   |
| ToRGB truncates, so values match Vixen bit for bit.       |
\*---------------------------------------------------------*/
struct VixenHSV
{
    double H = 0;
    double S = 0;
    double V = 0;

    VixenHSV() = default;
    VixenHSV(double h, double s, double v) : H(Clamp(h)), S(Clamp(s)), V(Clamp(v)) {}

    static double Clamp(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

    static VixenHSV FromRGB(const Color& c)
    {
        double r = c.r, g = c.g, b = c.b;
        double k = 0.0;
        if(g < b)
        {
            std::swap(g, b);
            k = -1.0;
        }
        double minGb = b;
        if(r < g)
        {
            std::swap(r, g);
            k = -.3333333333333 - k;
            minGb = std::min(g, b);
        }
        double chroma = r - minGb;
        VixenHSV hsv;
        hsv.V = r / 255.0;
        hsv.H = std::fabs(k + (g - b) / (6.0 * chroma + 1e-20));
        hsv.S = chroma / (r + 1e-20);
        return hsv;
    }

    Color ToRGB() const
    {
        double hue = Clamp(H), saturation = Clamp(S), value = Clamp(V);
        if(saturation == 0.0)
        {
            int c = (int)(value * 255);
            return Color::FromArgb(255, c, c, c);
        }
        double h = hue * 6.0;
        if(h == 6.0) h = 0.0;
        int    i = (int)std::floor(h);
        double var1 = value * (1.0 - saturation);
        double r, g, b;
        switch(i)
        {
            case 0:  r = value; g = value * (1.0 - saturation * (1.0 - (h - i))); b = var1; break;
            case 1:  r = value * (1.0 - saturation * (h - i)); g = value; b = var1; break;
            case 2:  r = var1; g = value; b = value * (1.0 - saturation * (1.0 - (h - i))); break;
            case 3:  r = var1; g = value * (1.0 - saturation * (h - i)); b = value; break;
            case 4:  r = value * (1.0 - saturation * (1.0 - (h - i))); g = var1; b = value; break;
            default: r = value; g = var1; b = value * (1.0 - saturation * (h - i)); break;
        }
        return Color::FromArgb(255, (int)(r * 255.0f), (int)(g * 255.0f), (int)(b * 255.0f));
    }
};

}

class FxButterfly : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        s.Enum("ButterflyType", "Butterfly Type", "Configuration", BT_Type1,
               {"Pulsing Circle", "Pulsing Grid of Circles", "Diagonal Boxes", "Alternating Inverted Boxes", "Flapping Wings"})
            .description = "Controls the type of pattern.";

        PropDesc& dir = s.Enum("Direction", "Direction", "Configuration", BDIR_Forward, {"Forward", "Backward"});
        dir.description = "Controls the direction of the effect.";
        dir.visible = [](const PropertyBag& b) { return b.I("MovementType") != BMT_Speed; };

        s.Enum("MovementType", "Motion", "Configuration", BMT_Iterations, {"Iterations", "Speed"}).description =
            "Controls how the effect progresses across time between speed or iterations.";

        PropDesc& it = s.Int("Iterations", "Iterations", "Configuration", 2, 1, 20);
        it.description = "Controls the number of times the pattern repeats over the timespan.";
        it.visible = [](const PropertyBag& b) { return b.I("MovementType") != BMT_Speed; };

        PropDesc& sc = s.CurveP("SpeedCurve", "Speed", "Configuration", Curve({0.0, 100.0}, {60.0, 60.0}));
        sc.description = "Controls the speed of the effect.";
        sc.curveIsSpeed = true;
        sc.visible = [](const PropertyBag& b) { return b.I("MovementType") == BMT_Speed; };

        s.Int("Repeat", "Repeat", "Configuration", 1, 1, 20).description =
            "Controls the number of times the colour pattern repeats within the pattern.";

        s.Int("BackgroundSkips", "Background Skips", "Configuration", 2, 2, 10).description =
            "Controls the amount of background skips.";

        s.Int("BackgroundChunks", "Background Chunks", "Configuration", 1, 1, 10).description =
            "Controls the amount of background chunks.";

        s.Enum("ColorScheme", "Color Scheme", "Color", BCS_Gradient, {"Gradient", "Rainbow"}).description =
            "Controls the colour scheme.";

        PropDesc& g = s.Gradient("Color", "Color Gradient", "Color",
                                 ColorGradient({ColorPoint{Colors::Red, 0.0, 0.5}, ColorPoint{Colors::Lime, 1.0, 0.5}}));
        g.description = "Controls the colour of the effect.";
        g.visible = [](const PropertyBag& b) { return b.I("ColorScheme") == BCS_Gradient; };

        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve({0.0, 100.0}, {100.0, 100.0})).description =
            "Controls the brightness of the effect.";
    }

protected:
    int             Type_        = BT_Type1;
    int             Direction_   = BDIR_Forward;
    int             Movement_    = BMT_Iterations;
    int             Iterations_  = 2;
    int             Repeat_      = 1;
    int             Skips_       = 2;
    int             Chunks_      = 1;
    int             Scheme_      = BCS_Gradient;
    ColorGradient   Gradient_;
    Curve           SpeedCurve_;
    Curve           LevelCurve_;

    double  _position    = 0;
    bool    _negPosition = false;

    void SetupRender() override
    {
        Type_       = P->I("ButterflyType");
        Direction_  = P->I("Direction");
        Movement_   = P->I("MovementType");
        Iterations_ = P->I("Iterations");
        Repeat_     = P->I("Repeat");
        Skips_      = P->I("BackgroundSkips");
        Chunks_     = P->I("BackgroundChunks");
        Scheme_     = P->I("ColorScheme");
        Gradient_   = P->G("Color");
        SpeedCurve_ = P->Cv("SpeedCurve");
        LevelCurve_ = P->Cv("LevelCurve");

        _position = 0;
    }

    /*-----------------------------------------------------*\
    | RenderEffect. Location mode in Vixen runs the same    |
    | per-frame maths over each node after mapping it to    |
    | (x - xMin, yMax - y); the framework's location buffer |
    | uses exactly those coordinates, so one path serves    |
    | both modes.                                           |
    \*-----------------------------------------------------*/
    void RenderEffect(int effectFrame, PixelFrameBuffer& frameBuffer) override
    {
        int     repeat   = ConfigureRepeat();
        int     maxframe = BufferHt;
        double  position;
        double  intervalPosFactor = GetEffectTimeIntervalPosition(effectFrame) * 100;

        if(Movement_ == BMT_Iterations)
        {
            position = std::fmod(GetEffectTimeIntervalPosition(effectFrame) * Iterations_, 1.0);
        }
        else
        {
            _position += CalculateSpeed(intervalPosFactor) / 200;
            if(_position < 0)
            {
                _negPosition = true;
                position = std::fmod(-_position, 1.0);
            }
            else
            {
                _negPosition = false;
                position = std::fmod(_position, 1.0);
            }
        }

        double  totalMs  = TimeSpanMs;
        int     totalMsI = (int)totalMs;
        if(totalMsI == 0 || maxframe == 0) return;     /* Vixen would divide by zero */

        int     curState = (int)(totalMs * position * repeat);
        int     frame    = (MulWrap(BufferHt, curState) / totalMsI) % maxframe;
        double  offset   = curState / totalMs;
        double  level    = LevelCurve_.GetValue(GetEffectTimeIntervalPosition(effectFrame) * 100) / 100;

        if(Movement_ == BMT_Speed)
        {
            if(!_negPosition) offset = -offset;
        }
        else
        {
            if(Direction_ == BDIR_Forward) offset = -offset;
        }

        int bufferDim = 0;
        if(Type_ == BT_Type1 || Type_ == BT_Type4)
        {
            bufferDim = BufferHt + BufferWi;
        }
        else if(Type_ == BT_Type5)
        {
            bufferDim = BufferHt * BufferWi;
        }

        for(int x = 0; x < BufferWi; x++)
        {
            for(int y = 0; y < BufferHt; y++)
            {
                CalculatePixel(x, y, (float)bufferDim, offset, frame, maxframe, level, frameBuffer);
            }
        }
    }

private:
    void CalculatePixel(int x, int y, float bufferDim, double offset, int frame, int maxframe,
                        double level, PixelFrameBuffer& frameBuffer)
    {
        double n;
        double x1;
        double y1;
        double f;
        int    d;
        int    x0;
        int    y0;
        double h = 0.0;
        double dim = (double)bufferDim;

        switch(Type_)
        {
            case BT_Type1:
                n = std::fabs((x * x - y * y) * std::sin(offset + ((x + y) * ButterflyPi2 / dim)));
                d = x * x + y * y;
                if(x == 0 && y == 1)
                {
                    y0 = y + 1;
                    n = std::fabs((x * x - y0 * y0) * std::sin(offset + ((x + y0) * ButterflyPi2 / dim)));
                    d = x * x + y0 * y0;
                }
                if(x == 1 && y == 0)
                {
                    x0 = x + 1;
                    n = std::fabs((x0 * x0 - y * y) * std::sin(offset + ((x0 + y) * ButterflyPi2 / dim)));
                    d = x0 * x0 + y * y;
                }
                h = d > 0.001 ? n / d : 0.0;
                break;

            case BT_Type2:
                f = (frame < maxframe / 2) ? frame + 1 : maxframe - frame;
                x1 = (x - BufferWi / 2.0) / f;
                y1 = (y - BufferHt / 2.0) / f;
                h = std::sqrt(x1 * x1 + y1 * y1);
                break;

            case BT_Type3:
                f = (frame < maxframe / 2) ? frame + 1 : maxframe - frame;
                f = f * 0.1 + BufferHt / 60.0;
                x1 = (x - BufferWi / 2.0) / f;
                y1 = (y - BufferHt / 2.0) / f;
                h = std::sin(x1) * std::cos(y1);
                break;

            case BT_Type4:
            {
                n = ((x * x - y * y) * std::sin(offset + ((x + y) * ButterflyPi2 / dim)));
                d = x * x + y * y;
                x0 = x + 1;
                y0 = y + 1;
                if(x == 0 && y == 1)
                {
                    n = ((x * x - y0 * y0) * std::sin(offset + ((x + y0) * ButterflyPi2 / dim)));
                    d = x * x + y0 * y0;
                }
                if(x == 1 && y == 0)
                {
                    n = ((x0 * x0 - y * y) * std::sin(offset + ((x0 + y) * ButterflyPi2 / dim)));
                    d = x0 * x0 + y * y;
                }
                h = d > 0.001 ? n / d : 0.0;
                double fractpart = h - std::floor(h);
                h = fractpart;
                if(h < 0) h = 1.0 + h;
                break;
            }

            case BT_Type5:
                n = std::fabs((x * x - y * y) * std::sin(offset + ((x + y) * ButterflyPi2 / dim)));
                d = x * x + y * y;
                x0 = x + 1;
                y0 = y + 1;
                if(x == 0 && y == 1)
                {
                    n = std::fabs((x * x - y0 * y0) * std::sin(offset + ((x + y0) * ButterflyPi2 / dim)));
                    d = x * x + y0 * y0;
                }
                if(x == 1 && y == 0)
                {
                    n = std::fabs((x0 * x0 - y * y) * std::sin(offset + ((x0 + y) * ButterflyPi2 / dim)));
                    d = x0 * x0 + y * y;
                }
                h = d > 0.001 ? n / d : 0.0;
                break;

            default:
                break;
        }

        if(Chunks_ <= 1 || (Skips_ != 0 && (int)(h * Chunks_) % Skips_ != 0))
        {
            if(Scheme_ == BCS_Gradient)
            {
                Color color = Gradient_.GetColorAt(h);
                if(level < 1)
                {
                    VixenHSV hsv = VixenHSV::FromRGB(color);
                    hsv.V = VixenHSV::Clamp(hsv.V * level);
                    frameBuffer.SetPixel(x, y, hsv.ToRGB());
                }
                else
                {
                    frameBuffer.SetPixel(x, y, color);
                }
            }
            else
            {
                VixenHSV hsv(h, 1.0, level);
                frameBuffer.SetPixel(x, y, hsv.ToRGB());
            }
        }
        else
        {
            frameBuffer.SetPixel(x, y, UseBaseColor ? BaseColor : Colors::Transparent);
        }
    }

    int ConfigureRepeat() const
    {
        int repeat = Repeat_;
        switch(Type_)
        {
            case BT_Type1:
            case BT_Type5:
                repeat = Repeat_ * 3;
                break;
            case BT_Type4:
                repeat = Repeat_ * 6;
                break;
            default:
                break;
        }
        return repeat;
    }

    double CalculateSpeed(double intervalPos) const
    {
        return ScaleCurveToValue(SpeedCurve_.GetValue(intervalPos), 80, -80) * FrameTime / 50.0;
    }
};

SEQ_REGISTER_EFFECT(FxButterfly, "Butterfly", "Butterfly", "Pixel Lighting", 200, 120, 255,
                    "Applies a butterfly effect to pixel elements: pulsing circles, diagonal boxes or flapping wing patterns.")

}
