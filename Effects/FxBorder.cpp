/*---------------------------------------------------------*\
| FxBorder.cpp                                              |
|                                                           |
|   Border: a simple, advanced (independent sides, size and |
|   offset curves) or marquee (moving colour bands) border  |
|   around the element.                                     |
|                                                           |
|   Ported from Vixen 3 Border module (Copyright Vixen      |
|   Team, BSD-style licence; see THIRD_PARTY_NOTICES.md).   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace Seq
{

namespace
{

enum BdMode         { BmSimple = 0, BmAdvanced, BmMarquee };
enum BdType         { BtSingle = 0, BtIndependent };
enum BdGradientMode { GmOverTime = 0, GmAcrossElement, GmVerticalAcrossElement, GmDiagonalBottomTopElement, GmDiagonalTopBottomElement };
enum BdRenderLevel  { RlLevel0 = 0, RlLevel1, RlLevel2 };

inline Curve Flat(double v)
{
    return Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{v, v});
}

/* Vixen GetColorIntensity: dims through HSV when below full */
inline Color ColorIntensity(double intensity, Color color)
{
    if(intensity < 1)
    {
        HSV hsv = HSV::FromRGB(color);
        hsv.V = HSV::Clamp(hsv.V * intensity, 0, 1);
        color = hsv.ToRGB();
    }
    return color;
}

}

