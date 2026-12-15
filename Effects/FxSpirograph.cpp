/*---------------------------------------------------------*\
| Spirograph                                                |
|   Ported from Vixen 3 Spirograph module.                  |
|   Copyright Vixen Team, BSD-style licence; see            |
|   THIRD_PARTY_NOTICES.md.                                 |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <climits>

namespace Seq
{

namespace
{

enum class SpiroColorType { Standard = 0, Rainbow = 1, Random = 2 };

Curve SpiroFlatCurve(double v)
{
    return Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{v, v});
}

/*---------------------------------------------------------*\
| Convert.ToInt32(double): banker's rounding, throws on     |
| NaN or out of range (reported here as false)              |
\*---------------------------------------------------------*/
bool SpiroToInt32(double v, int& out)
{
    if(!std::isfinite(v)) return false;
    double r = BankersRound(v);
    if(r < (double)INT_MIN || r > (double)INT_MAX) return false;
    out = (int)r;
    return true;
}

/*---------------------------------------------------------*\
| (int)double as .NET 8 on x64: NaN, infinities and values  |
| out of range give int.MinValue                            |
\*---------------------------------------------------------*/
int SpiroTruncInt(double v)
{
    if(!std::isfinite(v) || v <= (double)INT_MIN - 1.0 || v >= (double)INT_MAX + 1.0) return INT_MIN;
    return (int)v;
}

}

class FxSpirograph : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, false);

        PropDesc& sp = s.CurveP("SpeedCurve", "Speed", "Configuration", SpiroFlatCurve(2.0));
        sp.description = "Controls how quickly the spirograph pattern rotates and advances over the effect duration.";
        sp.curveIsSpeed = true;
        s.Int("OCR", "Outer Circle Radius", "Configuration", 88, 1, 200).description =
            "Sets the outer circle radius used to draw the spirograph shape. Larger values expand the pattern outward across the display.";
        s.Int("ICR", "Inner Circle Radius", "Configuration", 21, 1, 200).description =
            "Sets the inner circle radius used to draw the spirograph shape. Smaller values create tighter, more intricate loops.";
        s.CurveP("SpirographRangeCurve", "Spirographs", "Configuration", SpiroFlatCurve(33.0)).description =
            "Controls how much of the spirograph path is drawn. Higher values create longer, denser patterns.";
        s.CurveP("DistanceCurve", "Distance", "Configuration", SpiroFlatCurve(50.0)).description =
            "Sets how far the drawing point is from the centre of the inner circle, changing the size and shape of the loops.";
        s.CurveP("RangeCurve", "Color Range", "Configuration", SpiroFlatCurve(35.0)).description =
            "Controls how colours are spread from the centre of the pattern outward. Higher values stretch the colour bands over a larger area.";
        s.Bool("Animate", "Animate Distance", "Configuration", true).description =
            "When enabled, the drawing distance changes as the effect plays, making the spirograph shape morph over time.";

        s.Enum("Type", "Color Type", "Color", (int)SpiroColorType::Standard, {"Standard", "Rainbow", "Random"}).description =
            "Chooses how colours are applied: Standard uses the selected colours by distance from centre, Rainbow generates random rainbow colours, and Random picks randomly from the selected colours.";
        PropDesc& col = s.GradientList("Colors", "Gradients", "Color",
            {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)});
        col.description = "Controls the colour of the effect.";
        col.visible = [](const PropertyBag& b) { return b.I("Type") != (int)SpiroColorType::Rainbow; };

        s.CurveP("LevelCurve", "Intensity", "Brightness", SpiroFlatCurve(100.0)).description =
            "Controls the brightness of the effect.";
    }

