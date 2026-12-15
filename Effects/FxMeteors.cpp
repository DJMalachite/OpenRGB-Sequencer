/*---------------------------------------------------------*\
| FxMeteors.cpp                                             |
|                                                           |
|   Port of the Vixen 3 Meteors pixel effect (falling,      |
|   random-direction and exploding meteors with optional    |
|   bounce, wrap, speed and wobble movement and a ground    |
|   level that meteors burrow into).                        |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <cmath>
#include <memory>
#include <vector>

namespace Seq
{

namespace
{

enum class MeteorsEffectType { None = 0, RandomDirection = 1, Explode = 2 };
enum class MeteorStartPos { Random = 0, InitiallyRandom = 1, ZeroPosition = 2 };
enum class MeteorMove { None = 0, Bounce = 1, Wrap = 2, Speed = 3, Wobble = 4, Wobble2 = 5 };
enum class MeteorsColour { RainBow = 0, Range = 1, Palette = 2, Gradient = 3 };

/*---------------------------------------------------------*\
| Vixen's HSV struct clips each component to 0..1 when it   |
| is assigned. Mirror that for V so the "*=" chains behave. |
\*---------------------------------------------------------*/
inline double Clip01(double v)
{
    return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
}

struct MeteorClass
{
    int     X           = 0;
    int     Y           = 0;
    double  DeltaX      = 0;
    double  DeltaY      = 0;
    double  DeltaXOrig  = 0;
    double  DeltaYOrig  = 0;
    double  TailX       = 0;
    double  TailY       = 0;
    HSV     Hsv;
    bool    Expired     = false;
    int     Color       = 0;
    double  HsvBrightness = 0;
    double  XSpeed      = 0;
    double  YSpeed      = 0;
    double  WobbleX     = 0;
    double  WobbleY     = 0;
    double  Wobble      = 0;
};

}

