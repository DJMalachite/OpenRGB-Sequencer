/*---------------------------------------------------------*\
| FxPinWheel.cpp                                            |
|                                                           |
|   Port of the Vixen 3 PinWheel effect (Geoff Armstrong).  |
|   Copyright Vixen Team, BSD-style licence; see            |
|   THIRD_PARTY_NOTICES.md.                                 |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <cmath>

namespace Seq
{

namespace
{

enum PinWheelMovement   { PinIterations = 0, PinSpeed = 1 };
enum PinWheelBladeType  { BladeFlat = 0, BladeThreeD = 1, BladeInverted3D = 2, BladeFan = 3 };
enum PinWheelColorType  { ColorStandard = 0, ColorGradientArms = 1, ColorRandom = 2, ColorRainbow = 3 };
enum PinWheelSizeBasis  { BasisHeight = 0, BasisWidth = 1, BasisLargest = 2 };

/* GradientLevelPair item schema */
void GradientLevelPairSchema(PropertySchema& s)
{
    s.Gradient("ColorGradient", "Color Gradient", "Color", ColorGradient()).description = "Colour of this arm.";
    s.CurveP("Curve", "Brightness", "Brightness", Curve(Curve::Type::Flat100)).description = "Brightness of this arm.";
}

BagPtr MakePair(const Color& c)
{
    auto sub = std::make_shared<PropertySchema>();
    GradientLevelPairSchema(*sub);
    auto bag = std::make_shared<PropertyBag>(sub);
    bag->Set("ColorGradient", ColorGradient(c));
    bag->Set("Curve", Curve(Curve::Type::Flat100));
    return bag;
}

struct Arm
{
    int angle;
    HSV hsv;
};

}

class FxPinWheel : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        s.Enum("MovementType", "Motion", "Config", PinIterations, {"Iterations", "Speed"}).description =
            "Controls how the effect progresses across time between speed or iterations.";
        PropDesc& sc = s.CurveP("SpeedCurve", "Movement", "Config", Curve({{0.0, 5.0}, {100.0, 5.0}}));
        sc.description  = "Controls variance of the motion over time.";
        sc.curveIsSpeed = true;
        s.Int("Arms", "Arms", "Config", 8, 1, 20).description = "Arms";
        s.CurveP("ThicknessCurve", "Thickness", "Config", Curve({{0.0, 15.0}, {100.0, 15.0}})).description = "Thickness of each arm.";
        s.CurveP("SizeCurve", "Size", "Config", Curve({{0.0, 23.0}, {100.0, 23.0}})).description = "Size of the radial effect.";

        PropDesc& sb = s.Enum("SizeScaleBasis", "Size Basis", "Config", BasisLargest, {"Height", "Width", "Auto"});
        sb.description = "Chooses the dimension used to scale Size. Auto (Largest Dimension) is normally the best choice.";
        sb.visible = [](const PropertyBag& b) { return b.B("OffsetPercentage"); };

        s.CurveP("TwistCurve", "Twist", "Config", Curve({{0.0, 56.0}, {100.0, 56.0}})).description =
            "Configures the amount of rotation or twist the Pinwheel arm has.";

        PropDesc& op = s.Bool("OffsetPercentage", "Offset Percentage", "Config", true);
        op.description = "When enabled will convert the Offsets to percentage of Buffer size. Once enabled the option will be hidden as this is the updated method.";
        op.visible = [](const PropertyBag& b) { return !b.B("OffsetPercentage"); };

        s.CurveP("XOffsetCurve", "X Offset", "Config", Curve({{0.0, 50.0}, {100.0, 50.0}})).description =
            "Can help to adjust the position of the effect. May not work in all cases.";
        s.CurveP("YOffsetCurve", "Y Offset", "Config", Curve({{0.0, 50.0}, {100.0, 50.0}})).description =
            "Can help to adjust the position of the effect. May not work in all cases.";
        s.CurveP("CenterHubCurve", "Center Hub", "Config", Curve({{0.0, 0.0}, {100.0, 0.0}})).description =
            "Configures the size of the hub or hole in the center of the Pinwheel.";
        s.CurveP("RotationCurve", "Rotation", "Config", Curve(Curve::Type::Flat100)).description =
            "Rotation speed and direction over the duration of the effect. 50 means no rotation, values above 50 rotate forward faster as they approach 100, and values below 50 rotate backward faster as they approach 0.";
        s.Enum("PinWheelBladeType", "Blade Type", "Config", BladeFlat, {"Flat", "3D", "Inverted 3D", "Fan"}).description =
            "Determines the look of the blade.";

        s.Enum("ColorType", "Color Type", "Color", ColorStandard,
               {"Gradient over time", "Gradient Across Arms", "Random", "Rainbow"}).description = "Color Type";

        PropDesc& cl = s.ObjectList("Colors", "Gradients", "Color", "Color & Brightness", GradientLevelPairSchema);
        BagList def;
        def.items = {MakePair(Colors::Red), MakePair(Colors::Lime), MakePair(Colors::Blue)};
        cl.def = def;
        cl.description = "Controls the color gradient and brightness curve that are associated together to provide the color(s) for the effect.";
        cl.visible = [](const PropertyBag& b)
        {
            int t = b.I("ColorType");
            return t != ColorRainbow && t != ColorRandom;
        };

        s.CurveP("LevelCurve", "Brightness", "Brightness", Curve(Curve::Type::Flat100)).description =
            "Controls the brightness of the effect.";
    }