class FxBorder : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        auto isSimple   = [](const PropertyBag& b) { return b.I("BorderMode") == BmSimple; };
        auto isAdvanced = [](const PropertyBag& b) { return b.I("BorderMode") == BmAdvanced; };
        auto isMarquee  = [](const PropertyBag& b) { return b.I("BorderMode") == BmMarquee; };
        auto notMarquee = [](const PropertyBag& b) { return b.I("BorderMode") != BmMarquee; };
        auto offsetVis  = [](const PropertyBag& b) { return b.I("BorderMode") != BmSimple; };

        PropDesc& rsf = s.Int("RenderScaleFactor", "Render Scale Factor", "Setup", 4, 1, 10);
        rsf.description = "Controls the fidelity of the location based marquee rendering.";
        rsf.visible = [](const PropertyBag& b)
        {
            return b.I("BorderMode") == BmMarquee && b.Has("TargetPositioning") && b.I("TargetPositioning") == 1;
        };

        /*-------------------------------------------------*\
        | Config                                            |
        \*-------------------------------------------------*/
        s.Enum("BorderMode", "Border Mode", "Configuration", BmSimple, {"Simple", "Advanced", "Marquee"}).description =
            "Selects Simple, Advanced or Marquee border control.";

        PropDesc& bt = s.Enum("BorderType", "Border Type", "Configuration", BtSingle, {"Single", "Independent"});
        bt.description = "Enables single or independent border width control.";
        bt.visible = isAdvanced;

        PropDesc& rl = s.Enum("RenderLevel", "Render Level", "Configuration", RlLevel0, {"Level 0", "Level 1", "Level 2"});
        rl.description = "Controls how the marquee is rendered (Level 0: matrix, Level 1: zig-zag strand, Level 2: typewriter strand).";
        rl.visible = isMarquee;

        PropDesc& th = s.Int("Thickness", "Thickness", "Configuration", 1, 1, 100);
        th.description = "Controls the width of the marquee border as a percentage of the display element.";
        th.visible = [](const PropertyBag& b) { return b.I("BorderMode") == BmMarquee && b.I("RenderLevel") == RlLevel0; };

        PropDesc& st = s.Int("Stagger", "Stagger", "Configuration", 0, 0, 100);
        st.description = "Controls the offset between each band of pixels in the marquee border as a percentage of the display element.";
        st.visible = [](const PropertyBag& b)
        {
            return b.I("BorderMode") == BmMarquee && b.I("RenderLevel") == RlLevel0 && b.I("Thickness") > 1;
        };

        PropDesc& bl = s.Int("BandLength", "Band Length", "Configuration", 3, 1, 100);
        bl.description = "Controls the size of the marquee colour bands as a percentage of the display element.";
        bl.visible = isMarquee;

        PropDesc& sl = s.Int("SkipLength", "Skip Length", "Configuration", 0, 0, 100);
        sl.description = "Controls the size of the blank area between marquee colour bands as a percentage of the display element.";
        sl.visible = isMarquee;

        PropDesc& sp = s.CurveP("Speed", "Speed", "Configuration", Flat(10.0));
        sp.description = "Controls how fast the marquee colour bands move.";
        sp.curveIsSpeed = true;
        sp.visible = isMarquee;

        PropDesc& rv = s.Bool("Reverse", "Reverse", "Configuration", false);
        rv.description = "Toggles the direction of the marquee movement.";
        rv.visible = isMarquee;

        PropDesc& xs = s.Int("XScale", "X-Size", "Configuration", 100, 0, 100);
        xs.description = "Determines the size of the marquee along the x-axis.";
        xs.visible = isMarquee;

        PropDesc& ysz = s.Int("YScale", "Y-Size", "Configuration", 100, 0, 100);
        ysz.description = "Determines the size of the marquee along the y-axis.";
        ysz.visible = isMarquee;

        /*-------------------------------------------------*\
        | Border                                            |
        \*-------------------------------------------------*/
        PropDesc& sbw = s.Int("SimpleBorderWidth", "Width", "Border", 1, 1, 100);
        sbw.description = "Adjusts the border width.";
        sbw.visible = isSimple;

        PropDesc& tc = s.CurveP("ThicknessCurve", "Thickness", "Border", Flat(20.0));
        tc.description = "Adjusts the thickness of the border.";
        tc.visible = [](const PropertyBag& b) { return b.I("BorderMode") == BmAdvanced && b.I("BorderType") == BtSingle; };

        auto indepVis = [](const PropertyBag& b) { return b.I("BorderMode") == BmAdvanced && b.I("BorderType") != BtSingle; };

        PropDesc& ttc = s.CurveP("TopThicknessCurve", "Top Width", "Border", Flat(10.0));
        ttc.description = "Adjusts the top border width.";
        ttc.visible = indepVis;

        PropDesc& btc = s.CurveP("BottomThicknessCurve", "Bottom Width", "Border", Flat(10.0));
        btc.description = "Adjusts the bottom border width.";
        btc.visible = indepVis;

        PropDesc& ltc = s.CurveP("LeftThicknessCurve", "Left Width", "Border", Flat(10.0));
        ltc.description = "Adjusts the left border width.";
        ltc.visible = indepVis;

        PropDesc& rtc = s.CurveP("RightThicknessCurve", "Right Width", "Border", Flat(10.0));
        rtc.description = "Adjusts the right border width.";
        rtc.visible = indepVis;

        PropDesc& bsc = s.CurveP("BorderSizeCurve", "Width", "Border", Flat(100.0));
        bsc.description = "Adjusts the border width.";
        bsc.visible = isAdvanced;

        PropDesc& bhc = s.CurveP("BorderHeightCurve", "Height", "Border", Flat(100.0));
        bhc.description = "Adjusts the border height.";
        bhc.visible = isAdvanced;

        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        PropDesc& xo = s.CurveP("XOffsetCurve", "X Offset", "Movement", Flat(50.0));
        xo.description = "Can help to adjust the position of the effect. May not work in all cases.";
        xo.visible = offsetVis;

        PropDesc& yo = s.CurveP("YOffsetCurve", "Y Offset", "Movement", Flat(50.0));
        yo.description = "Can help to adjust the position of the effect. May not work in all cases.";
        yo.visible = offsetVis;

        PropDesc& wx = s.Bool("WrapX", "Wrap X Axis", "Movement", false);
        wx.description = "Allows the marquee to wrap around the display element in the x axis.";
        wx.visible = isMarquee;

        PropDesc& wy = s.Bool("WrapY", "Wrap Y Axis", "Movement", false);
        wy.description = "Allows the marquee to wrap around the display element in the y axis.";
        wy.visible = isMarquee;

        /*-------------------------------------------------*\
        | Color                                             |
        \*-------------------------------------------------*/
        PropDesc& gm = s.Enum("GradientMode", "Gradient Mode", "Color", GmOverTime,
                              {"Over Time", "Across Element", "Vertical Across Element",
                               "Diagonal Bottom-Top Element", "Diagonal Top-Bottom Element"});
        gm.description = "Controls how the gradient is applied to the effect.";
        gm.visible = notMarquee;

        ColorGradient def({ColorPoint{Colors::Red, 0.0, 0.5}, ColorPoint{Colors::Lime, 1.0, 0.5}});
        PropDesc& cg = s.Gradient("Color", "Color Gradient", "Color", def);
        cg.description = "Controls the colour of the effect.";
        cg.visible = notMarquee;

        PropDesc& cl = s.GradientList("Colors", "Color Gradients", "Color",
                                      {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::White)});
        cl.description = "Controls the colours that make up the bands of the marquee.";
        cl.visible = isMarquee;

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("LevelCurve", "Brightness", "Brightness", Flat(100.0)).description =
            "Controls the brightness of the effect.";
    }