class FxMeteors : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, false);

        auto effectType = [](const PropertyBag& b) { return (MeteorsEffectType)b.I("MeteorEffect"); };
        auto movement   = [](const PropertyBag& b) { return (MeteorMove)b.I("MeteorMovement"); };

        /*-------------------------------------------------*\
        | Config                                            |
        \*-------------------------------------------------*/
        s.Enum("MeteorEffect", "Motion", "Config", 0, {"Falling", "Random", "Explode"}).description =
            "Falling meteors travel in one direction, Random picks a direction per meteor, Explode bursts from the centre.";

        PropDesc& dir = s.Int("Direction", "Direction", "Config", 180, 1, 360);
        dir.description = "Direction of travel in degrees.";
        dir.visible = [effectType](const PropertyBag& b)
        {
            return effectType(b) == MeteorsEffectType::None && !b.B("MeteorPerString");
        };

        PropDesc& minDir = s.Int("MinDirection", "Min Angle", "Config", 0, 0, 360);
        minDir.description = "Minimum meteor angle. If Max is lower than Min the range wraps through 360.";
        minDir.visible = [effectType](const PropertyBag& b)
        {
            return effectType(b) == MeteorsEffectType::RandomDirection && !b.B("MeteorPerString");
        };

        PropDesc& maxDir = s.Int("MaxDirection", "Max Angle", "Config", 360, 1, 360);
        maxDir.description = "Maximum meteor angle.";
        maxDir.visible = minDir.visible;

        s.CurveP("CenterSpeedCurve", "Speed", "Config", Curve({{0, 14}, {100, 14}})).description =
            "Centre speed of the meteors.";
        s.CurveP("SpeedVariationCurve", "Speed Variation", "Config", Curve({{0, 12}, {100, 12}})).description =
            "Spread of speeds around the centre speed.";
        s.CurveP("PixelCountCurve", "Count", "Config", Curve({{0, 10}, {100, 10}})).description =
            "Number of meteors.";
        s.CurveP("LengthCurve", "Tail Length", "Config", Curve({{0, 5}, {100, 5}})).description =
            "Length of each meteor's tail.";
        s.CurveP("TailTaperCurve", "Tail Taper", "Config", Curve({{0, 100}, {100, 0}})).description =
            "Brightness along the tail, from head (left) to tip (right).";
        s.Enum("MeteorStartPosition", "Start Position", "Config", 1,
               {"Random", "Random then Zero Position", "Zero Position"}).description = "Where new meteors start.";
        s.Enum("MeteorMovement", "Movement", "Config", 0,
               {"None", "Bounce", "Wrap", "Speed", "Wobble", "Wobble Both Directions"}).description =
            "What meteors do when they reach the edge, or how they move.";

        PropDesc& ground = s.Bool("EnableGroundLevel", "Ground Level", "Config", false);
        ground.description = "Adds a ground that meteors burrow into.";
        ground.visible = [movement](const PropertyBag& b) { return movement(b) == MeteorMove::None; };

        PropDesc& groundCurve = s.CurveP("GroundLevelCurve", "Ground Level", "Config", Curve({{0, 0}, {100, 0}}));
        groundCurve.description = "Height of the ground across the width of the display.";
        groundCurve.visible = [movement](const PropertyBag& b)
        {
            return b.B("EnableGroundLevel") && movement(b) == MeteorMove::None;
        };

        s.Bool("MeteorPerString", "Meteor Per String", "Config", false).description =
            "Meteors travel along each string rather than across the grid.";
        PropDesc& flip = s.Bool("FlipDirection", "Flip Direction", "Config", false);
        flip.description = "Reverse the direction of travel along the strings.";
        flip.visible = [](const PropertyBag& b) { return b.B("MeteorPerString"); };
        PropDesc& cps = s.Bool("CountPerString", "Count Per String", "Config", false);
        cps.description = "Applies the count to every string.";
        cps.visible = flip.visible;

        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        auto wobbleVis = [movement](const PropertyBag& b) { return movement(b) >= MeteorMove::Wobble; };
        auto speedVis  = [movement](const PropertyBag& b) { return movement(b) == MeteorMove::Speed; };

        s.CurveP("WobbleCurve", "Wobble", "Movement",
                 Curve({{0, 30}, {33, 70}, {66, 30}, {100, 70}})).visible = wobbleVis;
        s.CurveP("WobbleVariationCurve", "Wobble Variation", "Movement", Curve({{0, 10}, {100, 10}})).visible = wobbleVis;
        s.CurveP("XCenterSpeedCurve", "Horizontal Center Speed", "Movement", Curve({{0, 50}, {100, 50}})).visible = speedVis;
        s.CurveP("XSpeedVariationCurve", "Horizontal Speed Variation", "Movement", Curve({{0, 0}, {100, 0}})).visible = speedVis;
        s.CurveP("YCenterSpeedCurve", "Vertical Center Speed", "Movement", Curve({{0, 50}, {100, 50}})).visible = speedVis;
        s.CurveP("YSpeedVariationCurve", "Vertical Speed Variation", "Movement", Curve({{0, 0}, {100, 0}})).visible = speedVis;

        /*-------------------------------------------------*\
        | Color                                             |
        \*-------------------------------------------------*/
        s.Enum("ColorType", "Color Type", "Color", (int)MeteorsColour::Palette,
               {"Rainbow", "Range", "Palette", "Gradient"}).description = "How each meteor's colour is chosen.";
        PropDesc& cols = s.GradientList("Colors", "Gradients", "Color",
                                        {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)});
        cols.description = "Colours used for the meteors.";
        cols.visible = [](const PropertyBag& b) { return b.I("ColorType") != (int)MeteorsColour::RainBow; };
        PropDesc& gc = s.Gradient("GroundColor", "Ground Color", "Color", ColorGradient(Color(255, 34, 139, 34)));
        gc.description = "Colour of the ground.";
        gc.visible = groundCurve.visible;

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.Bool("RandomBrightness", "Random Intensity", "Brightness", false).description =
            "Gives each meteor a random brightness.";
        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve(Curve::Type::Flat100)).description = "Brightness";
    }

