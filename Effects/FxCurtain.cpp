/*---------------------------------------------------------*\
| FxCurtain.cpp                                             |
|                                                           |
|   Port of the Vixen 3 Curtain effect (Geoff Armstrong).   |
|   Copyright Vixen Team, BSD-style licence; see            |
|   THIRD_PARTY_NOTICES.md.                                 |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <cmath>

namespace Seq
{

namespace
{

enum CurtainDirection { CurtainOpen = 0, CurtainClose = 1, CurtainOpenClose = 2, CurtainCloseOpen = 3 };
enum CurtainEdge      { EdgeLeft = 0, EdgeCenter = 1, EdgeRight = 2, EdgeBottom = 3, EdgeMiddle = 4, EdgeTop = 5 };
enum CurtainMovement  { MoveIterations = 0, MovePosition = 1 };

/* Gradient sample guarded against the 0/0 a zero-width half produces */
Color SampleGradient(const ColorGradient& g, double pos)
{
    if(std::isnan(pos)) pos = 0;
    return g.GetColorAt(pos);
}

Color ApplyLevel(Color col, double level)
{
    if(level < 1)
    {
        HSV hsv = HSV::FromRGB(col);
        hsv.V *= level;
        col = hsv.ToRGB();
    }
    return col;
}

}

class FxCurtain : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        PropDesc& mt = s.Enum("MovementType", "Motion", "Config", MovePosition, {"Iterations", "Position"});
        mt.description = "Controls how the effect progresses across time between speed or iterations.";

        PropDesc& dir = s.Enum("Direction", "Direction", "Config", CurtainOpen, {"Open", "Close", "Open - Close", "Close - Open"});
        dir.description = "Controls the direction of the effect.";
        dir.visible = [](const PropertyBag& b) { return b.I("MovementType") != MovePosition; };

        PropDesc& pc = s.CurveP("PositionCurve", "Position", "Config", Curve({{0.0, 100.0}, {50.0, 0.0}, {100.0, 100.0}}));
        pc.description = "Position of the curtain edge over time.";
        pc.visible = [](const PropertyBag& b) { return b.I("MovementType") == MovePosition; };

        /* Vixen hides a non-existent "Iterations" property, so Speed always shows */
        s.Int("Speed", "Iterations", "Config", 1, 1, 20).description =
            "Controls the number of times the pattern repeats over the timespan.";

        s.Enum("Edge", "Edge", "Config", EdgeCenter, {"Left", "Center", "Right", "Bottom", "Middle", "Top"}).description = "Edge";
        s.Int("Swag", "Swag", "Config", 1, 0, 10).description = "Swag";

        ColorGradient g;
        g.SetColors({ColorPoint{Colors::Red, 0.0, 0.5}, ColorPoint{Colors::Lime, 1.0, 0.5}});
        s.Gradient("Color", "Color Gradient", "Color", g).description = "Controls the color of the effect.";

        s.CurveP("LevelCurve", "Brightness", "Brightness", Curve(Curve::Type::Flat100)).description =
            "Controls the brightness of the effect.";
        s.Bool("IntensityPerIteration", "Intensity Per Iteration", "Brightness", false).description =
            "Adjusts the Intensity over each iteration.";
    }

