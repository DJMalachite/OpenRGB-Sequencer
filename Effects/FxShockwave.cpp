/*---------------------------------------------------------*\
| FxShockwave.cpp                                           |
|                                                           |
|   Port of the Vixen 3 Shockwave pixel effect: an          |
|   expanding circular or diamond ring, with string and     |
|   location rendering paths as in Vixen.                   |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <cmath>

namespace Seq
{

namespace
{

enum class ShockWaveType { Circle = 0, Diamond = 1 };

double ShockDistanceFromCenter(const Point& center, const Point& point)
{
    return std::sqrt(std::pow((double)(point.X - center.X), 2) + std::pow((double)(point.Y - center.Y), 2));
}

bool ShockContainsRing(double distance, double innerRadius, double outerRadius)
{
    return distance <= outerRadius && distance >= innerRadius;
}

HSV ShockGetColor(const Color& color, double intensity)
{
    HSV hsv = HSV::FromRGB(color);
    hsv.V = hsv.V * intensity;
    return hsv;
}

/*---------------------------------------------------------*\
| Diamond helpers (Shockwave_Diamond.cs)                    |
\*---------------------------------------------------------*/
int ShockCalculateRowWidth(int yStart, int y, int centerY)
{
    int rowWidth = 1;
    for(int h = yStart; h <= y; h++)
    {
        if(h < centerY) rowWidth += 2;
        else            rowWidth -= 2;
    }
    return rowWidth;
}

double ShockIntensityFromCentre(double center, int x, int width)
{
    double distanceAwayFromCenter = std::fabs(x - center);
    if(distanceAwayFromCenter > width) distanceAwayFromCenter = width;
    return 1.0 - distanceAwayFromCenter / width;
}

double ShockCalculateIntensity(int centerX, int x, int width, int rowWidth)
{
    if(x >= centerX)
    {
        double center = centerX + rowWidth / 2 - width / 2;
        return ShockIntensityFromCentre(center, x, width);
    }
    double center = centerX - rowWidth / 2 + width / 2;
    return ShockIntensityFromCentre(center, x, width);
}

/* Location-mode diamond test; Y grows downwards here */
bool ShockDiamondContainsPoint(int x, int y, double outerLength, int centerX, int centerY, int width, double& intensity)
{
    intensity = 1.0;
    int yStart = (int)(centerY - outerLength / 2);
    bool containsPoint = false;
    if(y >= yStart && y < yStart + outerLength)
    {
        int rowWidth = ShockCalculateRowWidth(yStart, y, centerY);
        if(width > rowWidth) width = rowWidth;
        if((x > centerX - rowWidth / 2 && x < centerX - rowWidth / 2 + width) ||
           (x > centerX + rowWidth / 2 - width && x < centerX + rowWidth / 2))
        {
            containsPoint = true;
            intensity = ShockCalculateIntensity(centerX, x, width, rowWidth);
        }
    }
    return containsPoint;
}

int ShockUpdateRowWidth(int y, int rowWidth, int height)
{
    if(y < height / 2) rowWidth += 2;
    else               rowWidth -= 2;
    return rowWidth;
}

double ShockUpdatePixelIntensity(int r, int thickness, double intensity, double intensityIncrement)
{
    if(r <= thickness / 2) intensity += intensityIncrement;
    else                   intensity -= intensityIncrement;
    return intensity;
}

}

class FxShockwave : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        s.Enum("ShockWaveType", "Shape", "Config", 0, {"Circle", "Diamond"}).description = "Shape of the shockwave.";
        s.CurveP("CenterXCurve", "Center X", "Config", Curve({{0, 50}, {100, 50}})).description =
            "Horizontal position of the centre.";
        s.CurveP("CenterYCurve", "Center Y", "Config", Curve({{0, 50}, {100, 50}})).description =
            "Vertical position of the centre.";
        s.CurveP("RadiusCurve", "Radius", "Config", Curve(Curve::Type::RampUp)).description =
            "Radius of the wave over time.";
        s.Bool("ScaledRadius", "Scaled Radius", "Config", true).description =
            "Scales the radius to the size of the display rather than a fixed 750 pixels.";
        s.CurveP("WidthCurve", "Width", "Config", Curve({{0, 2}, {100, 4}})).description =
            "Thickness of the wave over time.";
        s.CurveP("AccelerationCurve", "Acceleration", "Config", Curve({{0, 55}, {100, 55}})).description =
            "Acceleration of the wave.";

        s.Gradient("Color", "Color Gradient", "Color",
                   ColorGradient({{Colors::Red, 0.0, 0.5}, {Colors::Lime, 0.5, 0.5}, {Colors::Blue, 1.0, 0.5}})).description =
            "Colour of the wave over time.";
        s.Bool("BlendEdges", "Blend Edges", "Color", true).description = "Blend the edges of the wave.";
    }

