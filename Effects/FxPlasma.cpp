/*---------------------------------------------------------*\
| Plasma                                                    |
|   Ported from Vixen 3 VixenModules.Effect.Plasma          |
|   (Plasma.cs, PlasmaData.cs, PlasmaColorType.cs).         |
|                                                           |
|   Vixen 3 is Copyright Vixen Team, BSD-style licence;     |
|   see THIRD_PARTY_NOTICES.md.                             |
\*---------------------------------------------------------*/

#include "EffectBase.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace Seq
{

namespace
{

enum PlasmaColorType
{
    PCT_Normal = 0,     /* Custom         */
    PCT_Preset1,        /* Red & Green    */
    PCT_Preset2,        /* Blue & Green   */
    PCT_Preset3,        /* Rainbow        */
    PCT_Preset4         /* Black & White  */
};

constexpr double PlasmaPi = 3.14159265358979323846;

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

class FxPlasma : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        PropDesc& sp = s.CurveP("SpeedCurve", "Speed", "Configuration", Curve({0.0, 100.0}, {10.0, 10.0}));
        sp.description = "Controls the speed of the plasma.";
        sp.curveIsSpeed = true;

        s.Int("PlasmaStyle", "Plasma Style", "Configuration", 1, 1, 10).description =
            "Controls the style of the plasma.";

        s.CurveP("LineDensityCurve", "Line Density", "Configuration", Curve({0.0, 100.0}, {10.0, 10.0})).description =
            "Controls the density of the plasma lines.";

        s.Enum("ColorType", "Color type", "Color", PCT_Normal,
               {"Custom", "Red & Green", "Blue & Green", "Rainbow", "Black & White"}).description =
            "Selects custom gradients or one of the preset colour schemes.";

        PropDesc& cl = s.GradientList("Colors", "Gradients", "Color",
                                      {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)});
        cl.description = "Controls the colour of the effect.";
        cl.visible = [](const PropertyBag& b) { return b.I("ColorType") == PCT_Normal; };

        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve(Curve::Type::Flat100)).description =
            "Controls the brightness of the effect.";
    }

protected:
    Curve                       SpeedCurve_;
    Curve                       LineDensityCurve_;
    Curve                       LevelCurve_;
    int                         PlasmaStyle_ = 1;
    int                         ColorType_   = PCT_Normal;
    std::vector<ColorGradient>  Colors_;

    void SetupRender() override
    {
        SpeedCurve_       = P->Cv("SpeedCurve");
        LineDensityCurve_ = P->Cv("LineDensityCurve");
        LevelCurve_       = P->Cv("LevelCurve");
        PlasmaStyle_      = P->I("PlasmaStyle");
        ColorType_        = P->I("ColorType");
        Colors_           = P->GL("Colors");
    }

    /*-----------------------------------------------------*\
    | Location mode in Vixen maps each node to              |
    | (x - xMin, yMax - y) before the same maths; the       |
    | framework's location buffer uses those coordinates,   |
    | so this one path serves both modes.                   |
    \*-----------------------------------------------------*/
    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        double intervalPos       = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100;
        double speed             = CalculateSpeed(intervalPosFactor);
        double position          = intervalPosFactor * speed;
        double plasmaSpeed       = (101 - speed) * 3;
        double time              = (position + 1.0) / plasmaSpeed;
        double level             = LevelCurve_.GetValue(intervalPosFactor) / 100;
        double lineDensity       = CalculateLineDensity(intervalPosFactor) * PlasmaPi;

        for(int x = 0; x < BufferWi; x++)
        {
            for(int y = 0; y < BufferHt; y++)
            {
                CalculatePixel(x, y, time, frame, level, frameBuffer, lineDensity);
            }
        }
    }

