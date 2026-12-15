/*---------------------------------------------------------*\
| FxSnowflakes.cpp                                          |
|                                                           |
|   Snowflakes: falling, exploding or gridded flakes with   |
|   optional build-up, fades, wobble, bounce and wrap.      |
|                                                           |
|   Ported from Vixen 3 Snowflakes module (Copyright Vixen  |
|   Team, BSD-style licence; see THIRD_PARTY_NOTICES.md).   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace Seq
{

namespace
{

/* SnowflakeType */
enum SfType
{
    SfRandom = 0,
    SfSingle,
    SfThree,
    SfFive,
    SfNine,
    SfThirteen,
    SfThirteenV2,
    SfSeventeen,
    SfTwentyNine,
    SfFortyFive,
    SfTypeCount
};

/* SnowflakeEffect (Vixen display names: Falling, Random, Explode, Grid, Grid Offset) */
enum SfEffect
{
    SfeNone = 0,
    SfeRandomDirection,
    SfeExplode,
    SfeGrid,
    SfeGridOffset
};

/* SnowFlakeMovement */
enum SfMovement
{
    SfmNone = 0,
    SfmBounce,
    SfmWrap,
    SfmSpeed,
    SfmWobble,
    SfmWobble2
};

/* FadeType */
enum SfFade
{
    SffNone = 0,
    SffIn,
    SffOut,
    SffInOut
};

/* SnowflakeColorType */
enum SfColorType
{
    SfcRange = 0,
    SfcPalette,
    SfcRainBow,
    SfcAlternate
};

/* Vixen's HSV is a value type whose setters clamp to 0..1 */
inline void SetV(HSV& h, double v) { h.V = HSV::Clamp(v, 0.0, 1.0); }

struct SnowFlake
{
    int     X = 0;
    int     Y = 0;
    double  DeltaX = 0;
    double  DeltaY = 0;
    double  DeltaXOrig = 0;
    double  DeltaYOrig = 0;
    HSV     OuterHsv;
    HSV     InnerHsv;
    bool    Expired = false;
    int     Type = SfRandom;
    double  OuterHsvBrightness = 0;
    bool    BuildUp = false;
    int     BuildUpX = 0;
    int     BuildUpY = 0;
    double  XSpeed = 0;
    double  YSpeed = 0;
    double  WobbleX = 0;
    double  WobbleY = 0;
    double  Wobble = 0;
    int     SnowflakeWidth = 0;
    int     FadeType = SffNone;
    bool    Direction = false;
};

inline Curve Flat(double v)
{
    return Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{v, v});
}

}