protected:
    ShockWaveType   Type = ShockWaveType::Circle;
    bool            BlendEdges = true;
    bool            ScaledRadius = true;

    void SetupRender() override
    {
        Type         = (ShockWaveType)P->I("ShockWaveType");
        BlendEdges   = P->B("BlendEdges");
        ScaledRadius = P->B("ScaledRadius");
    }

    void RenderEffect(int effectFrame, PixelFrameBuffer& frameBuffer) override
    {
        if(Positioning == TargetPositioning::Locations)
        {
            RenderFrameByLocation(effectFrame, frameBuffer);
            return;
        }

        double intervalPos       = GetEffectTimeIntervalPosition(effectFrame);
        double intervalPosFactor = intervalPos * 100;

        /* Acceleration of the shockwave */
        double effectPositionAdjust = CalculateAcceleration(intervalPos, CalcAcceleration(intervalPosFactor)) * 100.0;

        Color color = P->G("Color").GetColorAt(intervalPos);

        double posX;
        double posY;
        if(Orientation == StringOrientation::Vertical)
        {
            posX = BufferWi * CalculateCenterY(intervalPosFactor) / 100.0;
            posY = BufferHt * CalculateCenterX(intervalPosFactor) / 100.0;
        }
        else
        {
            posX = BufferWi * CalculateCenterX(intervalPosFactor) / 100.0;
            posY = BufferHt * CalculateCenterY(intervalPosFactor) / 100.0;
        }

        double centerRadius = CalculateRadius(effectPositionAdjust, ScaledRadius ? std::max(BufferHt, BufferWi) : 750);
        double width = CalculateWidth(effectPositionAdjust);

        if(Type == ShockWaveType::Circle)
        {
            DrawCircularShockwave(posX, posY, frameBuffer, color, width, centerRadius);
        }
        else
        {
            DrawDiamond((int)(2.0 * centerRadius), (int)width, frameBuffer, (int)posX, (int)posY, color);
        }
    }