protected:
    /*-----------------------------------------------------*\
    | Cached properties                                     |
    \*-----------------------------------------------------*/
    MeteorsEffectType   MeteorEffect = MeteorsEffectType::None;
    MeteorStartPos      StartPosition = MeteorStartPos::InitiallyRandom;
    MeteorMove          Movement = MeteorMove::None;
    MeteorsColour       ColorType = MeteorsColour::Palette;
    int                 Direction = 180;
    int                 MinDirection = 0;
    int                 MaxDirection = 360;
    bool                EnableGroundLevel = false;
    bool                MeteorPerString = false;
    bool                FlipDirection = false;
    bool                CountPerString = false;
    bool                RandomBrightness = false;
    std::vector<ColorGradient> ColorsList;

    /*-----------------------------------------------------*\
    | Render state                                          |
    \*-----------------------------------------------------*/
    std::vector<MeteorClass>            meteors;
    double                              gradientPosition = 0;
    std::unique_ptr<PixelFrameBuffer>   tempBuffer;
    int                                 maxGroundHeight = 0;
    double                              xSpeedAdjustment = 1;
    double                              ySpeedAdjustment = 1;
    int                                 wobbleAdjustment = 1;
    int                                 maxBufferSize = 0;

    int     RandI()                     { return Rand.Next(); }
    int     RandI(int mn, int mx)       { return Rand.Next(mn, mx); }
    double  RandDouble()                { return Rand.NextDouble(); }

    void SetupRender() override
    {
        MeteorEffect      = (MeteorsEffectType)P->I("MeteorEffect");
        StartPosition     = (MeteorStartPos)P->I("MeteorStartPosition");
        Movement          = (MeteorMove)P->I("MeteorMovement");
        ColorType         = (MeteorsColour)P->I("ColorType");
        Direction         = P->I("Direction");
        MinDirection      = P->I("MinDirection");
        MaxDirection      = P->I("MaxDirection");
        MeteorPerString   = P->B("MeteorPerString");
        FlipDirection     = P->B("FlipDirection");
        CountPerString    = P->B("CountPerString");
        RandomBrightness  = P->B("RandomBrightness");
        /* Vixen clears EnableGroundLevel whenever Movement is not None */
        EnableGroundLevel = P->B("EnableGroundLevel") && Movement == MeteorMove::None;
        ColorsList        = P->GL("Colors");
        if(ColorsList.empty()) ColorsList.push_back(ColorGradient(Colors::White));

        maxGroundHeight  = 0;
        xSpeedAdjustment = 1;
        ySpeedAdjustment = 1;
        wobbleAdjustment = 1;
        gradientPosition = 0;

        tempBuffer.reset();
        if(EnableGroundLevel)
        {
            /* Vixen's buffer starts as Color.Empty until cleared */
            tempBuffer = std::make_unique<PixelFrameBuffer>(BufferWi + 10, BufferHt + 10, Colors::Empty);
            Color g0 = P->G("GroundColor").GetColorAt(0);
            for(int x = 0; x < BufferWi; x++)
            {
                for(int y = 0; y < CalculateGroundLevel(((double)100 / BufferWi) * x); y++)
                {
                    tempBuffer->SetPixel(x, y, g0);
                    int temp = (int)CalculateGroundLevel(y);
                    if(temp > maxGroundHeight) maxGroundHeight = temp;
                }
            }
        }

        meteors.clear();
        meteors.reserve(32);
        maxBufferSize = std::max(BufferHt / 2, BufferWi / 2);
    }

    void CleanUpRender() override
    {
        meteors.clear();
        tempBuffer.reset();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        const Curve& LevelCurve     = P->Cv("LevelCurve");
        const Curve& TailTaperCurve = P->Cv("TailTaperCurve");

        int colorcnt = (int)ColorsList.size();
        double intervalPosFactor = GetEffectTimeIntervalPosition(frame) * 100;
        double level = LevelCurve.GetValue(intervalPosFactor) / 100;
        int length = CalculateLength(intervalPosFactor);
        int tailLength = BufferHt < 10 ? length / 10 : BufferHt * length / 100;
        int minDirection = 1;
        int maxDirection = 360;
        int pixelCount = CalculatePixelCount(intervalPosFactor);
        double centerSpeed = CalculateCenterSpeed(intervalPosFactor);
        double spreadSpeed = CalculateSpeedVariation(intervalPosFactor);
        double minSpeed = centerSpeed - (spreadSpeed / 2);
        double maxSpeed = centerSpeed + (spreadSpeed / 2);
        if(minSpeed < 0) minSpeed = 0;
        if(maxSpeed > 200) maxSpeed = 200;
        if(tailLength < 1) tailLength = 1;

        double xSpeedRatio = 1;
        double ySpeedRatio = 1;
        double minXSpeed = 1;
        double maxXSpeed = 1;
        double minYSpeed = 1;
        double maxYSpeed = 1;
        int minWobble = 1;
        int maxWobble = 1;
        double wobbleRatio = 1;

        switch(Movement)
        {
            case MeteorMove::Speed:
            {
                /* Horizontal speed control */
                double xCenterSpeed = CalculateXCenterSpeed(intervalPosFactor);
                double xSpreadSpeed = CalculateXSpeedVariation(intervalPosFactor);
                minXSpeed = xCenterSpeed - (xSpreadSpeed / 2);
                maxXSpeed = xCenterSpeed + (xSpreadSpeed / 2);
                if(minXSpeed < -100) minXSpeed = -100;
                if(maxXSpeed > 100) maxXSpeed = 100;
                if(xCenterSpeed != 0)
                {
                    if(frame != 0) xSpeedRatio = xCenterSpeed / xSpeedAdjustment;
                    xSpeedAdjustment = xCenterSpeed;
                }

                /* Vertical speed control */
                double yCenterSpeed = CalculateYCenterSpeed(intervalPosFactor);
                double ySpreadSpeed = CalculateYSpeedVariation(intervalPosFactor);
                minYSpeed = yCenterSpeed - (ySpreadSpeed / 2);
                maxYSpeed = yCenterSpeed + (ySpreadSpeed / 2);
                if(minYSpeed < -100) minYSpeed = -100;
                if(maxYSpeed > 100) maxYSpeed = 100;
                if(yCenterSpeed != 0)
                {
                    if(frame != 0) ySpeedRatio = yCenterSpeed / ySpeedAdjustment;
                    ySpeedAdjustment = yCenterSpeed;
                }
                break;
            }

            /* Wobble control */
            case MeteorMove::Wobble:
            case MeteorMove::Wobble2:
            {
                double wobbleCenterPosition = CalculateWobbleCenter(intervalPosFactor);
                double wobbleSpreadPosition = CalculateWobbleVariation(intervalPosFactor);
                minWobble = (int)(wobbleCenterPosition - (wobbleSpreadPosition / 2));
                maxWobble = (int)(wobbleCenterPosition + (wobbleSpreadPosition / 2));
                if(minWobble < -maxBufferSize) minWobble = -maxBufferSize;
                if(maxWobble > maxBufferSize) maxWobble = maxBufferSize;
                if(wobbleCenterPosition != 0)
                {
                    if(frame != 0) wobbleRatio = wobbleCenterPosition / wobbleAdjustment;
                    wobbleAdjustment = (int)wobbleCenterPosition;
                }
                break;
            }

            default:
                break;
        }

        /*-------------------------------------------------*\
        | Create new meteors and maintain the maximum       |
        | number as per the user's selection.               |
        \*-------------------------------------------------*/
        HSV hsv;
        int adjustedPixelCount;
        if(frame < pixelCount)
        {
            if(StartPosition == MeteorStartPos::InitiallyRandom && frame > pixelCount)
            {
                adjustedPixelCount = 1;
            }
            else if(StartPosition == MeteorStartPos::ZeroPosition)
            {
                adjustedPixelCount = pixelCount;
            }
            else
            {
                adjustedPixelCount = pixelCount < 10 || Movement >= MeteorMove::Wobble ? pixelCount : pixelCount / 10;
            }
        }
        else
        {
            adjustedPixelCount = pixelCount;
        }

        int stringCount = 1;
        if(CountPerString && MeteorPerString)
        {
            stringCount = BufferWi;
        }

        for(int i = 0; i < adjustedPixelCount; i++)
        {
            for(int j = 0; j < stringCount; j++)
            {
                if((int)meteors.size() >= pixelCount * stringCount) break;
                double position = (RandDouble() * ((maxSpeed) - minSpeed) + minSpeed) / 20;
                MeteorClass m;
                if(MeteorEffect == MeteorsEffectType::RandomDirection)
                {
                    minDirection = MinDirection;
                    maxDirection = MaxDirection;
                }

                int direction;
                if(MeteorEffect == MeteorsEffectType::None)
                {
                    direction = Direction;
                }
                else
                {
                    /*-------------------------------------*\
                    | If Max is lower than Min the range    |
                    | inverts, giving upward movement.      |
                    \*-------------------------------------*/
                    if(maxDirection <= minDirection)
                    {
                        direction = RandI(1, 3) == 1 ? RandI(1, maxDirection) : RandI(minDirection, 360);
                    }
                    else
                    {
                        direction = RandI(minDirection, maxDirection);
                    }
                }

                /* Moving */
                if(!CountPerString) m.X = RandI() % BufferWi;
                m.Y = RandI() % BufferHt;
                if(MeteorPerString)
                {
                    m.TailY = FlipDirection ? 1 : -1;

                    if(CountPerString)
                    {
                        bool meteorExists = false;
                        for(const MeteorClass& meteor : meteors)
                        {
                            if(meteor.X == j)
                            {
                                meteorExists = true;
                                break;
                            }
                        }

                        if(meteorExists) continue;
                        m.X = j;
                    }

                    m.DeltaY = m.TailY * position;
                    m.Y = RandI() % BufferHt;
                    m.WobbleX = -1 * ((double)std::abs(direction - 270) / 90);
                    m.WobbleY = -1 * ((double)std::abs(direction - 360) / 90);
                }
                else if(direction >= 0 && direction <= 90)
                {
                    m.TailX = ((double)direction / 90);
                    m.DeltaX = m.TailX * position;
                    m.TailY = ((double)std::abs(direction - 90) / 90);
                    m.DeltaY = m.TailY * position;
                    if(RandDouble() >= (double)(90 - direction) / 100)
                    {
                        m.X = 0;
                        m.Y = RandI() % BufferHt;
                    }
                    else
                    {
                        m.X = RandI() % BufferWi;
                        m.Y = 0;
                    }
                    m.WobbleX = ((double)std::abs(direction - 90) / 90);
                    m.WobbleY = -1 * ((double)std::abs(direction) / 90);
                }
                else if(direction > 90 && direction <= 180)
                {
                    m.TailX = ((double)std::abs(direction - 180) / 90);
                    m.DeltaX = m.TailX * position;
                    m.TailY = -1 * ((double)std::abs(direction - 90) / 90);
                    m.DeltaY = m.TailY * position;
                    if(RandDouble() >= (double)(180 - direction) / 100)
                    {
                        m.X = RandI() % BufferWi;
                        m.Y = BufferHt;
                    }
                    else
                    {
                        m.X = 0;
                        m.Y = RandI() % BufferHt;
                    }
                    m.WobbleX = -1 * ((double)std::abs(direction - 90) / 90);
                    m.WobbleY = -1 * ((double)std::abs(direction - 180) / 90);
                }
                else if(direction > 180 && direction <= 270)
                {
                    m.TailX = -1 * ((double)std::abs(direction - 180) / 90);
                    m.DeltaX = m.TailX * position;
                    m.TailY = -1 * ((double)std::abs(direction - 270) / 90);
                    m.DeltaY = m.TailY * position;
                    if(RandDouble() >= (double)(270 - direction) / 100)
                    {
                        m.X = BufferWi;
                        m.Y = RandI() % BufferHt;
                    }
                    else
                    {
                        m.X = RandI() % BufferWi;
                        m.Y = BufferHt;
                    }
                    m.WobbleX = ((double)std::abs(direction - 90) / 90);
                    m.WobbleY = -1 * ((double)std::abs(direction - 180) / 90);
                }
                else if(direction > 270 && direction <= 360)
                {
                    m.TailX = -1 * ((double)std::abs(direction - 360) / 90);
                    m.DeltaX = m.TailX * position;
                    m.TailY = ((double)std::abs(270 - direction) / 90);
                    m.DeltaY = m.TailY * position;
                    if(RandDouble() >= (double)(360 - direction) / 100)
                    {
                        m.X = RandI() % BufferWi;
                        m.Y = 0;
                    }
                    else
                    {
                        m.X = BufferWi;
                        m.Y = RandI() % BufferHt;
                    }
                    m.WobbleX = -1 * ((double)std::abs(direction - 270) / 90);
                    m.WobbleY = -1 * ((double)std::abs(direction - 360) / 90);
                }

                if(MeteorEffect == MeteorsEffectType::Explode)
                {
                    m.X = (BufferWi - 1) / 2;
                    m.Y = (BufferHt - 1) / 2;
                }
                else
                {
                    if(StartPosition == MeteorStartPos::ZeroPosition)
                    {
                        if(MeteorPerString) m.Y = FlipDirection ? 0 : BufferHt;
                    }
                    else if(StartPosition == MeteorStartPos::Random || frame < pixelCount)
                    {
                        if(!MeteorPerString) m.X = RandI() % BufferWi - 1;
                        m.Y = BufferHt - 1 <= maxGroundHeight ? 0 : RandI(maxGroundHeight, BufferHt - 1);
                    }
                }

                m.DeltaXOrig = m.DeltaX;
                m.DeltaYOrig = m.DeltaY;

                if(Movement == MeteorMove::Speed)
                {
                    m.XSpeed = (RandDouble() * ((maxXSpeed) - minXSpeed) + minXSpeed);
                    m.YSpeed = (RandDouble() * ((maxYSpeed) - minYSpeed) + minYSpeed);
                }

                m.Wobble = RandI(minWobble, maxWobble);
                if(RandI(0, 2) == 1 && Movement == MeteorMove::Wobble2) m.Wobble = -m.Wobble;

                switch(ColorType)
                {
                    case MeteorsColour::Range:  /* Two random colours from the list per meteor */
                    {
                        HSV a = HSV::FromRGB(ColorsList[RandI() % colorcnt].GetColorAt((intervalPosFactor) / 100));
                        HSV b = HSV::FromRGB(ColorsList[RandI() % colorcnt].GetColorAt((intervalPosFactor) / 100));
                        m.Hsv = SetRangeColor(a, b);
                        break;
                    }
                    case MeteorsColour::Palette:  /* All colours are used */
                        m.Hsv = HSV::FromRGB(ColorsList[RandI() % colorcnt].GetColorAt((intervalPosFactor) / 100));
                        break;
                    case MeteorsColour::Gradient:
                        m.Color = RandI() % colorcnt;
                        gradientPosition = 100 / (double)tailLength / 100;
                        m.Hsv = HSV::FromRGB(ColorsList[m.Color].GetColorAt(0));
                        break;
                    default:
                        break;
                }

                m.HsvBrightness = RandomBrightness ? RandDouble() * (1.0 - .20) + .20 : 1;
                meteors.push_back(m);
            }
        }

        if(EnableGroundLevel)
        {
            hsv = HSV::FromRGB(P->G("GroundColor").GetColorAt((intervalPosFactor) / 100));
            hsv.V = Clip01(hsv.V * (LevelCurve.GetValue(intervalPosFactor) / 100));
            for(int x = 0; x < BufferWi; x++)
            {
                for(int y = 0; y < CalculateGroundLevel(((double)100 / BufferWi) * x); y++)
                {
                    if(tempBuffer->GetColorAt(x, y) != Colors::Empty)
                    {
                        frameBuffer.SetPixel(x, y, hsv);
                    }
                }
            }
        }

        /*-------------------------------------------------*\
        | Render meteors                                    |
        \*-------------------------------------------------*/
        for(MeteorClass& meteor : meteors)
        {
            int xOffsetAdj = 0;
            int yOffsetAdj = 0;
            if(Movement >= MeteorMove::Wobble)
            {
                xOffsetAdj = (int)(meteor.WobbleX * meteor.Wobble);
                yOffsetAdj = (int)(meteor.WobbleY * meteor.Wobble);
            }

            meteor.DeltaX += meteor.DeltaXOrig + meteor.XSpeed;
            meteor.DeltaY += meteor.DeltaYOrig + meteor.YSpeed;
            int colorX = xOffsetAdj + meteor.X + (int)meteor.DeltaX - BufferWi / 100;
            int colorY = yOffsetAdj + meteor.Y + (int)meteor.DeltaY + BufferHt / 100;

            if(Movement >= MeteorMove::Wobble)
            {
                if(colorX < 0) colorX = BufferWi + colorX;
                if(colorY < 0) colorY = BufferHt + colorY;
                if(colorX > BufferWi) colorX = colorX - BufferWi;
                if(colorY > BufferHt) colorY = colorY - BufferHt;
            }

            for(int ph = 0; ph < tailLength; ph++)
            {
                switch(ColorType)
                {
                    case MeteorsColour::RainBow:  /* No user colours are used for Rainbow */
                        meteor.Hsv.H = RandI() % 1000 / 1000.0f;
                        meteor.Hsv.S = 1.0f;
                        meteor.Hsv.V = 1.0f;
                        break;
                    case MeteorsColour::Gradient:
                        meteor.Hsv = HSV::FromRGB(ColorsList[meteor.Color].GetColorAt(gradientPosition * ph));
                        break;
                    default:
                        break;
                }
                hsv = meteor.Hsv;
                hsv.V = Clip01(hsv.V * (meteor.HsvBrightness * (TailTaperCurve.GetValue(ph / (double)tailLength * 100) / 100) * level));

                int decPlaces = (int)(std::fmod(meteor.TailX * ph, 1.0) * 100);
                if(decPlaces <= 40 || decPlaces >= 60)
                {
                    int tx = (int)BankersRound(meteor.TailX * ph);
                    int ty = (int)BankersRound(meteor.TailY * ph);
                    if(MeteorEffect == MeteorsEffectType::Explode && ph > 0 &&
                       (colorX == (BufferWi / 2) + tx || colorX == (BufferWi / 2) - tx ||
                        colorY == (BufferHt / 2) + ty || colorY == (BufferHt / 2) - ty))
                    {
                        break;
                    }
                    frameBuffer.SetPixel(colorX - tx, colorY - ty, hsv);
                }
            }

            if(colorX > 0 && colorX < BufferWi - 1 && colorY > 0 && colorY < BufferHt && EnableGroundLevel)
            {
                if(!tempBuffer->GetColorAt(colorX, colorY).IsEmpty())
                {
                    if(frame > 1)
                    {
                        static const int burrow[][2] =
                        {
                            { 0, 0}, { 0,-1}, {-1, 0}, { 1, 0}, { 0, 1}, { 1, 1}, {-1, 1},
                            { 1, 2}, {-1, 2}, { 1, 3}, {-1, 3}, { 2, 3}, {-2, 3}, { 2, 2},
                            {-2, 2}, { 0, 2}, { 0, 3}, {-2, 4}, {-1, 4}, { 0, 4}, { 1, 4}, { 2, 4}
                        };
                        for(const auto& o : burrow)
                        {
                            tempBuffer->SetPixel(colorX + o[0], colorY + o[1], Colors::Empty);
                        }
                    }
                    meteor.Expired = true;
                }
            }

            if(colorX >= BufferWi + tailLength || colorY >= BufferHt + tailLength ||
               colorX < 0 - tailLength || colorY < 0 - tailLength)
            {
                meteor.Expired = true;  /* reached the end of the grid */
            }

            meteor.XSpeed = meteor.XSpeed * xSpeedRatio;
            meteor.YSpeed = meteor.YSpeed * ySpeedRatio;
            meteor.Wobble = meteor.Wobble * wobbleRatio;

            if(meteor.Expired)
            {
                switch(Movement)
                {
                    case MeteorMove::Speed:
                    case MeteorMove::Wobble:
                    case MeteorMove::Wobble2:
                    case MeteorMove::Wrap:
                    {
                        if(colorX < 0)
                        {
                            meteor.DeltaX = 0;
                            meteor.X = BufferWi;
                        }
                        if(colorY < 0)
                        {
                            meteor.DeltaY = 0;
                            meteor.Y = BufferHt;
                        }
                        if(colorX > BufferWi)
                        {
                            meteor.DeltaX = 0;
                            meteor.X = 0;
                        }
                        if(colorY > BufferHt)
                        {
                            meteor.DeltaY = 0;
                            meteor.Y = 0;
                        }
                        meteor.Expired = false;
                        break;
                    }
                    case MeteorMove::Bounce:
                    {
                        if(colorX < 0)
                        {
                            meteor.X = 0;
                            meteor.DeltaX = 0;
                            meteor.DeltaXOrig = -meteor.DeltaXOrig;
                            meteor.TailX = -meteor.TailX;
                            meteor.XSpeed = -meteor.XSpeed;
                        }
                        if(colorY < 0)
                        {
                            meteor.Y = 0;
                            meteor.DeltaY = 0;
                            meteor.DeltaYOrig = -meteor.DeltaYOrig;
                            meteor.TailY = -meteor.TailY;
                            meteor.YSpeed = -meteor.YSpeed;
                        }
                        if(colorX > BufferWi)
                        {
                            meteor.X = BufferWi;
                            meteor.DeltaX = 0;
                            meteor.DeltaXOrig = -meteor.DeltaXOrig;
                            meteor.TailX = -meteor.TailX;
                            meteor.XSpeed = -meteor.XSpeed;
                        }
                        if(colorY > BufferHt)
                        {
                            meteor.Y = BufferHt;
                            meteor.DeltaY = 0;
                            meteor.DeltaYOrig = -meteor.DeltaYOrig;
                            meteor.TailY = -meteor.TailY;
                            meteor.YSpeed = -meteor.YSpeed;
                        }
                        meteor.Expired = false;
                        break;
                    }
                    default:
                        break;
                }
            }
        }

        if(Movement == MeteorMove::None)
        {
            /* delete old meteors */
            size_t w = 0;
            for(size_t r = 0; r < meteors.size(); r++)
            {
                if(!meteors[r].Expired) meteors[w++] = meteors[r];
            }
            meteors.resize(w);
        }
    }

