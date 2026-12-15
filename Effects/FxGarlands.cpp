/*---------------------------------------------------------*\
| FxGarlands.cpp                                            |
|                                                           |
|   Port of the Vixen 3 Garlands effect (Geoff Armstrong).  |
|   Copyright Vixen Team, BSD-style licence; see            |
|   THIRD_PARTY_NOTICES.md.                                 |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <cmath>

namespace Seq
{

namespace
{

enum GarlandsDirection { GarlandsUp = 0, GarlandsDown = 1, GarlandsLeft = 2, GarlandsRight = 3 };
enum GarlandsMovement  { GarlandsIterations = 0, GarlandsSpeed = 1 };

/* Return a value between c1 and c2 */
int ChannelBlend(int c1, int c2, double ratio)
{
    return c1 + (int)std::floor(ratio * (c2 - c1) + 0.5);
}

}

class FxGarlands : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        s.Enum("MovementType", "Motion", "Config", GarlandsIterations, {"Iterations", "Speed"}).description =
            "Controls how the effect progresses across time between speed or iterations.";
        s.Enum("Direction", "Direction", "Config", GarlandsUp, {"Up", "Down", "Left", "Right"}).description =
            "Controls the direction of the effect.";

        PropDesc& sc = s.CurveP("SpeedCurve", "Speed", "Config", Curve({{0.0, 30.0}, {100.0, 30.0}}));
        sc.description  = "Speed";
        sc.curveIsSpeed = true;
        sc.visible = [](const PropertyBag& b) { return b.I("MovementType") == GarlandsSpeed; };

        PropDesc& it = s.Int("Iterations", "Iterations", "Config", 1, 1, 20);
        it.description = "Controls the number of times the pattern repeats over the timespan.";
        it.visible = [](const PropertyBag& b) { return b.I("MovementType") != GarlandsSpeed; };

        s.Int("Type", "Garland Type", "Config", 0, 0, 4).description = "Changes the garland type.";
        s.CurveP("SpacingCurve", "Spacing", "Config", Curve({{0.0, 10.0}, {100.0, 10.0}})).description =
            "Adjusts the space between garlands.";

        s.GradientList("Colors", "Gradients", "Color",
                       {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)}).description =
            "Controls the color of the effect.";

        s.CurveP("LevelCurve", "Brightness", "Brightness", Curve({{0.0, 100.0}, {100.0, 100.0}})).description =
            "Controls the brightness of the effect.";
    }