private:
    void DrawCircularShockwave(double posX, double posY, PixelFrameBuffer& frameBuffer,
                               const Color& c, double width, double centerRadius)
    {
        double halfWidth = width / 2.0;
        Point centerPoint{(int)posX, (int)posY};
        double radius1 = std::max(0.0, centerRadius - halfWidth);
        double radius2 = centerRadius + halfWidth;

        Point currentPoint;
        for(currentPoint.X = 0; currentPoint.X < BufferWi; currentPoint.X++)
        {
            for(currentPoint.Y = 0; currentPoint.Y < BufferHt; currentPoint.Y++)
            {
                double distance = ShockDistanceFromCenter(centerPoint, currentPoint);
                if(ShockContainsRing(distance, radius1, radius2))
                {
                    if(BlendEdges)
                    {
                        double colorPct = 1.0 - std::fabs(distance - centerRadius) / halfWidth;
                        if(colorPct > 0.0)
                        {
                            frameBuffer.SetPixel(currentPoint.X, currentPoint.Y, ShockGetColor(c, colorPct));
                        }
                    }
                    else
                    {
                        frameBuffer.SetPixel(currentPoint.X, currentPoint.Y, c);
                    }
                }
            }
        }
    }

    void DrawDiamond(int outerLength, int thickness, PixelFrameBuffer& frameBuffer, int centerX, int centerY, const Color& color)
    {
        double intensityIncrement = 1.0 / thickness;
        int yStart = centerY + outerLength / 2;
        int rowWidth = 1;

        /* Draws the diamond from the top down */
        for(int h = 0; h < outerLength; h++)
        {
            /* Left side */
            double intensity = intensityIncrement;
            for(int rw = 0; rw < thickness; rw++)
            {
                if((centerX - rowWidth / 2 + rw) <= centerX)
                {
                    frameBuffer.SetPixel(centerX - rowWidth / 2 + rw, yStart, ShockGetColor(color, BlendEdges ? intensity : 1.0));
                    intensity = ShockUpdatePixelIntensity(rw, thickness, intensity, intensityIncrement);
                }
            }

            /* Right side */
            double intensity2 = intensityIncrement;
            for(int r = 0; r < thickness; r++)
            {
                if(centerX + rowWidth / 2 - r > centerX)
                {
                    frameBuffer.SetPixel(centerX + rowWidth / 2 - r, yStart, ShockGetColor(color, BlendEdges ? intensity2 : 1.0));
                    intensity2 = ShockUpdatePixelIntensity(r, thickness, intensity2, intensityIncrement);
                }
            }

            rowWidth = ShockUpdateRowWidth(h, rowWidth, outerLength);
            yStart -= 1;
        }
    }

    /*-----------------------------------------------------*\
    | RenderEffectByLocation, one frame at a time. Vixen    |
    | works in layout coordinates (Y grows downwards); the  |
    | buffer here has Y growing upwards, so each buffer     |
    | pixel is mapped back to its layout coordinate.        |
    \*-----------------------------------------------------*/
    void RenderFrameByLocation(int effectFrame, PixelFrameBuffer& frameBuffer)
    {
        double intervalPos       = GetEffectTimeIntervalPosition(effectFrame);
        double intervalPosFactor = intervalPos * 100;
        double posX = BufferWi * CalculateCenterX(intervalPosFactor) / 100.0 + BufferWiOffset;
        double posY = BufferHt * (100 - CalculateCenterY(intervalPosFactor)) / 100.0 + BufferHtOffset;

        Point centerPoint{(int)posX, (int)posY};

        double effectPositionAdjust = CalculateAcceleration(intervalPos, CalcAcceleration(intervalPosFactor)) * 100.0;
        Color c = P->G("Color").GetColorAt(intervalPos);
        double centerRadius = CalculateRadius(effectPositionAdjust, ScaledRadius ? std::max(BufferHt, BufferWi) : 750);
        double halfWidth = CalculateWidth(effectPositionAdjust) / 2.0;

        double radius1 = std::max(0.0, centerRadius - halfWidth);
        double radius2 = centerRadius + halfWidth;

        int yTop = BufferHtOffset + BufferHt - 1;
        for(int bx = 0; bx < BufferWi; bx++)
        {
            for(int by = 0; by < BufferHt; by++)
            {
                Point currentPoint{bx + BufferWiOffset, yTop - by};
                double distance = ShockDistanceFromCenter(centerPoint, currentPoint);
                double diamondIntensity = 1.0;

                bool inside = false;
                if(Type == ShockWaveType::Diamond)
                {
                    inside = ShockDiamondContainsPoint(currentPoint.X, currentPoint.Y, radius2 * 2.0, (int)posX, (int)posY,
                                                       (int)(halfWidth * 2.0), diamondIntensity);
                }
                else
                {
                    inside = ShockContainsRing(distance, radius1, radius2);
                }

                if(!inside) continue;

                if(BlendEdges)
                {
                    if(Type == ShockWaveType::Circle)
                    {
                        double colorPct = 1.0 - std::fabs(distance - centerRadius) / halfWidth;
                        if(colorPct > 0.0)
                        {
                            frameBuffer.SetPixel(bx, by, ShockGetColor(c, colorPct));
                        }
                    }
                    else
                    {
                        frameBuffer.SetPixel(bx, by, ShockGetColor(c, diamondIntensity));
                    }
                }
                else
                {
                    frameBuffer.SetPixel(bx, by, c);
                }
            }
        }
    }

    double CalculateWidth(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("WidthCurve").GetValue(intervalPos), 255, 0);
    }

    double CalculateCenterX(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("CenterXCurve").GetValue(intervalPos), 100, 0);
    }

    double CalculateCenterY(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("CenterYCurve").GetValue(intervalPos), 100, 0);
    }

    double CalcAcceleration(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("AccelerationCurve").GetValue(intervalPos), 10, -10);
    }

    double CalculateRadius(double intervalPos, int scale) const
    {
        return ScaleCurveToValue(P->Cv("RadiusCurve").GetValue(intervalPos), scale, 0);
    }
};

SEQ_REGISTER_EFFECT(FxShockwave, "Shockwave", "Shockwave", "Pixel Lighting", 255, 140, 60,
                    "An expanding circular or diamond ring that sweeps out from a centre point.")

}