protected:
    void SetupRender() override
    {
        /* Nothing to set up */
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        const std::vector<ColorGradient>& colors = P->GL("Colors");
        SpiroColorType type = (SpiroColorType)P->I("Type");
        bool  animate = P->B("Animate");
        int   ocr = P->I("OCR");
        int   icr = P->I("ICR");

        /*-----------------------------------------------------*\
        | Vixen never lets ICR exceed OCR (its ICR setter sets  |
        | ICR = OCR - 2). The schema cannot cross-validate, so  |
        | the same rule is applied here at render time.         |
        \*-----------------------------------------------------*/
        if(icr > ocr) icr = ocr - 2;

        double intervalPos       = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100;
        double level       = P->Cv("LevelCurve").GetValue(intervalPosFactor) / 100;
        double rangeAdjust = CalculateRange(intervalPosFactor);
        int    i, x, y, xc, yc, colorIdx;
        int    mod1440, d_mod;
        double state = frame * CalculateSpeed(intervalPosFactor);
        float  R, r, d, d_orig, t;
        double hyp, x2, y2;
        Color  col;
        int    colorcnt = (int)colors.size();
        xc = BufferWi / 2;
        yc = BufferHt / 2;
        R = (float)(xc * (ocr / 100.0));    /* radius of the large circle fits the width */
        r = (float)(xc * (icr / 100.0));
        if(r > R) r = R;
        d = (float)(xc * (CalculateDistance(intervalPosFactor) / 100.0));

        /*-----------------------------------------------------*\
        | Hypotrochoid: a point at distance d from the centre   |
        | of a circle of radius r rolling inside radius R.      |
        | Vixen wraps the loop in try/catch, so any exception   |
        | (overflow, bad colour index) ends the frame early;    |
        | the early returns below reproduce that.               |
        \*-----------------------------------------------------*/
        if(!SpiroToInt32(std::fmod(state, 1440.0), mod1440)) return;
        d_orig = d;
        double spiroRange = CalculateSpirographRange(intervalPosFactor);
        for(i = 1; i <= spiroRange * 18; i++)
        {
            if(animate) d = (float)(SpiroTruncInt(d_orig + state / 2) % 100);
            t = (float)((i + mod1440) * PI / 180);
            float ratio = (R - r) / r;
            if(!SpiroToInt32((R - r) * std::cos((double)t) + d * std::cos((double)(ratio * t)) + xc, x)) return;
            if(!SpiroToInt32((R - r) * std::sin((double)t) + d * std::sin((double)(ratio * t)) + yc, y)) return;

            if(colorcnt > 0) d_mod = (int)BankersRound(rangeAdjust / colorcnt);
            else             d_mod = 1;

            x2  = std::pow((double)(x - xc), 2);
            y2  = std::pow((double)(y - yc), 2);
            hyp = std::sqrt(x2 + y2) / rangeAdjust * 100.0;

            switch(type)
            {
                case SpiroColorType::Random:
                    colorIdx = Rand.Next(0, colorcnt);
                    break;
                case SpiroColorType::Rainbow:
                    colorIdx = 1;
                    break;
                default:
                    colorIdx = SpiroTruncInt(hyp / d_mod);
                    break;
            }
            if(colorIdx >= colorcnt) colorIdx = colorcnt - 1;

            if(type != SpiroColorType::Rainbow)
            {
                if(colorIdx < 0) return;    /* Vixen: index exception */
                col = colors[colorIdx].GetColorAt(intervalPosFactor / 100);
                if(level < 1)
                {
                    HSV hsv = HSV::FromRGB(col);
                    hsv.V = hsv.V * level;
                    col = hsv.ToRGB();
                }
            }
            else
            {
                HSV hsv(Rand.Next() % 1000 / 1000.0f, 1.0f, 1.0f * level);
                col = hsv.ToRGB();
            }
            frameBuffer.SetPixel(x, y, col);
        }
    }

private:
    double CalculateSpeed(double ipf) const
    {
        return ScaleCurveToValue(P->Cv("SpeedCurve").GetValue(ipf), 100, 0);
    }

    double CalculateDistance(double ipf) const
    {
        double value = ScaleCurveToValue(P->Cv("DistanceCurve").GetValue(ipf), 100, 1);
        if(value < 1) value = 1;
        return value;
    }

    double CalculateRange(double ipf) const
    {
        return ScaleCurveToValue(P->Cv("RangeCurve").GetValue(ipf), 200, 1);
    }

    double CalculateSpirographRange(double ipf) const
    {
        return ScaleCurveToValue(P->Cv("SpirographRangeCurve").GetValue(ipf), 300, 1);
    }
};

SEQ_REGISTER_EFFECT(FxSpirograph, "Spirograph", "Spirograph", "Pixel Lighting", 200, 140, 255,
                    "Applies a spirograph-like effect to pixel elements.")

}