class FxSnowflakes : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, false);

        /*-------------------------------------------------*\
        | Config                                            |
        \*-------------------------------------------------*/
        s.Enum("SnowflakeType", "Flake Type", "Configuration", SfRandom,
               {"Random", "1 Point", "3 Point", "5 Point", "9 Point", "13 Point", "13-2 Point", "17 Point", "29 Point", "45 Point"})
            .description = "Controls the type of snowflake.";

        PropDesc& p45 = s.Bool("PointFlake45", "Include 45Pt", "Configuration", false);
        p45.description = "Include 45 point flakes in the random selection (they are too big for small matrices).";
        p45.visible = [](const PropertyBag& b) { return b.I("SnowflakeType") == SfRandom; };

        s.Enum("SnowflakeEffect", "Motion", "Configuration", SfeNone, {"Falling", "Random", "Explode", "Grid", "Grid Offset"})
            .description = "Controls how the flakes move: falling, random direction, exploding from the centre, or fixed in a grid.";

        s.Enum("FadeType", "Fade Type", "Configuration", SffNone, {"None", "In", "Out", "In/Out"})
            .description = "Type of fade applied to each snowflake.";

        PropDesc& bus = s.CurveP("BuildUpSpeedCurve", "Build-up Speed", "Configuration", Flat(15.0));
        bus.description = "Adjusts how fast the build-up of snow is.";
        bus.visible = [](const PropertyBag& b) { return b.B("SnowBuildUp") && b.I("SnowflakeEffect") <= 2; };

        PropDesc& sbu = s.Bool("SnowBuildUp", "Snow Build-up", "Configuration", false);
        sbu.description = "Allows the snowflakes to build up at the bottom of the element.";
        sbu.visible = [](const PropertyBag& b)
        {
            int e = b.I("SnowflakeEffect");
            return e != SfeExplode && b.I("SnowFlakeMovement") == SfmNone && e <= 2;
        };

        PropDesc& ibu = s.Int("InitialBuildUp", "Initial Build-up", "Configuration", 0, 0, 100);
        ibu.description = "Sets the height of the initial snow build-up at the bottom of the element.";
        ibu.visible = [](const PropertyBag& b) { return b.B("SnowBuildUp") && b.I("SnowflakeEffect") <= 2; };

        PropDesc& mnd = s.Int("MinDirection", "Min Angle", "Configuration", 145, 1, 360);
        mnd.description = "Minimum angle the snowflake moves.";
        mnd.visible = [](const PropertyBag& b) { return b.I("SnowflakeEffect") == SfeRandomDirection; };

        PropDesc& mxd = s.Int("MaxDirection", "Max Angle", "Configuration", 215, 1, 360);
        mxd.description = "Maximum angle the snowflake moves.";
        mxd.visible = [](const PropertyBag& b) { return b.I("SnowflakeEffect") == SfeRandomDirection; };

        PropDesc& fs = s.CurveP("FadeSpeed", "Fade Speed", "Configuration", Flat(40.0));
        fs.description = "Adjusts the fade speed of each snowflake over the length of the effect.";
        fs.visible = [](const PropertyBag& b) { return b.I("FadeType") != SffNone; };

        PropDesc& cs = s.CurveP("CenterSpeedCurve", "Speed", "Configuration", Flat(11.0));
        cs.description = "Speed of the snowflakes.";
        cs.curveIsSpeed = true;
        cs.visible = [](const PropertyBag& b) { return b.I("SnowflakeEffect") <= 2; };

        PropDesc& sv = s.CurveP("SpeedVariationCurve", "Speed Variation", "Configuration", Flat(8.0));
        sv.description = "Randomly adjusts the speed around the speed level by the amount of variation.";
        sv.visible = [](const PropertyBag& b) { return b.I("SnowflakeEffect") <= 2; };

        PropDesc& fc = s.CurveP("FlakeCountCurve", "Flake Count", "Configuration", Flat(10.0));
        fc.description = "Controls the number of flakes.";
        fc.visible = [](const PropertyBag& b) { return b.I("SnowflakeEffect") <= 2; };

        PropDesc& hfc = s.Int("HFlakeCount", "Horizontal Flake Count", "Configuration", 4, 2, 50);
        hfc.description = "Adjusts the number of horizontal snowflakes.";
        hfc.visible = [](const PropertyBag& b) { return b.I("SnowflakeEffect") > 2; };

        PropDesc& vfc = s.Int("VFlakeCount", "Vertical Flake Count", "Configuration", 4, 2, 50);
        vfc.description = "Adjusts the number of vertical snowflakes.";
        vfc.visible = [](const PropertyBag& b) { return b.I("SnowflakeEffect") > 2; };

        PropDesc& mv = s.Enum("SnowFlakeMovement", "Movement", "Configuration", SfmNone,
                              {"None", "Bounce", "Wrap", "Speed", "Wobble", "Wobble Both Directions"});
        mv.description = "Adjusts the type of movement.";
        mv.visible = [](const PropertyBag& b) { return b.I("SnowflakeEffect") <= 2; };

        s.Bool("RandomBrightness", "Random Intensity", "Configuration", true).description =
            "Gives each snowflake a random intensity.";

        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        auto wobbleVis = [](const PropertyBag& b) { return b.I("SnowFlakeMovement") >= SfmWobble && b.I("SnowflakeEffect") <= 2; };
        auto speedVis  = [](const PropertyBag& b) { return b.I("SnowFlakeMovement") == SfmSpeed || b.I("SnowflakeEffect") > 2; };

        PropDesc& wb = s.CurveP("WobbleCurve", "Wobble", "Movement",
                                Curve(std::vector<double>{0.0, 33.0, 66.0, 100.0}, std::vector<double>{30.0, 70.0, 30.0, 70.0}));
        wb.description = "Moves the snowflakes from side to side.";
        wb.visible = wobbleVis;

        PropDesc& wv = s.CurveP("WobbleVariationCurve", "Wobble Variation", "Movement", Flat(10.0));
        wv.description = "Randomly adjusts the wobble around the wobble level by the amount of variation.";
        wv.visible = wobbleVis;

        PropDesc& xs = s.CurveP("XCenterSpeedCurve", "Horizontal Center Speed", "Movement", Flat(50.0));
        xs.description = "Horizontal centre speed.";
        xs.visible = speedVis;

        PropDesc& xv = s.CurveP("XSpeedVariationCurve", "Horizontal Speed Variation", "Movement", Flat(0.0));
        xv.description = "Randomly adjusts the speed around the centre speed by the amount of variation.";
        xv.visible = speedVis;

        PropDesc& ys = s.CurveP("YCenterSpeedCurve", "Vertical Center Speed", "Movement", Flat(50.0));
        ys.description = "Vertical centre speed.";
        ys.visible = speedVis;

        PropDesc& yv = s.CurveP("YSpeedVariationCurve", "Vertical Speed Variation", "Movement", Flat(0.0));
        yv.description = "Randomly adjusts the speed around the centre speed by the amount of variation.";
        yv.visible = speedVis;

        /*-------------------------------------------------*\
        | Color                                             |
        \*-------------------------------------------------*/
        s.Enum("ColorType", "Color Type", "Color", SfcPalette, {"Range", "Palette", "Rainbow", "Alternate"})
            .description = "Controls the type of colour.";

        PropDesc& cc = s.Bool("CycleColor", "Cycle Color", "Color", true);
        cc.description = "Picks a new colour each time a snowflake fades back in.";
        cc.visible = [](const PropertyBag& b) { return b.I("FadeType") != SffNone && b.I("ColorType") != SfcAlternate; };

        PropDesc& ic = s.GradientList("InnerColor", "Center Color", "Color", {ColorGradient(Colors::Blue)});
        ic.description = "Colours of the centre of each flake.";
        ic.visible = [](const PropertyBag& b) { return b.I("ColorType") != SfcRainBow; };

        PropDesc& oc = s.GradientList("OutSideColor", "Outer Color", "Color", {ColorGradient(Colors::White)});
        oc.description = "Colours of the outside of each flake.";
        oc.visible = [](const PropertyBag& b) { return b.I("ColorType") != SfcRainBow; };

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("LevelCurve", "Brightness", "Brightness", Curve(Curve::Type::Flat100)).description =
            "Controls the brightness of the effect.";
    }