protected:
    void SetupRender() override
    {
        movementType     = P->I("MovementType");
        arms             = P->I("Arms");
        offsetPercentage = P->B("OffsetPercentage");
        sizeScaleBasis   = P->I("SizeScaleBasis");
        bladeType        = P->I("PinWheelBladeType");
        colorType        = P->I("ColorType");
        speedCurve       = &P->Cv("SpeedCurve");
        thicknessCurve   = &P->Cv("ThicknessCurve");
        sizeCurve        = &P->Cv("SizeCurve");
        twistCurve       = &P->Cv("TwistCurve");
        xOffsetCurve     = &P->Cv("XOffsetCurve");
        yOffsetCurve     = &P->Cv("YOffsetCurve");
        centerHubCurve   = &P->Cv("CenterHubCurve");
        rotationCurve    = &P->Cv("RotationCurve");
        levelCurve       = &P->Cv("LevelCurve");

        pairGradients.clear();
        pairCurves.clear();
        for(const BagPtr& item : P->L("Colors").items)
        {
            if(!item) continue;
            pairGradients.push_back(&item->G("ColorGradient"));
            pairCurves.push_back(&item->Cv("Curve"));
        }

        newColors.clear();
        if(colorType == ColorRandom)
        {
            HSV temphsv;
            for(int newColr = 0; newColr < arms; newColr++)
            {
                temphsv.H = Rand.NextDouble();
                temphsv.S = 1.0f;
                temphsv.V = 1.0f;
                newColors.push_back(ColorGradient(temphsv.ToRGB()));
            }
        }
    }

    void CleanUpRender() override
    {
        newColors.clear();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        int degreesPerArm = 1;
        if(arms > 0) degreesPerArm = 360 / arms;
        double intervalPos = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100;
        double pos = movementType == PinIterations
            ? intervalPos * CalculateSpeed(intervalPosFactor) * 360
            : intervalPos * CalculateSpeed(intervalPosFactor) * GetNumberFrames();
        double overallLevel = levelCurve->GetValue(intervalPosFactor) / 100;
        double currentTwist = CalculateTwist(intervalPosFactor);
        double rotation = CalculateRotation(intervalPosFactor);
        std::vector<Arm> armList = CreateArms(degreesPerArm, pos, rotation, frame, overallLevel);
        float armsize = (float)(CalculateSize(intervalPosFactor) / 100.0);
        Point origin;
        origin.X = BufferWi / 2 + CalculateXOffset(intervalPosFactor);
        origin.Y = BufferHt / 2 + CalculateYOffset(intervalPosFactor);
        double maxRadius = CalculateRadiusBasis(origin) * armsize;
        double angleRange = CalculateThickness(intervalPosFactor) / 100.0f * degreesPerArm / 2.0f;
        double centerStartPct = CalculateCenterStartPct(intervalPosFactor);
        for(int x = 0; x < BufferWi; x++)
        {
            for(int y = 0; y < BufferHt; y++)
            {
                RenderPoint(frameBuffer, currentTwist, rotation, x, y, origin, maxRadius, armList, angleRange, overallLevel, centerStartPct);
            }
        }
    }

