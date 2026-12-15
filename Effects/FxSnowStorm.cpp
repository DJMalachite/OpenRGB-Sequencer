/*---------------------------------------------------------*\
| FxSnowStorm.cpp                                           |
|                                                           |
|   Port of the Vixen 3 SnowStorm pixel effect: flakes      |
|   that drift on a weighted random walk, each trailing a   |
|   fading tail.                                            |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <cmath>
#include <vector>

namespace Seq
{

namespace
{

enum class SnowStormColour { RainBow = 0, Range = 1, Palette = 2, Gradient = 3 };

struct SnowstormClass
{
    std::vector<Point>  Points;
    HSV                 Hsv;
    int                 Idx     = 0;
    int                 SsDecay = 0;
    int                 Color   = 0;
    bool                Expired = false;
};

Point SnowstormVector(int idx)
{
    Point xy;
    switch(idx)
    {
        case 0:  xy.X = -1; xy.Y =  0; break;
        case 1:  xy.X = -1; xy.Y = -1; break;
        case 2:  xy.X =  0; xy.Y = -1; break;
        case 3:  xy.X =  1; xy.Y = -1; break;
        case 4:  xy.X =  1; xy.Y =  0; break;
        case 5:  xy.X =  1; xy.Y =  1; break;
        case 6:  xy.X =  0; xy.Y =  1; break;
        default: xy.X = -1; xy.Y =  1; break;
    }
    return xy;
}

}

class FxSnowStorm : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, false);

        s.CurveP("SpeedCurve", "Speed", "Config", Curve({{0, 50}, {100, 50}})).description = "Speed of the flakes.";
        s.CurveP("CountCurve", "Count", "Config", Curve({{0, 10}, {100, 10}})).description = "Number of flakes.";
        s.CurveP("LengthCurve", "Length", "Config", Curve({{0, 25}, {100, 25}})).description = "Length of each flake's tail.";
        s.Bool("ReverseDirection", "Reverse Direction", "Config", false).description = "Mirrors the storm horizontally.";

        s.Enum("ColorType", "Color Type", "Color", (int)SnowStormColour::Palette,
               {"Rainbow", "Range", "Palette", "Gradient"}).description = "How each flake's colour is chosen.";
        PropDesc& cols = s.GradientList("Colors", "Color", "Color",
                                        {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)});
        cols.description = "Colours used for the flakes.";
        cols.visible = [](const PropertyBag& b) { return b.I("ColorType") != (int)SnowStormColour::RainBow; };

        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve({{0, 100}, {100, 100}})).description = "Brightness";
    }

protected:
    SnowStormColour             ColorType = SnowStormColour::Palette;
    bool                        ReverseDirection = false;
    std::vector<ColorGradient>  ColorsList;

    double                      gradientPosition = 0;
    std::vector<SnowstormClass> snowstormItems;

    int     RandI()         { return Rand.Next(); }
    double  RandDouble()    { return Rand.NextDouble(); }

    void SetupRender() override
    {
        ColorType        = (SnowStormColour)P->I("ColorType");
        ReverseDirection = P->B("ReverseDirection");
        ColorsList       = P->GL("Colors");
        if(ColorsList.empty()) ColorsList.push_back(ColorGradient(Colors::White));
        gradientPosition = 0;
        snowstormItems.clear();
    }

    void CleanUpRender() override
    {
        snowstormItems.clear();
    }

    void SnowstormAdvance(SnowstormClass& ssItem)
    {
        const int cnt = 8;  /* integers in each set in arr[] */
        /* 2 sets of 8 numbers, each of which add up to 100 */
        static const int arr[] = {30, 20, 10, 5, 0, 5, 10, 20, 20, 15, 10, 10, 10, 10, 10, 15};
        Point adv = SnowstormVector(7);
        int i0 = ssItem.Idx % 7 <= 4 ? 0 : cnt;
        int r = RandI() % 100;
        for(int i = 0, val = 0; i < cnt; i++)
        {
            val += arr[i0 + i];
            if(r < val)
            {
                adv = SnowstormVector(i);
                break;
            }
        }
        if(ssItem.Idx % 3 == 0)
        {
            adv.X *= 2;
            adv.Y *= 2;
        }
        Point xy = ssItem.Points.back();
        xy.X += adv.X;
        xy.Y += adv.Y;

        xy.X %= BufferWi;
        xy.Y %= BufferHt;
        if(xy.X < 0) xy.X += BufferWi;
        if(xy.Y < 0) xy.Y += BufferHt;
        ssItem.Points.push_back(xy);
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        int colorcnt = (int)ColorsList.size();
        double intervalPos = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100;
        double adjustSpeed = CalculateSpeed(intervalPosFactor);
        /* Convert.ToInt32 and Math.Round both round half to even */
        int count = (int)BankersRound(BufferWi * BufferHt * CalculateCount(intervalPosFactor) / 2000) + 1;
        int tailLength = (int)BankersRound(BufferWi * BufferHt * CalculateLength(intervalPosFactor) / 2000 + 2);
        double level = P->Cv("LevelCurve").GetValue(intervalPosFactor) / 100;
        Point xy;
        int r;
        if(frame == 0)
        {
            snowstormItems.clear();
        }

        /* create snowstorm elements */
        for(int i = 0; i < count; i++)
        {
            if((int)snowstormItems.size() < count)
            {
                SnowstormClass ssItem;
                ssItem.Idx = i;
                ssItem.SsDecay = 0;
                switch(ColorType)
                {
                    case SnowStormColour::Range:  /* Two random colours from the list per flake */
                    {
                        HSV a = HSV::FromRGB(ColorsList[RandI() % colorcnt].GetColorAt((intervalPosFactor) / 100));
                        HSV b = HSV::FromRGB(ColorsList[RandI() % colorcnt].GetColorAt((intervalPosFactor) / 100));
                        ssItem.Hsv = SetRangeColor(a, b);
                        break;
                    }
                    case SnowStormColour::Palette:  /* All colours are used */
                        ssItem.Hsv = HSV::FromRGB(ColorsList[RandI() % colorcnt].GetColorAt((intervalPosFactor) / 100));
                        break;
                    case SnowStormColour::Gradient:
                        ssItem.Color = RandI() % colorcnt;
                        gradientPosition = 100 / (double)tailLength / 100;
                        ssItem.Hsv = HSV::FromRGB(ColorsList[ssItem.Color].GetColorAt(0));
                        break;
                    default:
                        break;
                }

                /* start in a random state */
                r = RandI() % (2 * tailLength);
                if(r > 0)
                {
                    xy.X = RandI() % BufferWi;
                    xy.Y = RandI() % BufferHt;
                    ssItem.Points.push_back(xy);
                }
                if(r >= tailLength)
                {
                    ssItem.SsDecay = r - tailLength;
                    r = tailLength;
                }
                for(int j = 1; j < r; j++)
                {
                    SnowstormAdvance(ssItem);
                }
                snowstormItems.push_back(std::move(ssItem));
            }
        }

        /* render snowstorm items */
        for(SnowstormClass& it : snowstormItems)
        {
            if(it.Points.empty())
            {
                xy.X = RandI() % BufferWi;
                xy.Y = RandI() % BufferHt;
                it.Points.push_back(xy);
            }
            else if(RandI() % 20 < adjustSpeed)
            {
                SnowstormAdvance(it);
            }
            int sz = (int)it.Points.size();
            for(int pt = 0; pt < sz; pt++)
            {
                switch(ColorType)
                {
                    case SnowStormColour::RainBow:  /* No user colours are used for Rainbow */
                        it.Hsv.H = RandI() % 1000 / 1000.0f;
                        it.Hsv.S = 1.0f;
                        it.Hsv.V = 1.0f;
                        break;
                    case SnowStormColour::Gradient:
                        it.Hsv = HSV::FromRGB(ColorsList[it.Color].GetColorAt(gradientPosition * pt));
                        break;
                    default:
                        break;
                }
                HSV hsv = it.Hsv;
                /* Vixen's HSV clips V to 0..1 on every assignment */
                hsv.V = HSV::Clamp((float)(1.0 - (double)(sz - pt + it.SsDecay) / tailLength), 0, 1);
                hsv.V = HSV::Clamp(hsv.V * level, 0, 1);
                const Point& p = it.Points[pt];
                if(p.X >= BufferWi - 1 || p.Y >= BufferHt - 1 || p.X <= 1 || p.Y <= 1)
                {
                    it.Expired = true;  /* reached the edge of the grid */
                    break;
                }
                if(hsv.V < 0.0) hsv.V = 0.0f;
                if(!ReverseDirection)
                {
                    frameBuffer.SetPixel(p.X, p.Y, hsv);
                }
                else
                {
                    frameBuffer.SetPixel(BufferWi - p.X, p.Y, hsv);
                }
            }
        }

        /* delete old snowstorms */
        size_t w = 0;
        for(size_t i = 0; i < snowstormItems.size(); i++)
        {
            if(!snowstormItems[i].Expired)
            {
                if(w != i) snowstormItems[w] = std::move(snowstormItems[i]);
                w++;
            }
        }
        snowstormItems.resize(w);
    }

private:
    double CalculateLength(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("LengthCurve").GetValue(intervalPos), 20, 1);
    }

    double CalculateCount(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("CountCurve").GetValue(intervalPos), 100, 1);
    }

    double CalculateSpeed(double intervalPos) const
    {
        double value = ScaleCurveToValue(P->Cv("SpeedCurve").GetValue(intervalPos), 100, 1) * FrameTime / 50.0;
        if(value < 1) value = 1;
        return value;
    }

    /* A random number between num1 and num2 */
    float RandomRange(double num1, double num2)
    {
        double hi, lo;
        if(num1 < num2)
        {
            lo = num1;
            hi = num2;
        }
        else
        {
            lo = num2;
            hi = num1;
        }
        return (float)(RandDouble() * (hi - lo) + lo);
    }

    HSV SetRangeColor(const HSV& hsv, const HSV& hsv1)
    {
        float h = RandomRange(hsv.H, hsv1.H);
        float s = RandomRange(hsv.S, hsv1.S);
        return HSV(h, s, 1.0f);
    }
};

SEQ_REGISTER_EFFECT(FxSnowStorm, "SnowStorm", "Snowstorm", "Pixel Lighting", 200, 230, 255,
                    "Flakes drift on a random walk, each trailing a fading tail.")

}
