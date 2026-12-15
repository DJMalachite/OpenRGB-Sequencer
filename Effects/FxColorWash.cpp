/*---------------------------------------------------------*\
| Colorwash                                                 |
|   Ported from Vixen 3 VixenModules.Effect.ColorWash       |
|   (Copyright Vixen Team, BSD-style licence; see           |
|   THIRD_PARTY_NOTICES.md).                                |
|                                                           |
|   Washes the whole pixel buffer in one colour taken from  |
|   a gradient that moves over time, with optional centre / |
|   outer / inverted fades across either axis.              |
\*---------------------------------------------------------*/

#include "EffectBase.h"

namespace Seq
{

namespace
{
    enum class ColorWashType { Center = 0, Outer = 1, Invert = 2 };
    enum class WashMovementType { Iterations = 0, Speed = 1 };

    const std::vector<std::string>& ColorWashTypeNames()
    {
        static const std::vector<std::string> n = {"Center", "Outer", "Invert"};
        return n;
    }

    const std::vector<std::string>& WashMovementTypeNames()
    {
        static const std::vector<std::string> n = {"Iterations", "Speed"};
        return n;
    }

    ColorGradient DefaultWashGradient()
    {
        return ColorGradient({
            ColorPoint{Colors::Red,  0.0, 0.5},
            ColorPoint{Colors::Lime, 0.5, 0.5},
            ColorPoint{Colors::Blue, 1.0, 0.5}});
    }
}

class FxColorWash : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        /*-------------------------------------------------*\
        | Config                                            |
        \*-------------------------------------------------*/
        s.Enum("Type", "Type", "Configuration", (int)ColorWashType::Center, ColorWashTypeNames());

        s.Enum("MovementType", "Motion", "Configuration", (int)WashMovementType::Iterations, WashMovementTypeNames()).description =
            "Controls how the effect progresses across time between speed or iterations.";

        PropDesc& it = s.Int("Iterations", "Iterations", "Configuration", 1, 1, 20);
        it.description = "Controls the number of times the pattern repeats over the timespan.";
        it.visible = [](const PropertyBag& b) { return b.I("MovementType") != (int)WashMovementType::Speed; };

        PropDesc& sp = s.CurveP("SpeedCurve", "Speed", "Configuration", Curve({{0.0, 23.0}, {100.0, 23.0}}));
        sp.description = "Speed of the colour movement over time.";
        sp.curveIsSpeed = true;
        sp.visible = [](const PropertyBag& b) { return b.I("MovementType") == (int)WashMovementType::Speed; };

        s.Bool("HorizontalFade", "Horizontal Fade", "Configuration", false).description = "Horizontal fade.";
        s.Bool("VerticalFade", "Vertical Fade", "Configuration", false).description = "Vertical fade.";
        s.Bool("Shimmer", "Shimmer", "Configuration", false).description = "Blanks every other frame.";

        /*-------------------------------------------------*\
        | Color                                             |
        \*-------------------------------------------------*/
        s.Gradient("Color", "Color Gradient", "Color", DefaultWashGradient()).description = "Controls the colour of the effect.";

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve({{0.0, 100.0}, {100.0, 100.0}})).description =
            "Controls the brightness of the effect.";
    }

protected:
    void SetupRender() override
    {
        type        = (ColorWashType)P->I("Type");
        movement    = (WashMovementType)P->I("MovementType");
        iterations  = P->I("Iterations");
        speedCurve  = P->Cv("SpeedCurve");
        hFade       = P->B("HorizontalFade");
        vFade       = P->B("VerticalFade");
        shimmer     = P->B("Shimmer");
        gradient    = P->G("Color");
        levelCurve  = P->Cv("LevelCurve");

        halfHt   = (BufferHt - 1) / 2.0;
        halfWi   = (BufferWi - 1) / 2.0;
        position = 0;
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        bool byLocation = Positioning == TargetPositioning::Locations;

        /*-------------------------------------------------*\
        | String mode leaves odd shimmer frames untouched;  |
        | location mode blanks them after advancing.        |
        \*-------------------------------------------------*/
        if(!byLocation && shimmer && frame % 2 != 0)
        {
            return;
        }

        double level       = levelCurve.GetValue(GetEffectTimeIntervalPosition(frame) * 100) / 100;
        int    totalFrames = GetNumberFrames();
        int    iterationFrame = totalFrames > 0 ? (int)(((long long)frame * iterations) % totalFrames) : 0;
        double pos;

        double intervalPosFactor = GetEffectTimeIntervalPosition(frame) * 100;

        if(movement == WashMovementType::Iterations)
        {
            pos = GetEffectTimeIntervalPosition(iterationFrame);
        }
        else
        {
            if(byLocation)
            {
                position += CalculateSpeed(intervalPosFactor) / 1000;
            }
            else
            {
                position += CalculateSpeed(intervalPosFactor) / 1000 * FrameTime / 50.0;
            }
            pos = std::fmod(position, 1.0);
        }

        HSV hsv = HSV::FromRGB(pos < 0 ? gradient.GetColorAt(1 + pos) : gradient.GetColorAt(pos));
        if(byLocation && shimmer && frame % 2 != 0)
        {
            hsv.V = 0;
        }

        for(int x = 0; x < BufferWi; x++)
        {
            for(int y = 0; y < BufferHt; y++)
            {
                double v = CalculateAdjustedV(hsv.V, x, y);
                v *= level;
                if(std::isnan(v)) v = 0;
                HSV hsv2 = hsv;
                hsv2.V = v;
                frameBuffer.SetPixel(x, y, hsv2);
            }
        }
    }

private:
    ColorWashType       type        = ColorWashType::Center;
    WashMovementType    movement    = WashMovementType::Iterations;
    int                 iterations  = 1;
    Curve               speedCurve;
    bool                hFade       = false;
    bool                vFade       = false;
    bool                shimmer     = false;
    ColorGradient       gradient;
    Curve               levelCurve;

    double              halfHt      = 0;
    double              halfWi      = 0;
    double              position    = 0;

    double CalculateAdjustedV(double v, int x, int y) const
    {
        switch(type)
        {
            case ColorWashType::Center:
                if(hFade && halfWi > 0) v *= (float)(1.0 - std::fabs(halfWi - x) / halfWi);
                if(vFade && halfHt > 0) v *= (float)(1.0 - std::fabs(halfHt - y) / halfHt);
                break;
            case ColorWashType::Outer:
                if(hFade && halfWi > 0) v *= (float)(std::fabs(halfWi - x) / halfWi);
                if(vFade && halfHt > 0) v *= (float)(std::fabs(halfHt - y) / halfHt);
                break;
            case ColorWashType::Invert:
                if(hFade && halfWi > 0) v /= (float)(1 - std::fabs(halfWi - x) / halfWi);
                if(vFade && halfHt > 0) v /= (float)(1 - std::fabs(halfHt - y) / halfHt);
                break;
        }
        return v;
    }

    double CalculateSpeed(double intervalPos) const
    {
        return ScaleCurveToValue(speedCurve.GetValue(intervalPos), 100, 0);
    }
};

SEQ_REGISTER_EFFECT(FxColorWash, "ColorWash", "Colorwash", "Pixel Lighting", 120, 200, 255,
                    "Washes the elements in a colour from a moving gradient, with optional fades.")

}