private:
    int     movementType = 0;
    int     arms = 8;
    bool    offsetPercentage = true;
    int     sizeScaleBasis = BasisLargest;
    int     bladeType = 0;
    int     colorType = 0;
    const Curve* speedCurve = nullptr;
    const Curve* thicknessCurve = nullptr;
    const Curve* sizeCurve = nullptr;
    const Curve* twistCurve = nullptr;
    const Curve* xOffsetCurve = nullptr;
    const Curve* yOffsetCurve = nullptr;
    const Curve* centerHubCurve = nullptr;
    const Curve* rotationCurve = nullptr;
    const Curve* levelCurve = nullptr;
    std::vector<const ColorGradient*> pairGradients;
    std::vector<const Curve*>         pairCurves;
    std::vector<ColorGradient>        newColors;

    int CalculateXOffset(double intervalPos) const
    {
        return offsetPercentage
            ? (int)BankersRound(ScaleCurveToValue(xOffsetCurve->GetValue(intervalPos), BufferWi, -BufferWi))
            : (int)BankersRound(ScaleCurveToValue(xOffsetCurve->GetValue(intervalPos), 100, -100));
    }

    int CalculateYOffset(double intervalPos) const
    {
        return offsetPercentage
            ? (int)BankersRound(ScaleCurveToValue(yOffsetCurve->GetValue(intervalPos), -BufferHt, BufferHt))
            : (int)BankersRound(ScaleCurveToValue(yOffsetCurve->GetValue(intervalPos), 100, -100));
    }

    double CalculateRadiusBasis(const Point& origin) const
    {
        if(!offsetPercentage)
        {
            Point corner;
            corner.X = BufferWi;
            corner.Y = BufferHt;
            return DistanceFromPoint(origin, corner);
        }
        switch(sizeScaleBasis)
        {
            case BasisHeight:   return BufferHt;
            case BasisWidth:    return BufferWi;
            case BasisLargest:  return std::max(BufferWi, BufferHt);
            default:            return BufferHt;
        }
    }

    double CalculateSpeed(double intervalPos) const
    {
        double value = ScaleCurveToValue(speedCurve->GetValue(intervalPos), 50, 1) * FrameTime / 50.0;
        if(value < 1) value = 1;
        return value;
    }

    double CalculateSize(double intervalPos) const
    {
        double value = ScaleCurveToValue(sizeCurve->GetValue(intervalPos), 400, 1);
        if(value < 1) value = 1;
        return value;
    }

    double CalculateTwist(double intervalPos) const
    {
        return ScaleCurveToValue(twistCurve->GetValue(intervalPos), 500, -500);
    }

    double CalculateRotation(double intervalPos) const
    {
        return ScaleCurveToValue(rotationCurve->GetValue(intervalPos), 1, -1);
    }

    double CalculateThickness(double intervalPos) const
    {
        /* Vixen Curve.GetIntValue is Math.Round (banker's rounding) */
        int value = (int)BankersRound(thicknessCurve->GetValue(intervalPos));
        if(value < 1) value = 1;
        return value;
    }

    double CalculateCenterStartPct(double intervalPos) const
    {
        double value = centerHubCurve->GetValue(intervalPos);
        if(value < 0) value = 0;
        return value / 100.0;
    }

    std::vector<Arm> CreateArms(int degreesPerArm, double pos, double rotation, int frame, double overallLevel)
    {
        std::vector<Arm> out;
        int colorcnt = (int)pairGradients.size();
        double framePos = GetEffectTimeIntervalPosition(frame);
        for(int a = 1; a <= arms; a++)
        {
            Arm arm;
            arm.angle = (int)AddDegrees((a + 1) * degreesPerArm, -pos * rotation);
            int colorIdx = colorcnt > 0 ? (a - 1) % colorcnt : a - 1;
            arm.hsv = GetColor(colorIdx, frame);
            if(colorcnt > 0)
            {
                arm.hsv.V = arm.hsv.V * pairCurves[colorIdx]->GetValue(framePos * 100) / 100;
            }
            arm.hsv.V = arm.hsv.V * overallLevel;
            out.push_back(arm);
        }
        return out;
    }

    void RenderPoint(PixelFrameBuffer& frameBuffer, double twist, double rotation, int x, int y, const Point& origin,
                     double maxRadius, const std::vector<Arm>& armList, double angleRange, double overallLevel,
                     double centerStartPct)
    {
        double radius = DistanceFromPoint(origin, x, y);
        if(radius > maxRadius || radius <= (centerStartPct * maxRadius))
        {
            return;
        }
        double angle = GetAngleDegree(origin, x, y);
        double degreesTwist = radius / maxRadius * twist;
        for(int i = 0; i < (int)armList.size(); i++)
        {
            double degrees = AddDegrees(armList[i].angle, degreesTwist);
            if(IsAngleBetween(AddDegrees(degrees, -angleRange), AddDegrees(degrees, angleRange), angle))
            {
                HSV hsv;
                if(colorType == ColorGradientArms)
                {
                    if(pairGradients.empty()) continue;
                    int colorIdx = i % (int)pairGradients.size();
                    hsv = HSV::FromRGB(pairGradients[colorIdx]->GetColorAt(radius / maxRadius));
                    hsv.V = hsv.V * pairCurves[colorIdx]->GetValue(radius / maxRadius * 100) / 100;
                    hsv.V = hsv.V * overallLevel;
                }
                else
                {
                    hsv = armList[i].hsv;
                }

                switch(bladeType)
                {
                    case BladeThreeD:
                        hsv.V = hsv.V * (1 - (DegreesDiffernce(degrees, angle) / angleRange));
                        break;
                    case BladeInverted3D:
                        hsv.V = hsv.V * (DegreesDiffernce(degrees, angle) / angleRange);
                        break;
                    case BladeFan:
                    {
                        double frontAngle = rotation >= 0 ? angleRange : -angleRange;
                        hsv.V = hsv.V * (DegreesDiffernce(AddDegrees(degrees, frontAngle), angle) / (2 * angleRange));
                        break;
                    }
                }

                frameBuffer.SetPixel(x, BufferHt - 1 - y, hsv);
            }
        }
    }

    HSV GetColor(int colorIdx, int frame)
    {
        HSV hsv(0, 0, 0);
        double framePos = (GetEffectTimeIntervalPosition(frame) * 100) / 100;
        switch(colorType)
        {
            case ColorRainbow:
                hsv.H = Rand.NextDouble();
                hsv.S = 1.0f;
                hsv.V = 1.0f;
                break;
            case ColorRandom:
                if(!newColors.empty())
                {
                    hsv = HSV::FromRGB(newColors[colorIdx % newColors.size()].GetColorAt(framePos));
                }
                break;
            case ColorStandard:
                if(colorIdx >= 0 && colorIdx < (int)pairGradients.size())
                {
                    hsv = HSV::FromRGB(pairGradients[colorIdx]->GetColorAt(framePos));
                }
                break;
        }
        return hsv;
    }
};

SEQ_REGISTER_EFFECT(FxPinWheel, "PinWheel", "Pinwheel", "Pixel Lighting", 230, 150, 40,
                    "Applies a pinwheel-like effect to pixel elements: twisted arms spin around a centre point.")

}
