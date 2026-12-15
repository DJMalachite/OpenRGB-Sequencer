/*---------------------------------------------------------*\
| Circles                                                   |
|   Ported from Vixen 3 Circles module (Geoff Armstrong).   |
|   Concentric rings that radiate in or out from a movable  |
|   centre, coloured from a list of gradients.              |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include <algorithm>
#include <cmath>
#include "EffectBase.h"

namespace Seq
{

namespace
{

enum class CircleFill { Fade = 0, Empty = 1, GradientOverTime = 2, GradientOverElement = 3 };
enum class CircleRadialDirection { Out = 0, In = 1 };

}

class FxCircles : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        /*-------------------------------------------------*\
        | Configuration                                     |
        \*-------------------------------------------------*/
        s.Enum("CircleFill", "Fill", "Configuration", (int)CircleFill::Fade,
               {"Fade", "Empty", "Gradient over Time", "Gradient over Element"}).description =
            "Changes the way the circle is filled.";
        s.Enum("CircleRadialDirection", "Direction", "Configuration", (int)CircleRadialDirection::Out,
               {"Out", "In"}).description = "Changes the direction of the effect to In or Out.";
        s.CurveP("CenterSpeedCurve", "Speed", "Configuration", Curve(8.0)).description =
            "Speed of the radial pattern.";
        s.CurveP("SizeCurve", "Size", "Configuration", Curve(100.0)).description =
            "Size of the radial effect.";
        s.CurveP("CircleCountCurve", "Circles", "Configuration", Curve(70.0)).description =
            "Adjust the number of circles or radial patterns in the effect.";
        PropDesc& ew = s.CurveP("CircleEdgeWidthCurve", "Width", "Configuration", Curve(1.0));
        ew.description = "Width of the individual circles, may need to increase when using Locations.";
        ew.visible = [](const PropertyBag& b) { return b.I("CircleFill") == (int)CircleFill::Empty; };

        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        s.CurveP("XOffsetCurve", "Horizontal Offset", "Movement", Curve(50.0)).description =
            "Controls the centre positioning of the effect in the horizontal plane.";
        s.CurveP("YOffsetCurve", "Vertical Offset", "Movement", Curve(50.0)).description =
            "Controls the centre positioning of the effect in the vertical plane.";

        /*-------------------------------------------------*\
        | Colour                                            |
        \*-------------------------------------------------*/
        s.GradientList("Colors", "Gradients", "Color",
                       {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)})
            .description = "Controls the colour of the effect.";

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve(100.0)).description =
            "Controls the brightness of the effect.";
    }

protected:
    void SetupRender() override
    {
        fill        = (CircleFill)P->I("CircleFill");
        direction   = (CircleRadialDirection)P->I("CircleRadialDirection");
        speedCurve  = &P->Cv("CenterSpeedCurve");
        sizeCurve   = &P->Cv("SizeCurve");
        countCurve  = &P->Cv("CircleCountCurve");
        edgeCurve   = &P->Cv("CircleEdgeWidthCurve");
        xOffCurve   = &P->Cv("XOffsetCurve");
        yOffCurve   = &P->Cv("YOffsetCurve");
        levelCurve  = &P->Cv("LevelCurve");
        colors      = &P->GL("Colors");

        maxBuffer   = std::max(BufferHt - 1, BufferWi - 1);

        /*-------------------------------------------------*\
        | Vixen keeps _circleCount as a field that starts   |
        | at 0 and is only updated after the per-frame      |
        | radius maths, so frame 0 of a fresh effect        |
        | instance renders nothing (NaN radii).             |
        \*-------------------------------------------------*/
        circleCount = 0;
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        if(colors->empty()) return;

        int    bufferHt          = BufferHt;
        int    bufferWi          = BufferWi;
        double intervalPos       = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100;
        int    xOffset           = CalculateXOffset(intervalPosFactor);
        int    yOffset           = CalculateYOffset(intervalPosFactor);
        double level             = levelCurve->GetValue(intervalPosFactor) / 100;
        double radius1           = CalculateRadialSize(intervalPosFactor);
        double radius            = radius1 / 2 / circleCount;
        double currentRadius     = radius;
        double edgeWidth         = CalculateEdgeWidth(intervalPosFactor, currentRadius);
        double barht             = maxBuffer / circleCount;
        if(fill == CircleFill::Empty || fill == CircleFill::Fade) barht /= circleCount;
        if(barht < 1) barht = 1;
        double blockHt           = colors->size() * barht;
        double foffset           = std::fmod(frame * CalculateCenterSpeed(intervalPosFactor) / 4, blockHt + 1);
        barht = barht > 0 ? barht : 1;

        /*-------------------------------------------------*\
        | Location rendering in Vixen halves the count      |
        \*-------------------------------------------------*/
        circleCount = CalculateCircleCount(intervalPosFactor);
        if(Positioning == TargetPositioning::Locations) circleCount /= 2;
        if(fill == CircleFill::Fade || fill == CircleFill::Empty) circleCount /= 5;

        for(int y = 0; y < bufferHt; y++)
        {
            for(int x = 0; x < bufferWi; x++)
            {
                CalculatePixel(x, y, level, frameBuffer, intervalPos, radius, radius1, currentRadius,
                               foffset, barht, blockHt, bufferWi, bufferHt, xOffset, yOffset, edgeWidth);
            }
        }
    }