protected:
    /*-----------------------------------------------------*\
    | Properties read once per render                       |
    \*-----------------------------------------------------*/
    int     snowflakeType = 0;
    bool    pointFlake45 = false;
    int     snowflakeEffect = 0;
    int     fadeType = 0;
    bool    snowBuildUp = false;
    int     initialBuildUpProp = 0;
    int     minDirectionProp = 145;
    int     maxDirectionProp = 215;
    int     hFlakeCount = 4;
    int     vFlakeCount = 4;
    int     movement = 0;
    bool    randomBrightness = true;
    int     colorType = 1;
    bool    cycleColor = true;
    std::vector<ColorGradient> innerColor;
    std::vector<ColorGradient> outSideColor;
    const Curve* buildUpSpeedCurve = nullptr;
    const Curve* fadeSpeedCurve = nullptr;
    const Curve* centerSpeedCurve = nullptr;
    const Curve* speedVariationCurve = nullptr;
    const Curve* flakeCountCurve = nullptr;
    const Curve* wobbleCurve = nullptr;
    const Curve* wobbleVariationCurve = nullptr;
    const Curve* xCenterSpeedCurve = nullptr;
    const Curve* xSpeedVariationCurve = nullptr;
    const Curve* yCenterSpeedCurve = nullptr;
    const Curve* ySpeedVariationCurve = nullptr;
    const Curve* levelCurve = nullptr;

    /*-----------------------------------------------------*\
    | Render state                                          |
    \*-----------------------------------------------------*/
    std::vector<SnowFlake> snowFlakes;
    int     increaseFlakeCount = 0;
    int     snowfalakeCountAdjust = 0;
    double  xSpeedAdjustment = 1;
    double  ySpeedAdjustment = 1;
    int     wobbleAdjustment = 1;
    int     maxBufferSize = 0;
    double  Xposition = 0;
    double  Yposition = 0;
    bool    Offset = false;

    /* BaseEffect.Rand / RandDouble */
    int     RandI()                 { return Rand.Next(); }
    int     RandI(int mn, int mx)   { return Rand.Next(mn, mx); }
    double  RandDouble()            { return Rand.NextDouble(); }

    void SetupRender() override
    {
        snowflakeType       = P->I("SnowflakeType");
        pointFlake45        = P->B("PointFlake45");
        snowflakeEffect     = P->I("SnowflakeEffect");
        fadeType            = P->I("FadeType");
        movement            = P->I("SnowFlakeMovement");
        snowBuildUp         = P->B("SnowBuildUp");
        /* Vixen's property setters clear Snow Build-up for Explode and for any movement other than None */
        if(snowflakeEffect == SfeExplode || movement != SfmNone) snowBuildUp = false;
        initialBuildUpProp  = P->I("InitialBuildUp");
        minDirectionProp    = P->I("MinDirection");
        maxDirectionProp    = P->I("MaxDirection");
        hFlakeCount         = std::max(1, P->I("HFlakeCount"));
        vFlakeCount         = std::max(1, P->I("VFlakeCount"));
        randomBrightness    = P->B("RandomBrightness");
        colorType           = P->I("ColorType");
        cycleColor          = P->B("CycleColor");
        innerColor          = P->GL("InnerColor");
        outSideColor        = P->GL("OutSideColor");
        if(innerColor.empty())   innerColor.push_back(ColorGradient(Colors::Blue));
        if(outSideColor.empty()) outSideColor.push_back(ColorGradient(Colors::White));

        buildUpSpeedCurve    = &P->Cv("BuildUpSpeedCurve");
        fadeSpeedCurve       = &P->Cv("FadeSpeed");
        centerSpeedCurve     = &P->Cv("CenterSpeedCurve");
        speedVariationCurve  = &P->Cv("SpeedVariationCurve");
        flakeCountCurve      = &P->Cv("FlakeCountCurve");
        wobbleCurve          = &P->Cv("WobbleCurve");
        wobbleVariationCurve = &P->Cv("WobbleVariationCurve");
        xCenterSpeedCurve    = &P->Cv("XCenterSpeedCurve");
        xSpeedVariationCurve = &P->Cv("XSpeedVariationCurve");
        yCenterSpeedCurve    = &P->Cv("YCenterSpeedCurve");
        ySpeedVariationCurve = &P->Cv("YSpeedVariationCurve");
        levelCurve           = &P->Cv("LevelCurve");

        increaseFlakeCount    = 0;
        snowfalakeCountAdjust = 0;
        snowFlakes.clear();
        xSpeedAdjustment = 1;
        ySpeedAdjustment = 1;
        wobbleAdjustment = 1;
        maxBufferSize    = std::max(BufferHt / 2, BufferWi / 2);
        Offset           = false;
    }

    void CleanUpRender() override
    {
        snowFlakes.clear();
        snowFlakes.shrink_to_fit();
    }

    /*-----------------------------------------------------*\
    | Curve scaling helpers                                 |
    \*-----------------------------------------------------*/
    double CalculateCount(double ip) const
    {
        double v = ScaleCurveToValue(flakeCountCurve->GetValue(ip), 100, 1);
        return v < 1 ? 1 : v;
    }
    double CalculateSpeedVariation(double ip) const
    {
        double v = ScaleCurveToValue(speedVariationCurve->GetValue(ip), 60, 1) * FrameTime / 50.0;
        return v < 1 ? 1 : v;
    }
    double CalculateCenterSpeed(double ip) const
    {
        double v = ScaleCurveToValue(centerSpeedCurve->GetValue(ip), 60, 1) * FrameTime / 50.0;
        return v < 1 ? 1 : v;
    }
    double CalculateInitialBuildUp() const          { return ScaleCurveToValue(initialBuildUpProp, BufferHt, 0); }
    double CalculateBuildUpSpeed(double ip) const   { return ScaleCurveToValue(buildUpSpeedCurve->GetValue(ip), 80, 1); }
    double CalculateXCenterSpeed(double ip) const   { return ScaleCurveToValue(xCenterSpeedCurve->GetValue(ip), 5, -5); }
    double CalculateXSpeedVariation(double ip) const{ return ScaleCurveToValue(xSpeedVariationCurve->GetValue(ip), 10, 0); }
    double CalculateYCenterSpeed(double ip) const   { return ScaleCurveToValue(yCenterSpeedCurve->GetValue(ip), 5, -5); }
    double CalculateYSpeedVariation(double ip) const{ return ScaleCurveToValue(ySpeedVariationCurve->GetValue(ip), 10, 0); }
    double CalculateWobbleCenter(double ip) const
    {
        return BankersRound(ScaleCurveToValue(wobbleCurve->GetValue(ip), maxBufferSize, -maxBufferSize));
    }
    int CalculateWobbleVariation(double ip) const
    {
        return (int)BankersRound(ScaleCurveToValue(wobbleVariationCurve->GetValue(ip), maxBufferSize, 0));
    }
    double CalculateFadeSpeed(double ip) const
    {
        return ScaleCurveToValue(fadeSpeedCurve->GetValue(ip), 0.1, 0) * FrameTime / 50.0;
    }

    /* Random value between two colour components (Vixen works in float here) */
    float RandomRange(float num1, float num2)
    {
        double hi, lo;
        if(num1 < num2) { lo = num1; hi = num2; }
        else            { lo = num2; hi = num1; }
        return (float)(RandDouble() * (hi - lo) + lo);
    }

    HSV SetRangeColor(const HSV& a, const HSV& b)
    {
        float h = RandomRange((float)a.H, (float)b.H);
        float s = RandomRange((float)a.S, (float)b.S);
        return HSV(HSV::Clamp(h, 0, 1), HSV::Clamp(s, 0, 1), 1.0f);
    }

    int RandomFlakeType()
    {
        int t;
        do
        {
            t = RandI(0, SfTypeCount);
        } while(!pointFlake45 && t == SfFortyFive);
        return t;
    }

    HSV GradHsv(const std::vector<ColorGradient>& list, int idx, double ip) const
    {
        return HSV::FromRGB(list[(size_t)idx].GetColorAt(ip / 100));
    }

    /*-----------------------------------------------------*\
    | Render one frame                                      |
    \*-----------------------------------------------------*/
    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        int colorcntOutSide = (int)outSideColor.size();
        int colorcntInside  = (int)innerColor.size();
        int minDirection = 1;
        int maxDirection = 360;
        double intervalPosFactor = GetEffectTimeIntervalPosition(frame) * 100;
        double level = levelCurve->GetValue(intervalPosFactor) / 100;

        int flakeCount;
        if(snowflakeEffect < 3)
        {
            flakeCount = (int)(snowflakeEffect == SfeExplode && frame < CalculateCount(intervalPosFactor)
                                   ? 1 : CalculateCount(intervalPosFactor));
        }
        else
        {
            flakeCount = vFlakeCount * hFlakeCount;
        }

        int initialBuildUp = !snowBuildUp
            ? 0
            : (int)(CalculateInitialBuildUp() + (CalculateBuildUpSpeed(intervalPosFactor) * (frame / 100.0)));

        double centerSpeed = CalculateCenterSpeed(intervalPosFactor);
        double spreadSpeed = CalculateSpeedVariation(intervalPosFactor);
        double fadeSpeed   = CalculateFadeSpeed(intervalPosFactor);
        double minSpeed    = centerSpeed - (spreadSpeed / 2);
        double maxSpeed    = centerSpeed + (spreadSpeed / 2);
        if(minSpeed < 1)  minSpeed = 1;
        if(maxSpeed > 60) maxSpeed = 60;

        double xSpeedRatio = 1;
        double ySpeedRatio = 1;
        double minXSpeed = 1;
        double maxXSpeed = 1;
        double minYSpeed = 1;
        double maxYSpeed = 1;
        int    minWobble = 1;
        int    maxWobble = 1;
        double wobbleRatio = 1;
        double XGridSpacing = ((double)BufferWi / hFlakeCount - 1) + 1;
        double YGridSpacing = ((double)BufferHt / vFlakeCount - 1) + 1;
        Yposition = YGridSpacing / 2;
        Xposition = XGridSpacing / 2;

        if(movement == SfmSpeed || snowflakeEffect > 2)
        {
            /* Horizontal speed control */
            double xCenterSpeed = CalculateXCenterSpeed(intervalPosFactor);
            double xSpreadSpeed = CalculateXSpeedVariation(intervalPosFactor);
            minXSpeed = xCenterSpeed - (xSpreadSpeed / 2);
            maxXSpeed = xCenterSpeed + (xSpreadSpeed / 2);
            if(minXSpeed < -100) minXSpeed = -100;
            if(maxXSpeed > 100)  maxXSpeed = 100;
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
            if(maxYSpeed > 100)  maxYSpeed = 100;
            if(yCenterSpeed != 0)
            {
                if(frame != 0) ySpeedRatio = yCenterSpeed / ySpeedAdjustment;
                ySpeedAdjustment = yCenterSpeed;
            }
        }
        else if(movement == SfmWobble || movement == SfmWobble2)
        {
            double wobbleCenterPosition = CalculateWobbleCenter(intervalPosFactor);
            double wobbleSpreadPosition = CalculateWobbleVariation(intervalPosFactor);
            minWobble = (int)(wobbleCenterPosition - (wobbleSpreadPosition / 2));
            maxWobble = (int)(wobbleCenterPosition + (wobbleSpreadPosition / 2));
            if(minWobble < -maxBufferSize) minWobble = -maxBufferSize;
            if(maxWobble > maxBufferSize)  maxWobble = maxBufferSize;
            if(wobbleCenterPosition != 0)
            {
                if(frame != 0) wobbleRatio = wobbleCenterPosition / wobbleAdjustment;
                wobbleAdjustment = (int)wobbleCenterPosition;
            }
        }

        /*-------------------------------------------------*\
        | Create new flakes                                 |
        \*-------------------------------------------------*/
        for(int i = 0; i < flakeCount; i++)
        {
            SnowFlake m;

            m.Type = snowflakeType == SfRandom ? RandomFlakeType() : snowflakeType;

            switch(m.Type)
            {
                case SfFive:
                case SfNine:
                    m.SnowflakeWidth = 2;
                    break;
                case SfThirteen:
                case SfThirteenV2:
                case SfSeventeen:
                    m.SnowflakeWidth = 3;
                    break;
                case SfFortyFive:
                case SfTwentyNine:
                    m.SnowflakeWidth = 5;
                    break;
                default:
                    m.SnowflakeWidth = 1;
                    break;
            }

            if(snowflakeEffect != SfeGrid && snowflakeEffect != SfeGridOffset)
            {
                if(snowFlakes.size() >= CalculateCount(intervalPosFactor) + increaseFlakeCount - snowfalakeCountAdjust) break;
                double position = (RandDouble() * ((maxSpeed + 1) - minSpeed) + minSpeed) / 5;
                if(snowflakeEffect == SfeRandomDirection)
                {
                    minDirection = minDirectionProp;
                    maxDirection = maxDirectionProp;
                }

                int direction;
                if(snowflakeEffect == SfeNone)
                {
                    /* Standard flakes fall between 145 and 215 degrees */
                    direction = RandI(145, 215);
                }
                else
                {
                    /* A max below the min inverts the range (upward motion) */
                    if(maxDirection <= minDirection)
                    {
                        direction = RandI(1, 3) == 1 ? RandI(1, maxDirection) : RandI(minDirection, 360);
                    }
                    else
                    {
                        direction = RandI(minDirection, maxDirection);
                    }
                }

                if(direction > 0 && direction <= 90)
                {
                    m.DeltaX  = ((double)direction / 90) * position;
                    m.DeltaY  = ((double)std::abs(direction - 90) / 90) * position;
                    m.WobbleX = ((double)std::abs(direction - 90) / 90);
                    m.WobbleY = -1 * ((double)std::abs(direction) / 90);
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
                }
                else if(direction > 90 && direction <= 180)
                {
                    m.DeltaX  = ((double)std::abs(direction - 180) / 90) * position;
                    m.DeltaY  = (-1 * ((double)std::abs(direction - 90) / 90)) * position;
                    m.WobbleX = -1 * ((double)std::abs(direction - 90) / 90);
                    m.WobbleY = -1 * ((double)std::abs(direction - 180) / 90);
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
                }
                else if(direction > 180 && direction <= 270)
                {
                    m.DeltaX  = (-1 * ((double)std::abs(direction - 180) / 90)) * position;
                    m.DeltaY  = (-1 * ((double)std::abs(direction - 270) / 90)) * position;
                    m.WobbleX = ((double)std::abs(direction - 90) / 90);
                    m.WobbleY = -1 * ((double)std::abs(direction - 180) / 90);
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
                }
                else if(direction > 270 && direction <= 360)
                {
                    m.DeltaX  = (-1 * ((double)std::abs(direction - 360) / 90)) * position;
                    m.DeltaY  = ((double)std::abs(270 - direction) / 90) * position;
                    m.WobbleX = -1 * ((double)std::abs(direction - 270) / 90);
                    m.WobbleY = -1 * ((double)std::abs(direction - 360) / 90);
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
                }

                /* Explode starts in the centre of the grid */
                if(snowflakeEffect == SfeExplode)
                {
                    m.X = BufferWi / 2;
                    m.Y = BufferHt / 2;
                }

                if(frame == 0)
                {
                    m.X = RandI() % BufferWi - 1;
                    m.Y = RandI(0, BufferHt - 1);
                }

                if(frame == 0)
                {
                    m.X = RandI(0, BufferWi);
                    m.Y = RandI(0, BufferHt);
                }

                m.DeltaXOrig = m.DeltaX;
                m.DeltaYOrig = m.DeltaY;

                m.Wobble = RandI(minWobble, maxWobble);
                if(RandI(0, 2) == 1 && movement == SfmWobble2) m.Wobble = -m.Wobble;
            }
            else
            {
                if(frame != 0) break;

                /* Grid location of the flakes for Grid and Grid Offset */
                double gridOffset = Offset ? (snowflakeEffect == SfeGridOffset ? YGridSpacing / 2 : 0) : 0;

                m.X = (int)Xposition;
                m.Y = (int)((int)Yposition + gridOffset);

                Xposition += XGridSpacing;
                if((i + 1) % hFlakeCount == 0)
                {
                    Yposition += YGridSpacing;
                    Xposition = XGridSpacing / 2;
                    if(hFlakeCount % 2 != 0) Offset = !Offset;
                }
                Offset = !Offset;
            }

            if(movement == SfmSpeed || snowflakeEffect > 2)
            {
                m.XSpeed = (RandDouble() * ((maxXSpeed) - minXSpeed) + minXSpeed);
                m.YSpeed = (RandDouble() * ((maxYSpeed) - minYSpeed) + minYSpeed);
            }

            /* Colours chosen when the flake is created */
            switch(colorType)
            {
                case SfcRange:
                {
                    HSV o1 = GradHsv(outSideColor, RandI() % colorcntOutSide, intervalPosFactor);
                    HSV o2 = GradHsv(outSideColor, RandI() % colorcntOutSide, intervalPosFactor);
                    m.OuterHsv = SetRangeColor(o1, o2);
                    HSV i1 = GradHsv(innerColor, RandI() % colorcntInside, intervalPosFactor);
                    HSV i2 = GradHsv(innerColor, RandI() % colorcntInside, intervalPosFactor);
                    m.InnerHsv = SetRangeColor(i1, i2);
                    break;
                }
                case SfcAlternate:
                    if(snowflakeEffect > 2)
                    {
                        m.OuterHsv = GradHsv(outSideColor, i % colorcntOutSide, intervalPosFactor);
                        m.InnerHsv = GradHsv(innerColor, i % colorcntInside, intervalPosFactor);
                        break;
                    }
                    /* Alternate on non-grid motion behaves as Palette */
                    [[fallthrough]];
                case SfcPalette:
                    m.OuterHsv = GradHsv(outSideColor, RandI() % colorcntOutSide, intervalPosFactor);
                    m.InnerHsv = GradHsv(innerColor, RandI() % colorcntInside, intervalPosFactor);
                    break;
                default:
                    m.InnerHsv = GradHsv(innerColor, RandI() % colorcntInside, intervalPosFactor);
                    break;
            }

            /* Random brightness per flake looks more natural */
            m.OuterHsvBrightness = randomBrightness ? RandDouble() * (1.0 - .20) : 1;
            m.BuildUp   = false;
            m.Direction = RandI(0, 2) == 0;

            if(frame == 0)
            {
                switch(fadeType)
                {
                    case SffNone:
                    case SffOut:
                        m.FadeType = fadeType;
                        break;
                    case SffIn:
                        m.FadeType = SffIn;
                        break;
                    case SffInOut:
                        m.FadeType = RandI(0, 2) == 0 ? SffIn : SffOut;
                        break;
                }
            }

            snowFlakes.push_back(m);
        }

        if(fadeType == SffInOut) fadeSpeed *= 2;
        if(fadeType != SffNone && frame != 0) UpdateSnowFlakes(fadeSpeed, colorcntOutSide, colorcntInside, intervalPosFactor);

        if(snowBuildUp)
        {
            /* Ground snow uses the first outside colour */
            Color col = outSideColor[0].GetColorAt(intervalPosFactor / 100);
            if(level < 1)
            {
                HSV hsv = HSV::FromRGB(col);
                SetV(hsv, hsv.V * level);
                col = hsv.ToRGB();
            }

            for(int x = 0; x < BufferWi; x++)
            {
                for(int y = 0; y < initialBuildUp; y++)
                {
                    frameBuffer.SetPixel(x, y, col);
                }
            }
        }

        /*-------------------------------------------------*\
        | Render all flakes                                 |
        \*-------------------------------------------------*/
        for(size_t fi = 0; fi < snowFlakes.size(); fi++)
        {
            SnowFlake& f = snowFlakes[fi];
            int xOffsetAdj = 0;
            int yOffsetAdj = 0;
            if(movement >= SfmWobble)
            {
                xOffsetAdj = (int)(f.WobbleX * f.Wobble);
                yOffsetAdj = (int)(f.WobbleY * f.Wobble);
            }

            f.DeltaX += f.DeltaXOrig + f.XSpeed;
            f.DeltaY += f.DeltaYOrig + f.YSpeed;

            int snowflakeOverShoot = f.SnowflakeWidth * 2;

            int colorX;
            int colorY;
            if(!f.BuildUp)
            {
                colorX = xOffsetAdj + f.X + (int)f.DeltaX;
                colorY = yOffsetAdj + f.Y + (int)f.DeltaY;

                if(snowflakeEffect != SfeExplode)
                {
                    if(movement >= SfmWobble)
                    {
                        if(colorX < 0) colorX = BufferWi + colorX;
                        if(colorY < 0) colorY = BufferHt + colorY;
                        if(colorX > BufferWi) colorX = colorX - BufferWi;
                        if(colorY > BufferHt) colorY = colorY - BufferHt;
                    }

                    if(snowBuildUp)
                    {
                        /* Does the flake land on one already resting on the ground (3 pixels wide)? */
                        for(size_t oi = 0; oi < snowFlakes.size(); oi++)
                        {
                            const SnowFlake& other = snowFlakes[oi];
                            if(other.BuildUp && colorX >= other.BuildUpX - 1 && colorX <= other.BuildUpX + 1 &&
                               colorY <= other.BuildUpY)
                            {
                                int otherBuildUpY = other.BuildUpY;
                                f.BuildUp  = true;
                                f.BuildUpX = colorX;
                                f.InnerHsv = HSV::FromRGB(innerColor[0].GetColorAt(intervalPosFactor / 100));
                                f.OuterHsv = HSV::FromRGB(outSideColor[0].GetColorAt(intervalPosFactor / 100));
                                f.BuildUpY = f.SnowflakeWidth < 3 ? otherBuildUpY + 1 : otherBuildUpY + 2;

                                increaseFlakeCount++;
                                break;
                            }
                        }
                    }
                }

                if(colorType == SfcRainBow && !f.BuildUp)
                {
                    /* Rainbow uses no user colours */
                    f.OuterHsv.H = (float)((RandI() % 1000) / 1000.0f);
                    f.OuterHsv.S = 1.0;
                    f.OuterHsv.V = 1.0;
                }

                if(colorX >= BufferWi + snowflakeOverShoot || colorY >= BufferHt + snowflakeOverShoot ||
                   colorX <= -snowflakeOverShoot || colorY <= initialBuildUp - snowflakeOverShoot)
                {
                    /* Expire flakes leaving the grid, unless they settle into the build-up */
                    if(snowBuildUp && colorY <= initialBuildUp && !f.BuildUp && snowflakeEffect != SfeExplode)
                    {
                        f.BuildUp  = true;
                        f.BuildUpX = colorX;
                        f.BuildUpY = initialBuildUp + 1;
                        f.InnerHsv = HSV::FromRGB(innerColor[0].GetColorAt(intervalPosFactor / 100));
                        f.OuterHsv = HSV::FromRGB(outSideColor[0].GetColorAt(intervalPosFactor / 100));

                        increaseFlakeCount++;
                    }
                    else
                    {
                        if(!f.BuildUp) f.Expired = true;
                    }
                }
            }
            else
            {
                /* Resting on the ground */
                colorX = f.BuildUpX;
                colorY = f.BuildUpY;
            }

            /* Brightness from time position, random brightness and overall level */
            HSV hsvInner = f.InnerHsv;
            HSV hsvOuter = f.OuterHsv;
            SetV(hsvInner, hsvInner.V * (f.OuterHsvBrightness > -0.5 && f.OuterHsvBrightness < -0.2 &&
                                         f.FadeType == SffIn ? 0 : level));
            Color innerCol = hsvInner.ToRGB();

            switch(f.FadeType)
            {
                case SffIn:
                case SffNone:
                    SetV(hsvOuter, hsvOuter.V * (f.OuterHsvBrightness) * level);
                    break;
                case SffOut:
                    SetV(hsvOuter, hsvOuter.V * (1 - f.OuterHsvBrightness) * level);
                    break;
            }

            Color outerCol = hsvOuter.ToRGB();

            if(initialBuildUp < BufferHt && colorY >= initialBuildUp - snowflakeOverShoot)
            {
                if(f.BuildUp)
                {
                    /* A flat flake on the ground, width based on flake size */
                    for(int y = 0; y <= colorY - initialBuildUp; y++)
                    {
                        for(int x = -y - f.SnowflakeWidth; x <= y + f.SnowflakeWidth; x++)
                        {
                            frameBuffer.SetPixel(colorX + x, colorY - y, outerCol);
                        }
                    }
                }
                else
                {
                    DrawFlake(frameBuffer, f, colorX, colorY, outerCol);
                    frameBuffer.SetPixel(colorX, colorY, innerCol);
                }
            }

            f.XSpeed *= xSpeedRatio;
            f.YSpeed *= ySpeedRatio;
            f.Wobble *= wobbleRatio;

            bool wrapCase =
                ((movement == SfmSpeed || movement == SfmWobble || movement == SfmWobble2 || movement == SfmWrap) && f.Expired) ||
                ((movement == SfmNone || movement == SfmBounce) && snowflakeEffect > 2);

            if(wrapCase)
            {
                if(colorX < 0)        { f.DeltaX = 0; f.X = BufferWi; }
                if(colorY < 0)        { f.DeltaY = 0; f.Y = BufferHt; }
                if(colorX > BufferWi) { f.DeltaX = 0; f.X = 0; }
                if(colorY > BufferHt) { f.DeltaY = 0; f.Y = 0; }
                f.Expired = false;
            }
            else if(movement == SfmBounce)
            {
                if(colorX < 0)
                {
                    f.X = 0;
                    f.DeltaX = 0;
                    f.DeltaXOrig = -f.DeltaXOrig;
                    f.XSpeed = -f.XSpeed;
                }
                if(colorY < 0)
                {
                    f.Y = 0;
                    f.DeltaY = 0;
                    f.DeltaYOrig = -f.DeltaYOrig;
                    f.YSpeed = -f.YSpeed;
                }
                if(colorX >= BufferWi)
                {
                    f.X = BufferWi;
                    f.DeltaX = 0;
                    f.DeltaXOrig = -f.DeltaXOrig;
                    f.XSpeed = -f.XSpeed;
                }
                if(colorY >= BufferHt)
                {
                    f.Y = BufferHt;
                    f.DeltaY = 0;
                    f.DeltaYOrig = -f.DeltaYOrig;
                    f.YSpeed = -f.YSpeed;
                }
                f.Expired = false;
            }
        }

        if(movement == SfmNone)
        {
            /* Remove expired flakes so new ones can be created */
            snowFlakes.erase(std::remove_if(snowFlakes.begin(), snowFlakes.end(),
                                            [](const SnowFlake& s) { return s.Expired; }),
                             snowFlakes.end());
        }
    }

    void UpdateSnowFlakes(double fadeSpeed, int colorcntOutSide, int colorcntInside, double intervalPosFactor)
    {
        int i = 0;
        for(SnowFlake& f : snowFlakes)
        {
            if(f.OuterHsvBrightness + fadeSpeed >= 1)
            {
                if(fadeType == SffInOut) f.FadeType = f.FadeType == SffIn ? SffOut : SffIn;
                f.OuterHsvBrightness = -0.7;
                if(cycleColor && f.FadeType == SffIn)
                {
                    switch(colorType)
                    {
                        case SfcRange:
                        {
                            HSV o1 = GradHsv(outSideColor, RandI() % colorcntOutSide, intervalPosFactor);
                            HSV o2 = GradHsv(outSideColor, RandI() % colorcntOutSide, intervalPosFactor);
                            f.OuterHsv = SetRangeColor(o1, o2);
                            HSV i1 = GradHsv(innerColor, RandI() % colorcntInside, intervalPosFactor);
                            HSV i2 = GradHsv(innerColor, RandI() % colorcntInside, intervalPosFactor);
                            f.InnerHsv = SetRangeColor(i1, i2);
                            break;
                        }
                        case SfcPalette:
                            f.OuterHsv = GradHsv(outSideColor, RandI() % colorcntOutSide, intervalPosFactor);
                            f.InnerHsv = GradHsv(innerColor, RandI() % colorcntInside, intervalPosFactor);
                            break;
                        case SfcAlternate:
                            f.OuterHsv = GradHsv(outSideColor, i % colorcntOutSide, intervalPosFactor);
                            f.InnerHsv = GradHsv(innerColor, i % colorcntInside, intervalPosFactor);
                            break;
                        default:
                            f.InnerHsv = GradHsv(innerColor, RandI() % colorcntInside, intervalPosFactor);
                            break;
                    }
                }

                i++;
            }
            else
            {
                f.OuterHsvBrightness += fadeSpeed;
            }
        }
    }

    static void DrawFlake(PixelFrameBuffer& fb, const SnowFlake& f, int cx, int cy, const Color& c)
    {
        switch(f.Type)
        {
            case SfThree:
                if(f.Direction)
                {
                    fb.SetPixel(cx - 1, cy, c);
                    fb.SetPixel(cx + 1, cy, c);
                }
                else
                {
                    fb.SetPixel(cx, cy - 1, c);
                    fb.SetPixel(cx, cy + 1, c);
                }
                break;
            case SfFive:
                fb.SetPixel(cx - 1, cy, c);
                fb.SetPixel(cx + 1, cy, c);
                fb.SetPixel(cx, cy - 1, c);
                fb.SetPixel(cx, cy + 1, c);
                break;
            case SfNine:
                for(int j = 1; j <= 2; j++)
                {
                    fb.SetPixel(cx - j, cy, c);
                    fb.SetPixel(cx + j, cy, c);
                    fb.SetPixel(cx, cy - j, c);
                    fb.SetPixel(cx, cy + j, c);
                }
                break;
            case SfThirteen:
                fb.SetPixel(cx - 1, cy, c);
                fb.SetPixel(cx + 1, cy, c);
                fb.SetPixel(cx, cy - 1, c);
                fb.SetPixel(cx, cy + 1, c);

                fb.SetPixel(cx - 1, cy + 2, c);
                fb.SetPixel(cx + 1, cy + 2, c);
                fb.SetPixel(cx - 1, cy - 2, c);
                fb.SetPixel(cx + 1, cy - 2, c);
                fb.SetPixel(cx + 2, cy - 1, c);
                fb.SetPixel(cx + 2, cy + 1, c);
                fb.SetPixel(cx - 2, cy - 1, c);
                fb.SetPixel(cx - 2, cy + 1, c);
                break;
            case SfThirteenV2:
                for(int j = 1; j <= 3; j++)
                {
                    fb.SetPixel(cx - j, cy, c);
                    fb.SetPixel(cx + j, cy, c);
                    fb.SetPixel(cx, cy - j, c);
                    fb.SetPixel(cx, cy + j, c);
                }
                break;
            case SfSeventeen:
                for(int j = 1; j <= 3; j++)
                {
                    fb.SetPixel(cx - j, cy, c);
                    fb.SetPixel(cx + j, cy, c);
                    fb.SetPixel(cx, cy - j, c);
                    fb.SetPixel(cx, cy + j, c);
                }
                fb.SetPixel(cx - 1, cy - 1, c);
                fb.SetPixel(cx + 1, cy + 1, c);
                fb.SetPixel(cx - 1, cy + 1, c);
                fb.SetPixel(cx + 1, cy - 1, c);
                break;
            case SfTwentyNine:
                for(int j = -1; j < 2; j++)
                {
                    for(int jj = -2; jj < 3; jj++)
                    {
                        fb.SetPixel(cx + j, cy + jj, c);
                    }
                }
                fb.SetPixel(cx - 2, cy + 1, c);
                fb.SetPixel(cx - 2, cy, c);
                fb.SetPixel(cx - 2, cy - 1, c);
                fb.SetPixel(cx + 2, cy + 1, c);
                fb.SetPixel(cx + 2, cy, c);
                fb.SetPixel(cx + 2, cy - 1, c);

                fb.SetPixel(cx - 3, cy, c);
                fb.SetPixel(cx - 4, cy, c);
                fb.SetPixel(cx + 3, cy, c);
                fb.SetPixel(cx + 4, cy, c);

                fb.SetPixel(cx, cy - 3, c);
                fb.SetPixel(cx, cy - 4, c);
                fb.SetPixel(cx, cy + 3, c);
                fb.SetPixel(cx, cy + 4, c);
                break;
            case SfFortyFive:
            {
                int ii = 4;
                for(int j = -4; j < 5; j++)
                {
                    fb.SetPixel(cx + j, cy + ii, c);
                    ii--;
                }
                for(int j = -4; j < 5; j++)
                {
                    fb.SetPixel(cx + j, cy + j, c);
                }
                fb.SetPixel(cx - 2, cy + 3, c);
                fb.SetPixel(cx - 3, cy + 2, c);
                fb.SetPixel(cx - 3, cy - 2, c);
                fb.SetPixel(cx - 2, cy - 3, c);
                fb.SetPixel(cx + 2, cy + 3, c);
                fb.SetPixel(cx + 2, cy - 3, c);
                fb.SetPixel(cx + 3, cy + 2, c);
                fb.SetPixel(cx + 3, cy - 2, c);
                for(int j = -5; j < 6; j++)
                {
                    fb.SetPixel(cx, cy + j, c);
                }
                for(int j = -5; j < 6; j++)
                {
                    fb.SetPixel(cx + j, cy, c);
                }
                break;
            }
            default:
                /* Random (picked by the random selector) and 1 Point draw only the centre */
                break;
        }
    }
};

SEQ_REGISTER_EFFECT(FxSnowflakes, "Snowflakes", "Snowflakes", "Pixel Lighting", 220, 235, 255,
                    "Applies a Snowflakes effect to pixel elements.")

}