protected:
    /*-----------------------------------------------------*\
    | Properties                                            |
    \*-----------------------------------------------------*/
    int     borderMode = 0;
    int     borderType = 0;
    int     gradientMode = 0;
    int     simpleBorderWidth = 1;
    int     renderLevel = 0;
    int     thicknessProp = 1;
    int     staggerProp = 0;
    int     bandLengthProp = 3;
    int     skipLengthProp = 0;
    int     xScaleProp = 100;
    int     yScaleProp = 100;
    bool    reverseProp = false;
    bool    wrapXProp = false;
    bool    wrapYProp = false;
    int     renderScaleFactorProp = 4;
    const ColorGradient* gradient = nullptr;
    std::vector<ColorGradient> colors;
    const Curve* levelCurve = nullptr;
    const Curve* thicknessCurve = nullptr;
    const Curve* topThicknessCurve = nullptr;
    const Curve* bottomThicknessCurve = nullptr;
    const Curve* leftThicknessCurve = nullptr;
    const Curve* rightThicknessCurve = nullptr;
    const Curve* borderSizeCurve = nullptr;
    const Curve* borderHeightCurve = nullptr;
    const Curve* xOffsetCurve = nullptr;
    const Curve* yOffsetCurve = nullptr;
    const Curve* speedCurve = nullptr;

    /*-----------------------------------------------------*\
    | Render state                                          |
    \*-----------------------------------------------------*/
    double  minBufferSize = 0;
    int     maxBufferSize = 0;
    int     bufferHtV = 0;          /* Vixen _bufferHt */
    int     bufferWiV = 0;          /* Vixen _bufferWi */
    int     renderScaleFactor = 4;
    double  positionOfMarquee = 0;

    bool    IsLocations() const { return Positioning == TargetPositioning::Locations; }

    void SetupRender() override
    {
        borderMode            = P->I("BorderMode");
        borderType            = P->I("BorderType");
        gradientMode          = P->I("GradientMode");
        simpleBorderWidth     = P->I("SimpleBorderWidth");
        renderLevel           = P->I("RenderLevel");
        thicknessProp         = P->I("Thickness");
        staggerProp           = P->I("Stagger");
        bandLengthProp        = P->I("BandLength");
        skipLengthProp        = P->I("SkipLength");
        xScaleProp            = P->I("XScale");
        yScaleProp            = P->I("YScale");
        reverseProp           = P->B("Reverse");
        wrapXProp             = P->B("WrapX");
        wrapYProp             = P->B("WrapY");
        renderScaleFactorProp = std::max(1, P->I("RenderScaleFactor"));
        gradient              = &P->G("Color");
        colors                = P->GL("Colors");
        levelCurve            = &P->Cv("LevelCurve");
        thicknessCurve        = &P->Cv("ThicknessCurve");
        topThicknessCurve     = &P->Cv("TopThicknessCurve");
        bottomThicknessCurve  = &P->Cv("BottomThicknessCurve");
        leftThicknessCurve    = &P->Cv("LeftThicknessCurve");
        rightThicknessCurve   = &P->Cv("RightThicknessCurve");
        borderSizeCurve       = &P->Cv("BorderSizeCurve");
        borderHeightCurve     = &P->Cv("BorderHeightCurve");
        xOffsetCurve          = &P->Cv("XOffsetCurve");
        yOffsetCurve          = &P->Cv("YOffsetCurve");
        speedCurve            = &P->Cv("Speed");

        maxBufferSize     = std::max(BufferHt, BufferWi);
        minBufferSize     = std::min(BufferHt, BufferWi);
        positionOfMarquee = 0;

        if(IsLocations())
        {
            /* Virtual frame buffer for the marquee, reduced by the render scale factor */
            renderScaleFactor = renderScaleFactorProp;
            bufferWiV = BufferWi / renderScaleFactor;
            bufferHtV = BufferHt / renderScaleFactor;
            if(BufferHt % renderScaleFactor != 0) bufferHtV++;
            if(BufferWi % renderScaleFactor != 0) bufferWiV++;
        }
        else
        {
            bufferWiV = BufferWi;
            bufferHtV = BufferHt;
        }
    }

    void RenderEffect(int effectFrame, PixelFrameBuffer& frameBuffer) override
    {
        if(borderMode == BmSimple || borderMode == BmAdvanced)
        {
            RenderSimpleOrAdvanced(effectFrame, frameBuffer);
        }
        else if(IsLocations())
        {
            RenderMarqueeByLocation(effectFrame, frameBuffer);
        }
        else
        {
            RenderMarqueeStrings(effectFrame, frameBuffer);
        }
    }

    /* Vixen RenderEffect for Marquee (string mode) */
    void RenderMarqueeStrings(int effectFrame, PixelFrameBuffer& frameBuffer)
    {
        if(renderLevel == RlLevel0)
        {
            RenderEffectMarquee(effectFrame, frameBuffer, bufferWiV, bufferHtV);
        }
        else
        {
            RenderEffectMarqueeSingleString(effectFrame, frameBuffer);
        }
    }

    /*-----------------------------------------------------*\
    | Simple / Advanced                                     |
    \*-----------------------------------------------------*/
    double CalculateBorderSize(double ipf) const      { return ScaleCurveToValue(borderSizeCurve->GetValue(ipf), 0, BufferWi); }
    double CalculateBorderThickness(double ipf) const { return ScaleCurveToValue(thicknessCurve->GetValue(ipf), minBufferSize, 2); }
    double CalculateBorderHeight(double ipf) const    { return ScaleCurveToValue(borderHeightCurve->GetValue(ipf), 0, BufferHt); }
    int    CalculateXOffset(double ipf) const         { return (int)BankersRound(ScaleCurveToValue(xOffsetCurve->GetValue(ipf), 100, -100)); }
    int    CalculateYOffset(double ipf) const         { return (int)BankersRound(ScaleCurveToValue(yOffsetCurve->GetValue(ipf), 100, -100)); }

    void RenderSimpleOrAdvanced(int effectFrame, PixelFrameBuffer& frameBuffer)
    {
        bool   byLocation = IsLocations();
        double intervalPos = GetEffectTimeIntervalPosition(effectFrame);
        double intervalPosFactor = intervalPos * 100;
        int    bufferWi = BufferWi;
        int    bufferHt = BufferHt;

        /*-------------------------------------------------*\
        | Vixen's location renderer reads the level curve   |
        | at intervalPos (0..1) without dividing by 100 and |
        | truncates the side widths; the string renderer    |
        | divides and rounds. Both are kept for parity.     |
        \*-------------------------------------------------*/
        double level;
        int    topThickness, bottomThickness, leftThickness, rightThickness;
        if(byLocation)
        {
            level           = levelCurve->GetValue(intervalPos);
            topThickness    = (int)(topThicknessCurve->GetValue(intervalPosFactor) * bufferHt / 100);
            bottomThickness = (int)(bottomThicknessCurve->GetValue(intervalPosFactor) * bufferHt / 100);
            leftThickness   = (int)(leftThicknessCurve->GetValue(intervalPosFactor) * bufferWi / 100);
            rightThickness  = (int)(rightThicknessCurve->GetValue(intervalPosFactor) * bufferWi / 100);
        }
        else
        {
            level           = levelCurve->GetValue(intervalPosFactor) / 100;
            topThickness    = (int)BankersRound(topThicknessCurve->GetValue(intervalPosFactor) * bufferHt / 100);
            bottomThickness = (int)BankersRound(bottomThicknessCurve->GetValue(intervalPosFactor) * bufferHt / 100);
            leftThickness   = (int)BankersRound(leftThicknessCurve->GetValue(intervalPosFactor) * bufferWi / 100);
            rightThickness  = (int)BankersRound(rightThicknessCurve->GetValue(intervalPosFactor) * bufferWi / 100);
        }
        int thickness    = (int)BankersRound(CalculateBorderThickness(intervalPosFactor) / 2);
        int borderHeight = (int)CalculateBorderHeight(intervalPosFactor) / 2;
        int borderWidth  = (int)(CalculateBorderSize(intervalPosFactor) / 2);
        int xOffsetAdj   = CalculateXOffset(intervalPosFactor) * (bufferWi - borderWidth) / 100;
        int yOffsetAdj   = CalculateYOffset(intervalPosFactor) * (bufferHt - borderHeight) / 100;
        Color color      = gradient->GetColorAt(intervalPos);

        if(borderMode == BmSimple)
        {
            thickness    = simpleBorderWidth;
            borderWidth  = 0;
            borderHeight = 0;
            if(byLocation)
            {
                xOffsetAdj = 0;
                yOffsetAdj = 0;
            }
        }
        else if(borderType == BtSingle)
        {
            rightThickness  = thickness;
            topThickness    = thickness;
            leftThickness   = thickness;
            bottomThickness = thickness;
        }

        /*-------------------------------------------------*\
        | The framework's location buffer is already        |
        | flipped and offset the way Vixen's CalculatePixel |
        | does it, so both modes work in buffer space.      |
        \*-------------------------------------------------*/
        for(int x = 0; x < bufferWi; x++)
        {
            for(int y = 0; y < bufferHt; y++)
            {
                CalculatePixel(x, y, frameBuffer, thickness, topThickness, bottomThickness, leftThickness, rightThickness,
                               level, borderWidth, borderHeight, color, xOffsetAdj, yOffsetAdj, bufferHt, bufferWi);
            }
        }
    }

    void CalculatePixel(int x, int y, PixelFrameBuffer& frameBuffer, int thickness, int topThickness, int bottomThickness,
                        int leftThickness, int rightThickness, double level, int borderWidth, int borderHeight, Color color,
                        int xOffsetAdj, int yOffsetAdj, int bufferHt, int bufferWi)
    {
        int yCoord = y;
        int xCoord = x;

        x -= xOffsetAdj;
        y -= yOffsetAdj;

        if(borderType == BtSingle || borderMode == BmSimple)
        {
            /* Single border control */
            if((y < borderHeight + thickness || y >= bufferHt - borderHeight - thickness ||
                x < borderWidth + thickness || x >= bufferWi - borderWidth - thickness) &&
               x >= borderWidth && y < bufferHt - borderHeight && y >= borderHeight && x < bufferWi - borderWidth)
            {
                frameBuffer.SetPixel(xCoord, yCoord, GetColor(x, y, color, level, bufferHt, bufferWi));
            }
        }
        else
        {
            /* Independent borders */
            if((y < borderHeight + bottomThickness || y >= bufferHt - borderHeight - topThickness ||
                x < borderWidth + leftThickness || x >= bufferWi - borderWidth - rightThickness) &&
               x >= borderWidth && y < bufferHt - borderHeight && y >= borderHeight && x < bufferWi - borderWidth)
            {
                frameBuffer.SetPixel(xCoord, yCoord, GetColor(x, y, color, level, bufferHt, bufferWi));
            }
        }
    }

    Color GetColor(int x, int y, Color color, double level, int bufferHt, int bufferWi) const
    {
        switch(gradientMode)
        {
            case GmAcrossElement:
                color = gradient->GetColorAt(100 / (double)bufferWi * x / 100);
                break;
            case GmVerticalAcrossElement:
                color = gradient->GetColorAt(100 / (double)bufferHt * (bufferHt - y) / 100);
                break;
            case GmDiagonalTopBottomElement:
                color = gradient->GetColorAt((100 / (double)bufferHt * (bufferHt - y) + 100 / (double)bufferWi * x) / 200);
                break;
            case GmDiagonalBottomTopElement:
                color = gradient->GetColorAt((100 / (double)bufferHt * y + 100 / (double)bufferWi * x) / 200);
                break;
            default:
                break;
        }
        if(level < 1)
        {
            HSV hsv = HSV::FromRGB(color);
            hsv.V = HSV::Clamp(hsv.V * level, 0, 1);
            color = hsv.ToRGB();
        }
        return color;
    }

    /*-----------------------------------------------------*\
    | Marquee                                               |
    \*-----------------------------------------------------*/
    int GetMarqueeBandLength() const
    {
        int bandSize = (int)((maxBufferSize * bandLengthProp) / 100.0);
        return bandSize == 0 ? 1 : bandSize;
    }

    int GetMarqueeSkipLength() const { return (int)(maxBufferSize * skipLengthProp / 100.0); }

    int GetMarqueeThickness() const
    {
        int thickness = (int)(maxBufferSize * thicknessProp / 100.0);
        return thickness == 0 ? 1 : thickness;
    }

    int GetMarqueeStagger() const { return (int)(maxBufferSize * staggerProp / 100.0); }

    double GetMarqueeSpeed(double ipf) const
    {
        /* Keeps the movement speed constant across update intervals */
        return ScaleCurveToValue(speedCurve->GetValue(ipf), 25.0, 0) * FrameTime / 50.0;
    }

    /* Vixen RenderEffectMarqueeByLocation for one frame */
    void RenderMarqueeByLocation(int frameNum, PixelFrameBuffer& frameBuffer)
    {
        PixelFrameBuffer virtualFrameBuffer(bufferWiV, bufferHtV);
        RenderMarqueeStrings(frameNum, virtualFrameBuffer);

        for(int x = 0; x < BufferWi; x++)
        {
            for(int y = 0; y < BufferHt; y++)
            {
                frameBuffer.SetPixel(x, y, virtualFrameBuffer.GetColorAt(x / renderScaleFactor, y / renderScaleFactor));
            }
        }
    }

    void RenderEffectMarqueeSingleString(int effectFrame, PixelFrameBuffer& frameBuffer)
    {
        int bufferWi = (int)BankersRound(bufferWiV * xScaleProp / 100.0);
        int bufferHt = (int)BankersRound(bufferHtV * yScaleProp / 100.0);

        /* One long strand, one pixel high */
        int length = bufferWi * bufferHt;
        PixelFrameBuffer single(length, 1);

        RenderEffectMarquee(effectFrame, single, length, 1);

        double intervalPosFactor = GetEffectTimeIntervalPosition(effectFrame) * 100;
        int xOffsetAdj = CalculateXOffset(intervalPosFactor) * bufferWiV / 100;
        int yOffsetAdj = CalculateYOffset(intervalPosFactor) * bufferHtV / 100;

        int index = 0;
        if(renderLevel == RlLevel1)
        {
            /* Zig-zag: even rows left to right, odd rows right to left */
            for(int y = 0; y < bufferHt; y++)
            {
                for(int x = 0; x < bufferWi; x++)
                {
                    if(y % 2 == 0)
                        ProcessPixel(frameBuffer, x + xOffsetAdj, y + yOffsetAdj, single.GetColorAt(index, 0), wrapXProp, wrapYProp);
                    else
                        ProcessPixel(frameBuffer, bufferWi - x - 1 + xOffsetAdj, y + yOffsetAdj, single.GetColorAt(index, 0), wrapXProp, wrapYProp);
                    index++;
                }
            }
        }
        else
        {
            /* Typewriter: each column restarts at the bottom */
            for(int x = 0; x < bufferWi; x++)
            {
                for(int y = 0; y < bufferHt; y++)
                {
                    ProcessPixel(frameBuffer, x + xOffsetAdj, y + yOffsetAdj, single.GetColorAt(index, 0), wrapXProp, wrapYProp);
                    index++;
                }
            }
        }
    }

    void RenderEffectMarquee(int effectFrame, PixelFrameBuffer& frameBuffer, int bufferWi, int bufferHt)
    {
        double intervalPos = GetEffectTimeIntervalPosition(effectFrame);
        double intervalPosFactor = intervalPos * 100;

        /* Vixen reads the level at intervalPos (0..1) here; kept for parity */
        double intensity = levelCurve->GetValue(intervalPos) / 100;

        int    bandSize  = GetMarqueeBandLength();
        int    skipSize  = GetMarqueeSkipLength();
        int    thickness = GetMarqueeThickness();
        int    stagger   = GetMarqueeStagger();
        double mSpeed    = GetMarqueeSpeed(intervalPosFactor);

        int mStart = 0;

        int x_scale = xScaleProp;
        int y_scale = yScaleProp;

        int xc_adj = (int)BankersRound(ScaleCurveToValue(xOffsetCurve->GetValue(intervalPosFactor), 100, -100));
        int yc_adj = (int)BankersRound(ScaleCurveToValue(yOffsetCurve->GetValue(intervalPosFactor), 100, -100));

        bool reverse_dir = reverseProp;
        bool wrap_x = wrapXProp;
        bool wrap_y = wrapYProp;

        if(renderLevel != RlLevel0)
        {
            xc_adj  = 0;
            yc_adj  = 0;
            x_scale = 100;
            y_scale = 100;
            wrap_x  = false;
            wrap_y  = false;
        }

        int colorcnt    = (int)colors.size();
        int color_size  = bandSize + skipSize;
        int repeat_size = color_size * colorcnt;

        positionOfMarquee += mSpeed;
        int x = (int)(positionOfMarquee / 5);

        if(colorcnt == 0 || repeat_size <= 0) return;

        int corner_x1 = 0;
        int corner_y1 = 0;
        int corner_x2 = (int)BankersRound(bufferWi * x_scale / 100.0 - 1.0);
        int corner_y2 = (int)BankersRound(bufferHt * y_scale / 100.0 - 1.0);
        int sign = reverse_dir ? -1 : 1;

        int xoffset_adj = (int)((xc_adj * bufferWi) / 100.0);
        int yoffset_adj = (int)((yc_adj * bufferHt) / 100.0);

        auto bandColor = [&](int current_pos, int current_color) -> Color
        {
            if(current_pos < bandSize)
            {
                return ColorIntensity(intensity, colors[(size_t)current_color].GetColorAt(intervalPos));
            }
            return Colors::Transparent;
        };

        for(int thick = 0; thick < thickness; thick++)
        {
            int current_color = ((x + mStart) % repeat_size) / color_size;
            int current_pos   = (((x + mStart) % repeat_size) % color_size);
            if(sign < 0)
            {
                current_color = colorcnt - current_color - 1;
            }

            if(corner_y2 != corner_y1)
            {
                UpdateMarqueeColor(current_pos, current_color, colorcnt, color_size, thick * (stagger + 1) * sign);
                for(int x_pos = corner_x1; x_pos <= corner_x2; x_pos++)
                {
                    ProcessPixel(frameBuffer, x_pos + xoffset_adj, corner_y2 + yoffset_adj, bandColor(current_pos, current_color), wrap_x, wrap_y);
                    UpdateMarqueeColor(current_pos, current_color, colorcnt, color_size, 1 * sign);
                }
                UpdateMarqueeColor(current_pos, current_color, colorcnt, color_size, thick * 2 * sign);
                for(int y_pos = corner_y2; y_pos >= corner_y1; y_pos--)
                {
                    ProcessPixel(frameBuffer, corner_x2 + xoffset_adj, y_pos + yoffset_adj, bandColor(current_pos, current_color), wrap_x, wrap_y);
                    UpdateMarqueeColor(current_pos, current_color, colorcnt, color_size, 1 * sign);
                }
            }
            UpdateMarqueeColor(current_pos, current_color, colorcnt, color_size, thick * 2 * sign);
            for(int x_pos = corner_x2; x_pos >= corner_x1; x_pos--)
            {
                ProcessPixel(frameBuffer, x_pos + xoffset_adj, corner_y1 + yoffset_adj, bandColor(current_pos, current_color), wrap_x, wrap_y);
                UpdateMarqueeColor(current_pos, current_color, colorcnt, color_size, 1 * sign);
            }

            if(corner_y2 != corner_y1)
            {
                UpdateMarqueeColor(current_pos, current_color, colorcnt, color_size, thick * 2 * sign);
                for(int y_pos = corner_y1; y_pos <= corner_y2 - 1; y_pos++)
                {
                    ProcessPixel(frameBuffer, corner_x1 + xoffset_adj, y_pos + yoffset_adj, bandColor(current_pos, current_color), wrap_x, wrap_y);
                    UpdateMarqueeColor(current_pos, current_color, colorcnt, color_size, 1 * sign);
                }
            }

            corner_x1++;
            corner_y1++;
            corner_x2--;
            corner_y2--;
        }
    }

    static void UpdateMarqueeColor(int& position, int& band_color, int colorcnt, int color_size, int shift)
    {
        if(shift == 0) return;
        if(shift > 0)
        {
            for(int index = 0; index < shift; index++)
            {
                position++;
                if(position >= color_size)
                {
                    band_color++;
                    band_color %= colorcnt;
                    position = 0;
                }
            }
        }
        else
        {
            for(int index = 0; index > shift; index--)
            {
                position--;
                if(position < 0)
                {
                    band_color++;
                    band_color %= colorcnt;
                    position = color_size - 1;
                }
            }
        }
    }

    void ProcessPixel(PixelFrameBuffer& buffer, int x_pos, int y_pos, const Color& color, bool wrap_x, bool wrap_y) const
    {
        int x_value = x_pos;
        if(wrap_x && BufferWi > 0)
        {
            x_value %= BufferWi;
            x_value = (x_value >= 0) ? x_value : (BufferWi + x_value);
        }
        int y_value = y_pos;
        if(wrap_y && BufferHt > 0)
        {
            y_value %= BufferHt;
            y_value = (y_value >= 0) ? y_value : (BufferHt + y_value);
        }
        buffer.SetPixel(x_value, y_value, color);
    }
};

SEQ_REGISTER_EFFECT(FxBorder, "Border", "Border", "Pixel Lighting", 255, 120, 60,
                    "Applies a Border effect to pixel elements.")

}