private:
    /* (sin + 1) * 128 reaches 256 at an exact peak, where .NET's         */
    /* Color.FromArgb would throw; Color::FromArgb clamps to 255 instead. */
    static int Chan(double v)
    {
        return (int)v;
    }

    void CalculatePixel(int x, int y, double time, int frame, double level, PixelFrameBuffer& frameBuffer, double lineDensity)
    {
        /* C#: ((float) x / (BufferWi)) is a single-precision divide */
        double rx = (float)x / BufferWi;
        double ry = (float)y / BufferHt;

        double v = std::sin(rx * 10 + time);
        v += std::sin(10 * (rx * std::sin(time / 2) + ry * std::cos(time / 3)) + time);
        double cx = rx + .5 * std::sin(time / 5);
        double cy = ry + .5 * std::cos(time / 3);
        v += std::sin(std::sqrt((PlasmaStyle_ * 50) * ((cx * cx) + (cy * cy)) + time));
        v += std::sin(rx + time);
        v += std::sin((ry + time) / 2.0);
        v += std::sin((rx + ry + time) / 2.0);
        v += std::sin(std::sqrt(rx * rx + ry * ry) + time);
        v = v / 2.0;

        Color color = Colors::Transparent;
        switch(ColorType_)
        {
            case PCT_Normal:
            {
                /* Vixen's precedence: sin(...) + (1 * 0.5) */
                double h = std::sin(v * lineDensity + 2 * PlasmaPi / 3) + 1 * 0.5;
                color = GetMultiColorBlend(h / 2, frame);
                break;
            }
            case PCT_Preset1:
                color = Color::FromArgb(255,
                                        Chan((std::sin(v * lineDensity) + 1) * 128),
                                        Chan((std::cos(v * lineDensity) + 1) * 128),
                                        0);
                break;
            case PCT_Preset2:
                /* Vixen calls Color.FromArgb(1, g, b): red is 1 */
                color = Color::FromArgb(255,
                                        1,
                                        Chan((std::cos(v * lineDensity) + 1) * 128),
                                        Chan((std::sin(v * lineDensity) + 1) * 128));
                break;
            case PCT_Preset3:
                color = Color::FromArgb(255,
                                        Chan((std::sin(v * lineDensity) + 1) * 128),
                                        Chan((std::sin(v * lineDensity + 2 * PlasmaPi / 3) + 1) * 128),
                                        Chan((std::sin(v * lineDensity + 4 * PlasmaPi / 3) + 1) * 128));
                break;
            case PCT_Preset4:
            {
                int c = Chan((std::sin(v * lineDensity) + 1) * 128);
                color = Color::FromArgb(255, c, c, c);
                break;
            }
            default:
                break;
        }

        if(level < 1)
        {
            VixenHSV hsv = VixenHSV::FromRGB(color);
            hsv.V = VixenHSV::Clamp(hsv.V * level);
            color = hsv.ToRGB();
        }

        frameBuffer.SetPixel(x, y, color);
    }

    double CalculateSpeed(double intervalPos) const
    {
        return ScaleCurveToValue(SpeedCurve_.GetValue(intervalPos), 100, 0);
    }

    double CalculateLineDensity(double intervalPos) const
    {
        double value = ScaleCurveToValue(LineDensityCurve_.GetValue(intervalPos), 10, 1);
        if(value < 1) value = 1;
        return value;
    }

    Color GetMultiColorBlend(double n, int frame) const
    {
        int colorcnt = (int)Colors_.size();
        if(colorcnt == 0) return Colors::Transparent;   /* Vixen would throw */
        if(colorcnt <= 1)
        {
            return Colors_[0].GetColorAt(GetEffectTimeIntervalPosition(frame));
        }
        if(n >= 1.0) n = 0.99999;
        if(n < 0.0) n = 0.0;
        int coloridx1 = (int)std::floor(n * colorcnt);
        int coloridx2 = (coloridx1 + 1) % colorcnt;
        double ratio = n * colorcnt - coloridx1;
        return Get2ColorBlend(coloridx1, coloridx2, ratio, frame);
    }

    Color Get2ColorBlend(int coloridx1, int coloridx2, double ratio, int frame) const
    {
        double pos = GetEffectTimeIntervalPosition(frame);
        Color c1 = Colors_[coloridx1].GetColorAt(pos);
        Color c2 = Colors_[coloridx2].GetColorAt(pos);
        return Color::FromArgb(255, ChannelBlend(c1.r, c2.r, ratio), ChannelBlend(c1.g, c2.g, ratio), ChannelBlend(c1.b, c2.b, ratio));
    }

    static int ChannelBlend(int c1, int c2, double ratio)
    {
        return c1 + (int)std::floor(ratio * (c2 - c1) + 0.5);
    }
};

SEQ_REGISTER_EFFECT(FxPlasma, "Plasma", "Plasma", "Pixel Lighting", 120, 200, 255,
                    "Applies a plasma like effect to pixel elements.")

}