protected:
    void SetupRender() override
    {
        colors        = &P->GL("Colors");
        direction     = P->I("Direction");
        movementType  = P->I("MovementType");
        iterations    = P->I("Iterations");
        type          = P->I("Type");
        speedCurve    = &P->Cv("SpeedCurve");
        spacingCurve  = &P->Cv("SpacingCurve");
        levelCurve    = &P->Cv("LevelCurve");
        frames = 0;
        speed  = 0;
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        if(colors->empty()) return;

        double intervalPos = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100;
        double level = levelCurve->GetValue(intervalPosFactor) / 100;
        int width, height;
        int pixelSpacing = CalculateSpacing(intervalPosFactor) * BufferHt / 100 + 3;
        if(direction == GarlandsUp || direction == GarlandsDown)
        {
            width  = BufferWi;
            height = BufferHt;
        }
        else
        {
            width  = BufferHt;
            height = BufferWi;
        }

        int limit = height * pixelSpacing * 4;
        int garlandsState;
        if(movementType == GarlandsIterations)
        {
            garlandsState = (limit - frames * (limit / GetNumberFrames() * iterations)) / 4;
            if(garlandsState <= 0) frames = 0;
        }
        else
        {
            speed += CalculateSpeed(intervalPosFactor);
            garlandsState = (limit - speed % limit) / 4;
        }
        frames++;

        for(int ring = 0; ring < height; ring++)
        {
            double ratio = ring / (double)height;
            Color col = GetMultiColorBlend(ratio, false, frame);
            if(level < 1)
            {
                HSV hsv = HSV::FromRGB(col);
                hsv.V = hsv.V * level;
                col = hsv.ToRGB();
            }
            int y = garlandsState - ring * pixelSpacing;
            int ylimit = height - ring - 1;
            for(int x = 0; x < width; x++)
            {
                int yadj = y;
                switch(type)
                {
                    case 1:
                        switch(x % 5)
                        {
                            case 2: yadj -= 2; break;
                            case 1:
                            case 3: yadj -= 1; break;
                        }
                        break;
                    case 2:
                        switch(x % 5)
                        {
                            case 2: yadj -= 4; break;
                            case 1:
                            case 3: yadj -= 2; break;
                        }
                        break;
                    case 3:
                        switch(x % 6)
                        {
                            case 3: yadj -= 6; break;
                            case 2:
                            case 4: yadj -= 4; break;
                            case 1:
                            case 5: yadj -= 2; break;
                        }
                        break;
                    case 4:
                        switch(x % 5)
                        {
                            case 1:
                            case 3: yadj -= 2; break;
                        }
                        break;
                }

                switch(direction)
                {
                    case GarlandsDown:
                        if(yadj < ylimit) yadj = ylimit;
                        if(yadj < BufferHt) frameBuffer.SetPixel(x, BufferHt - 1 - yadj, col);
                        break;
                    case GarlandsUp:
                        if(yadj < ylimit) yadj = ylimit;
                        if(yadj < BufferHt) frameBuffer.SetPixel(x, yadj, col);
                        break;
                    case GarlandsLeft:
                        if(yadj < ylimit) yadj = ylimit;
                        if(yadj < BufferWi) frameBuffer.SetPixel(BufferWi - 1 - yadj, x, col);
                        break;
                    case GarlandsRight:
                        if(yadj < ylimit) yadj = ylimit;
                        if(yadj < BufferWi) frameBuffer.SetPixel(yadj, x, col);
                        break;
                }
            }
        }
    }

private:
    const std::vector<ColorGradient>* colors = nullptr;
    const Curve*    speedCurve = nullptr;
    const Curve*    spacingCurve = nullptr;
    const Curve*    levelCurve = nullptr;
    int     direction = 0;
    int     movementType = 0;
    int     iterations = 1;
    int     type = 0;
    int     speed = 0;
    int     frames = 0;

    int CalculateSpeed(double intervalPos) const
    {
        int value = (int)BankersRound(ScaleCurveToValue(speedCurve->GetValue(intervalPos), 100, 1) * FrameTime / 50.0);
        if(value < 1) value = 1;
        return value;
    }

    int CalculateSpacing(double intervalPos) const
    {
        int value = (int)BankersRound(ScaleCurveToValue(spacingCurve->GetValue(intervalPos), 20, 1));
        if(value < 1) value = 1;
        return value;
    }

    Color Get2ColorBlend(int coloridx1, int coloridx2, double ratio, int frame) const
    {
        double pos = GetEffectTimeIntervalPosition(frame);
        Color c1 = (*colors)[coloridx1].GetColorAt(pos);
        Color c2 = (*colors)[coloridx2].GetColorAt(pos);
        return Color::FromArgb(255, ChannelBlend(c1.r, c2.r, ratio), ChannelBlend(c1.g, c2.g, ratio), ChannelBlend(c1.b, c2.b, ratio));
    }

    Color GetMultiColorBlend(double n, bool circular, int frame) const
    {
        int colorcnt = (int)colors->size();
        if(colorcnt <= 1) return (*colors)[0].GetColorAt(GetEffectTimeIntervalPosition(frame));
        if(n >= 1.0) n = 0.99999;
        else if(n < 0.0) n = 0.0;
        double realidx = circular ? n * colorcnt : n * (colorcnt - 1);
        int coloridx1 = (int)std::floor(realidx);
        int coloridx2 = (coloridx1 + 1) % colorcnt;
        double ratio = realidx - coloridx1;
        return Get2ColorBlend(coloridx1, coloridx2, ratio, frame);
    }
};

SEQ_REGISTER_EFFECT(FxGarlands, "Garlands", "Garlands", "Pixel Lighting", 60, 180, 90,
                    "Applies a garland-like effect to pixel elements: rows of colour drape and stack across the display.")

}