protected:
    void SetupRender() override
    {
        direction     = P->I("Direction");
        movementType  = P->I("MovementType");
        speed         = P->I("Speed");
        edge          = P->I("Edge");
        swag          = P->I("Swag");
        gradient      = &P->G("Color");
        levelCurve    = &P->Cv("LevelCurve");
        positionCurve = &P->Cv("PositionCurve");
        intensityPerIteration = P->B("IntensityPerIteration");

        if(direction == CurtainOpen || direction == CurtainOpenClose || movementType == MovePosition)
        {
            lastCurtainDir = 0;
        }
        else
        {
            lastCurtainDir = 1;
        }
        lastCurtainLimit = 0;
        position = 0;
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        std::vector<int> swagArray;
        int curtainDir, xlimit, middle, ylimit;
        int swaglen = BufferHt > 1 ? swag * BufferWi / 40 : 0;

        double timeIntervalPosition = GetEffectTimeIntervalPosition(frame);
        int    nFrames = GetNumberFrames();
        double intervalPosFactor = GetEffectTimeIntervalPosition((frame * speed) % nFrames) * 100;

        position = movementType == MoveIterations
            ? std::fmod(timeIntervalPosition * speed, 1.0)
            : CalculatePosition(intervalPosFactor) / 100;

        double level = intensityPerIteration
            ? levelCurve->GetValue(GetEffectTimeIntervalPosition((frame * speed) % nFrames) * 100) / 100
            : levelCurve->GetValue(timeIntervalPosition * 100) / 100;

        if(swaglen > 0)
        {
            double a = (double)(BufferHt - 1) / (swaglen * swaglen);
            for(int x = 0; x < swaglen; x++)
            {
                swagArray.push_back((int)(a * x * x));
            }
        }

        if(movementType == MovePosition)
        {
            xlimit = (int)((position * BufferWi) + (swaglen * position * 2));
            ylimit = (int)((position * BufferHt) + (swaglen * position * 2));
        }
        else if(direction < CurtainOpenClose)
        {
            if(direction == CurtainOpen)
            {
                xlimit = (int)((position * BufferWi) + (swaglen * position * 2));
                ylimit = (int)((position * BufferHt) + (swaglen * position * 2));
            }
            else
            {
                xlimit = (int)((position * BufferWi) - (swaglen * (1 - position) * 2));
                ylimit = (int)((position * BufferHt) - (swaglen * (1 - position) * 2));
            }
        }
        else if(direction == CurtainOpenClose)
        {
            xlimit = (int)(position <= .5
                ? (position * 2 * BufferWi) + (swaglen * position * 4)
                : ((position - .5) * 2 * BufferWi) - (swaglen * (1 - position) * 4));
            ylimit = (int)(position <= .5
                ? (position * 2 * BufferHt) + (swaglen * position * 4)
                : ((position - .5) * 2 * BufferHt) - (swaglen * (1 - position) * 4));
        }
        else
        {
            xlimit = (int)(position <= .5
                ? (position * 2 * BufferWi) - (swaglen * (0.5 - position) * 4)
                : ((position - .5) * 2 * BufferWi) + (swaglen * position * 2));
            ylimit = (int)(position <= .5
                ? (position * 2 * BufferHt) - (swaglen * (0.5 - position) * 4)
                : ((position - .5) * 2 * BufferHt) + (swaglen * position * 2));
        }

        if(direction < CurtainOpenClose || movementType == MovePosition)
        {
            curtainDir = direction % 2;
        }
        else if(xlimit < lastCurtainLimit - swaglen * 2)
        {
            curtainDir = 1 - lastCurtainDir;
        }
        else
        {
            curtainDir = lastCurtainDir;
        }
        lastCurtainDir   = curtainDir;
        lastCurtainLimit = xlimit;
        if(curtainDir == 0)
        {
            xlimit = BufferWi - xlimit - 1;
            ylimit = BufferHt - ylimit - 1;
        }

        switch(edge)
        {
            case EdgeLeft:
                DrawCurtain(true, xlimit, swagArray, frameBuffer, level, BufferWi - 1);
                break;
            case EdgeCenter:
                middle = (xlimit + 1) / 2;
                DrawCurtain(true, middle, swagArray, frameBuffer, level, BufferWi / 2 - 1);
                DrawCurtain(false, middle, swagArray, frameBuffer, level, BufferWi / 2 - 1);
                break;
            case EdgeRight:
                DrawCurtain(false, xlimit, swagArray, frameBuffer, level, BufferWi - 1);
                break;
            case EdgeBottom:
                DrawCurtainVertical(true, ylimit, swagArray, frameBuffer, level, BufferHt - 1);
                break;
            case EdgeMiddle:
                middle = (ylimit + 1) / 2;
                DrawCurtainVertical(true, middle, swagArray, frameBuffer, level, BufferHt / 2 - 1);
                DrawCurtainVertical(false, middle, swagArray, frameBuffer, level, BufferHt / 2 - 1);
                break;
            case EdgeTop:
                DrawCurtainVertical(false, ylimit, swagArray, frameBuffer, level, BufferHt - 1);
                break;
        }
    }

private:
    int     direction = 0;
    int     movementType = 1;
    int     speed = 1;
    int     edge = 1;
    int     swag = 1;
    bool    intensityPerIteration = false;
    const ColorGradient* gradient = nullptr;
    const Curve*         levelCurve = nullptr;
    const Curve*         positionCurve = nullptr;

    int     lastCurtainDir = 0;
    int     lastCurtainLimit = 0;
    double  position = 0;

    void DrawCurtain(bool leftEdge, int xlimit, const std::vector<int>& swagArray, PixelFrameBuffer& frameBuffer, double level, int width)
    {
        Color col;
        for(int i = 0; i < xlimit; i++)
        {
            col = ApplyLevel(SampleGradient(*gradient, (double)i / width), level);
            int x = leftEdge ? BufferWi - i - 1 : i;
            for(int y = BufferHt - 1; y >= 0; y--)
            {
                frameBuffer.SetPixel(x, y, col);
            }
        }

        /* swag */
        for(int i = 0; i < (int)swagArray.size(); i++)
        {
            int x = xlimit + i;
            col = ApplyLevel(SampleGradient(*gradient, (double)x / width), level);
            if(leftEdge) x = BufferWi - x - 1;
            for(int y = BufferHt - 1; y > swagArray[i]; y--)
            {
                frameBuffer.SetPixel(x, y, col);
            }
        }
    }

    void DrawCurtainVertical(bool topEdge, int ylimit, const std::vector<int>& swagArray, PixelFrameBuffer& frameBuffer, double level, int width)
    {
        Color col;
        for(int i = 0; i < ylimit; i++)
        {
            col = ApplyLevel(SampleGradient(*gradient, (double)i / width), level);
            int y = topEdge ? BufferHt - i - 1 : i;
            for(int x = BufferWi - 1; x >= 0; x--)
            {
                frameBuffer.SetPixel(x, y, col);
            }
        }

        /* swag */
        for(int i = 0; i < (int)swagArray.size(); i++)
        {
            int y = ylimit + i;
            col = ApplyLevel(SampleGradient(*gradient, (double)y / width), level);
            if(topEdge) y = BufferHt - y - 1;
            for(int x = BufferWi - 1; x > swagArray[i]; x--)
            {
                frameBuffer.SetPixel(x, y, col);
            }
        }
    }

    double CalculatePosition(double intervalPos) const
    {
        return ScaleCurveToValue(positionCurve->GetValue(intervalPos), 0, 100);
    }
};

SEQ_REGISTER_EFFECT(FxCurtain, "Curtain", "Curtain", "Pixel Lighting", 200, 60, 80,
                    "Applies a curtain-like effect to pixel elements: the colour opens or closes from an edge with an optional swag.")

}