private:
    double CalculateSpeedVariation(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("SpeedVariationCurve").GetValue(intervalPos), 200, 0) * FrameTime / 50.0;
    }

    double CalculateCenterSpeed(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("CenterSpeedCurve").GetValue(intervalPos), 200, 0) * FrameTime / 50.0;
    }

    int CalculatePixelCount(double intervalPos) const
    {
        int value = (int)ScaleCurveToValue(P->Cv("PixelCountCurve").GetValue(intervalPos), 200, 1);
        if(value < 1) value = 1;
        return value;
    }

    int CalculateLength(double intervalPos) const
    {
        int value = (int)ScaleCurveToValue(P->Cv("LengthCurve").GetValue(intervalPos), 100, 1);
        if(value < 1) value = 1;
        return value;
    }

    double CalculateGroundLevel(double intervalPos) const
    {
        int maxGround = MeteorEffect == MeteorsEffectType::Explode ? 0 : 6;
        return ScaleCurveToValue(P->Cv("GroundLevelCurve").GetValue(intervalPos), BufferHt - maxGround, 0);
    }

    double CalculateXCenterSpeed(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("XCenterSpeedCurve").GetValue(intervalPos), 5, -5);
    }

    double CalculateXSpeedVariation(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("XSpeedVariationCurve").GetValue(intervalPos), 10, 0);
    }

    double CalculateYCenterSpeed(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("YCenterSpeedCurve").GetValue(intervalPos), 5, -5);
    }

    double CalculateYSpeedVariation(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("YSpeedVariationCurve").GetValue(intervalPos), 10, 0);
    }

    double CalculateWobbleCenter(double intervalPos) const
    {
        return BankersRound(ScaleCurveToValue(P->Cv("WobbleCurve").GetValue(intervalPos), maxBufferSize, -maxBufferSize));
    }

    int CalculateWobbleVariation(double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(P->Cv("WobbleVariationCurve").GetValue(intervalPos), maxBufferSize, 0));
    }

    /* A random number between num1 and num2 */
    float RandomRange(float num1, float num2)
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

    /* Used for the Range colour type */
    HSV SetRangeColor(const HSV& hsv1, const HSV& hsv2)
    {
        float h = RandomRange((float)hsv1.H, (float)hsv2.H);
        float s = RandomRange((float)hsv1.S, (float)hsv2.S);
        return HSV(h, s, 1.0f);
    }
};

SEQ_REGISTER_EFFECT(FxMeteors, "Meteors", "Meteors", "Pixel Lighting", 120, 170, 255,
                    "Meteors with tapering tails falling, flying at random or exploding from the centre.")

}
