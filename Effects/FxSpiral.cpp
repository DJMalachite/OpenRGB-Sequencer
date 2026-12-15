/*---------------------------------------------------------*\
| FxSpiral.cpp                                              |
|                                                           |
|   Port of the Vixen 3 Spiral effect (Jeff Uchitjil).      |
|   Copyright Vixen Team, BSD-style licence; see            |
|   THIRD_PARTY_NOTICES.md.                                 |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <cmath>

namespace Seq
{

namespace
{

enum SpiralDirection { SpiralForward = 0, SpiralNone = 1, SpiralBackwards = 2 };
enum SpiralMovement  { SpiralIterations = 0, SpiralSpeed = 1 };

}

class FxSpiral : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        PropDesc& dir = s.Enum("Direction", "Direction", "Config", SpiralForward, {"Forward", "None", "Backward"});
        dir.description = "Controls the direction of the effect.";
        dir.visible = [](const PropertyBag& b) { return b.I("MovementType") != SpiralSpeed; };

        s.Enum("MovementType", "Motion", "Config", SpiralIterations, {"Iterations", "Speed"}).description =
            "Controls how the effect progresses across time between speed or iterations.";

        PropDesc& sc = s.CurveP("SpeedCurve", "Speed", "Config", Curve({{0.0, 70.0}, {100.0, 70.0}}));
        sc.description  = "Speed";
        sc.curveIsSpeed = true;
        sc.visible = [](const PropertyBag& b) { return b.I("MovementType") == SpiralSpeed; };

        PropDesc& sp = s.Int("Speed", "Iterations", "Config", 1, 1, 20);
        sp.description = "Controls the number of times the pattern repeats over the timespan.";
        sp.visible = [](const PropertyBag& b) { return b.I("MovementType") != SpiralSpeed && b.I("Direction") != SpiralNone; };

        s.Int("Repeat", "Repeat", "Config", 1, 1, 5).description =
            "Controls the number of times the color pattern repeats within the pattern.";
        s.CurveP("ThicknessCurve", "Thickness", "Config", Curve({{0.0, 60.0}, {100.0, 60.0}})).description =
            "Controls how thick the spiral leg is.";
        s.CurveP("RotationCurve", "Rotation", "Config", Curve({{0.0, 57.0}, {100.0, 57.0}})).description =
            "Rotation speed and direction over the duration of the effect. 50 means no rotation, values above 50 rotate forward faster as they approach 100, and values below 50 rotate backward faster as they approach 0.";
        s.Bool("Show3D", "3D", "Config", false).description = "Adds a 3D effect.";
        s.Bool("Grow", "Grow", "Config", false).description = "Grow the legs of the spiral.";
        s.Bool("Shrink", "Shrink", "Config", false).description = "Shrink the legs of the spiral.";

        s.GradientList("Colors", "Gradients", "Color",
                       {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)}).description =
            "Controls the color of the effect.";
        s.Bool("Blend", "Vertical Blend", "Color", false).description = "Changes the orientation of the gradient.";

        s.CurveP("LevelCurve", "Brightness", "Brightness", Curve({{0.0, 100.0}, {100.0, 100.0}})).description =
            "Controls the brightness of the effect.";
    }

protected:
    void SetupRender() override
    {
        colors         = &P->GL("Colors");
        direction      = P->I("Direction");
        movementType   = P->I("MovementType");
        speed          = P->I("Speed");
        repeat         = P->I("Repeat");
        show3D         = P->B("Show3D");
        grow           = P->B("Grow");
        shrink         = P->B("Shrink");
        blend          = P->B("Blend");
        speedCurve     = &P->Cv("SpeedCurve");
        thicknessCurve = &P->Cv("ThicknessCurve");
        rotationCurve  = &P->Cv("RotationCurve");
        levelCurve     = &P->Cv("LevelCurve");

        position    = 0;
        negPosition = false;
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        int colorcnt = (int)colors->size();
        if(colorcnt == 0 || BufferWi == 0 || BufferHt == 0) return;

        double intervalPos = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100;
        int spiralCount = colorcnt * repeat;
        if(spiralCount <= 0) return;
        int deltaStrands = BufferWi / spiralCount;
        int spiralThickness = (deltaStrands * CalculateThickness(intervalPosFactor) / 100) + 1;
        double adjustRotation = CalculateRotation(intervalPosFactor);
        int spiralGap = deltaStrands - spiralThickness;
        int thicknessState = 0;
        double pos;

        if(movementType == SpiralIterations)
        {
            pos = std::fmod(intervalPos * speed, 1.0);
        }
        else
        {
            position += CalculateSpeed(intervalPosFactor) / 1000;
            if(position < 0)
            {
                negPosition = true;
                pos = -position;
            }
            else
            {
                negPosition = false;
                pos = position;
            }
        }

        int spiralState = (int)(pos * BufferWi * 10);
        if(movementType == SpiralSpeed)
        {
            if(negPosition) spiralState = -spiralState;
        }
        else
        {
            if(direction == SpiralBackwards)  spiralState = -spiralState;
            else if(direction == SpiralNone)  spiralState = 0;
        }

        if(grow && shrink)
        {
            thicknessState = (int)(pos <= 0.5 ? spiralGap * (pos * 2) : spiralGap * ((1 - pos) * 2));
        }
        else if(grow)
        {
            thicknessState = (int)(spiralGap * pos);
        }
        else if(shrink)
        {
            thicknessState = (int)(spiralGap * (1.0 - pos));
        }
        spiralThickness += thicknessState;

        double level = levelCurve->GetValue(intervalPos * 100) / 100;

        for(int ns = 0; ns < spiralCount; ns++)
        {
            int strandBase = ns * deltaStrands;
            int colorIdx = ns % colorcnt;
            const ColorGradient& grad = (*colors)[colorIdx];
            for(int thick = 0; thick < spiralThickness; thick++)
            {
                int strand = (strandBase + thick) % BufferWi;
                for(int y = 0; y < BufferHt; y++)
                {
                    int x = (strand + (spiralState / 10) + (y * (int)adjustRotation / BufferHt)) % BufferWi;
                    if(x < 0) x += BufferWi;

                    Color color = blend
                        ? grad.GetColorAt((double)(BufferHt - y - 1) / BufferHt)
                        : grad.GetColorAt((double)thick / spiralThickness);

                    HSV hsv = HSV::FromRGB(color);
                    if(show3D)
                    {
                        if(direction != SpiralBackwards)
                        {
                            hsv.V = (float)((double)(thick + 1) / spiralThickness);
                        }
                        else
                        {
                            hsv.V = (float)((double)(spiralThickness - thick) / spiralThickness);
                        }
                    }
                    hsv.V = hsv.V * level;
                    frameBuffer.SetPixel(x, y, hsv);
                }
            }
        }
    }

private:
    const std::vector<ColorGradient>* colors = nullptr;
    const Curve*    speedCurve = nullptr;
    const Curve*    thicknessCurve = nullptr;
    const Curve*    rotationCurve = nullptr;
    const Curve*    levelCurve = nullptr;
    int     direction = 0;
    int     movementType = 0;
    int     speed = 1;
    int     repeat = 1;
    bool    show3D = false;
    bool    grow = false;
    bool    shrink = false;
    bool    blend = false;

    double  position = 0;
    bool    negPosition = false;

    int CalculateThickness(double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(thicknessCurve->GetValue(intervalPos), 100, 1));
    }

    double CalculateRotation(double intervalPos) const
    {
        return ScaleCurveToValue(rotationCurve->GetValue(intervalPos), 150, -150);
    }

    double CalculateSpeed(double intervalPos) const
    {
        return ScaleCurveToValue(speedCurve->GetValue(intervalPos), 80, -80) * FrameTime / 50.0;
    }
};

SEQ_REGISTER_EFFECT(FxSpiral, "Spiral", "Spiral", "Pixel Lighting", 90, 120, 230,
                    "Applies a spiral-like effect to pixel elements: coloured legs wrap around the display and rotate.")

}