private:
    CircleFill                          fill = CircleFill::Fade;
    CircleRadialDirection               direction = CircleRadialDirection::Out;
    const Curve*                        speedCurve = nullptr;
    const Curve*                        sizeCurve = nullptr;
    const Curve*                        countCurve = nullptr;
    const Curve*                        edgeCurve = nullptr;
    const Curve*                        xOffCurve = nullptr;
    const Curve*                        yOffCurve = nullptr;
    const Curve*                        levelCurve = nullptr;
    const std::vector<ColorGradient>*   colors = nullptr;

    double  circleCount = 0;
    int     maxBuffer = 0;

    /*-----------------------------------------------------*\
    | The framework already hands location targets over as  |
    | a zero-based, Y-up buffer, which is exactly what      |
    | Vixen's location branch converts to before drawing.   |
    \*-----------------------------------------------------*/
    void CalculatePixel(int x, int y, double level, PixelFrameBuffer& frameBuffer, double intervalPos,
                        double radius, double radius1, double currentRadius, double foffset, double barht,
                        double blockHt, int bufferWi, int bufferHt, int xOffset, int yOffset, double edgeWidth)
    {
        int yCoord = y;
        int xCoord = x;

        /* Vixen's shortcut (note it tests y against the width too) */
        int halfWi = (bufferWi - 1) / 2;
        if((y >= halfWi + radius1 + 1 || y <= halfWi - radius1) &&
           (x >= halfWi + radius1 + 1 || x <= halfWi - radius1)) return;

        Point  centre{(bufferWi - 1) / 2, (bufferHt - 1) / 2};
        double distanceFromBallCenter = DistanceFromPoint(centre, x + xOffset, y + yOffset);

        int distance = distanceFromBallCenter > 1.4 && distanceFromBallCenter < 1.51
            ? 2
            : (int)BankersRound(distanceFromBallCenter);

        radius = radius * circleCount;
        bool finished;

        switch(direction)
        {
            case CircleRadialDirection::In:
                for(int i = 0; i <= circleCount; i++)
                {
                    finished = SetFramePixel(i, foffset, blockHt, barht, intervalPos, level, frameBuffer, xCoord, yCoord,
                                             distance, radius, currentRadius, radius1, edgeWidth);
                    if(finished) return;
                    radius = radius - currentRadius;
                }
                break;
            case CircleRadialDirection::Out:
                for(int i = (int)circleCount; i >= 0; i--)
                {
                    finished = SetFramePixel(i, foffset, blockHt, barht, intervalPos, level, frameBuffer, xCoord, yCoord,
                                             distance, radius, currentRadius, radius1, edgeWidth);
                    if(finished) return;
                    radius = radius - currentRadius;
                }
                break;
        }
    }

    bool SetFramePixel(int i, double foffset, double blockHt, double barht, double intervalPos, double level,
                       PixelFrameBuffer& frameBuffer, int xCoord, int yCoord, int distance, double radius,
                       double currentRadius, double radius1, double edgeWidth)
    {
        if(distance <= radius && distance >= radius - currentRadius)
        {
            double n = i - foffset + blockHt;

            double idx = std::fmod(n, blockHt) / barht;
            if(!std::isfinite(idx)) return false;
            int colorIndex = (int)idx;
            colorIndex = std::clamp(colorIndex, 0, (int)colors->size() - 1);

            Color color = (*colors)[colorIndex].GetColorAt(intervalPos);
            switch(fill)
            {
                case CircleFill::GradientOverElement:
                    color = (*colors)[colorIndex].GetColorAt((1 / radius1) * radius);
                    break;
                case CircleFill::Empty:
                    if(!(distance >= radius - edgeWidth)) return false;
                    break;
                case CircleFill::Fade:
                {
                    HSV hsv = HSV::FromRGB(color);
                    hsv.V *= 1.0 - distance / radius * level;
                    frameBuffer.SetPixel(xCoord, yCoord, hsv);
                    return true;
                }
                default:
                    break;
            }
            if(level < 1)
            {
                HSV hsv = HSV::FromRGB(color);
                hsv.V = hsv.V * level;
                color = hsv.ToRGB();
            }
            frameBuffer.SetPixel(xCoord, yCoord, color);
            return true;
        }

        return false;
    }

    double CalculateCenterSpeed(double intervalPos) const
    {
        return ScaleCurveToValue(speedCurve->GetValue(intervalPos), 10, 0) * FrameTime / 50.0;
    }

    double CalculateRadialSize(double intervalPos) const
    {
        return ScaleCurveToValue(sizeCurve->GetValue(intervalPos), maxBuffer * 1.1, 1);
    }

    double CalculateEdgeWidth(double intervalPosFactor, double currentRadius) const
    {
        double value = ScaleCurveToValue(edgeCurve->GetValue(intervalPosFactor), currentRadius, 1);
        if(value < 1) value = 1;
        return value;
    }

    double CalculateCircleCount(double intervalPosFactor) const
    {
        double value = (int)ScaleCurveToValue(countCurve->GetValue(intervalPosFactor), maxBuffer / 2.0, 1);
        if(value < 1) value = 1;
        return value;
    }

    int CalculateXOffset(double intervalPos) const
    {
        return (int)ScaleCurveToValue(xOffCurve->GetValue(intervalPos), -maxBuffer * 1.1, maxBuffer * 1.1);
    }

    int CalculateYOffset(double intervalPos) const
    {
        return (int)ScaleCurveToValue(yOffCurve->GetValue(intervalPos), -maxBuffer * 1.1, maxBuffer * 1.1);
    }
};

SEQ_REGISTER_EFFECT(FxCircles, "Circles", "Circles", "Pixel Lighting", 120, 200, 255,
                    "Applies circle-like effects to pixel elements.")

}
