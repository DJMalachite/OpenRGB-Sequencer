/*---------------------------------------------------------*\
| Bars                                                      |
|   Ported from Vixen 3 VixenModules.Effect.Bars            |
|   (Bars.cs, BarsData.cs, BarDirection.cs, BarType.cs,     |
|   MovementType.cs). Flat and zig zag bars, string and     |
|   location rendering, rotation, highlight and 3D.         |
|                                                           |
|   Vixen 3 is Copyright Vixen Team, BSD-style licence;     |
|   see THIRD_PARTY_NOTICES.md.                             |
\*---------------------------------------------------------*/

#include "EffectBase.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <utility>
#include <vector>

namespace Seq
{

namespace
{

enum BarDirection
{
    BD_Up = 0,
    BD_Down,
    BD_Expand,
    BD_Compress,
    BD_Left,
    BD_Right,
    BD_HExpand,
    BD_HCompress,
    BD_AlternateUp,
    BD_AlternateDown,
    BD_AlternateLeft,
    BD_AlternateRight
};

enum BarsMovementType
{
    BM_Iterations = 0,
    BM_Speed      = 1
};

enum BarType
{
    BT_Flat   = 0,
    BT_ZigZag = 1
};

/*---------------------------------------------------------*\
| Vixen compares against Color.Transparent; ARGB compare    |
\*---------------------------------------------------------*/
inline bool IsTransparentColor(const Color& c)
{
    return c == Colors::Transparent;
}

/*---------------------------------------------------------*\
| Exact port of Common.Controls.ColorManagement.ColorModels |
| HSV as used by this effect: H, S and V clamp to 0..1 and   |
| ToRGB truncates, so values match Vixen bit for bit.       |
\*---------------------------------------------------------*/
struct VixenHSV
{
    double H = 0;
    double S = 0;
    double V = 0;

    VixenHSV() = default;
    VixenHSV(double h, double s, double v) : H(Clamp(h)), S(Clamp(s)), V(Clamp(v)) {}

    static double Clamp(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

    static VixenHSV FromRGB(const Color& c)
    {
        double r = c.r, g = c.g, b = c.b;
        double k = 0.0;
        if(g < b)
        {
            std::swap(g, b);
            k = -1.0;
        }
        double minGb = b;
        if(r < g)
        {
            std::swap(r, g);
            k = -.3333333333333 - k;
            minGb = std::min(g, b);
        }
        double chroma = r - minGb;
        VixenHSV hsv;
        hsv.V = r / 255.0;
        hsv.H = std::fabs(k + (g - b) / (6.0 * chroma + 1e-20));
        hsv.S = chroma / (r + 1e-20);
        return hsv;
    }

    Color ToRGB() const
    {
        double hue = Clamp(H), saturation = Clamp(S), value = Clamp(V);
        if(saturation == 0.0)
        {
            int c = (int)(value * 255);
            return Color::FromArgb(255, c, c, c);
        }
        double h = hue * 6.0;
        if(h == 6.0) h = 0.0;
        int    i = (int)std::floor(h);
        double var1 = value * (1.0 - saturation);
        double r, g, b;
        switch(i)
        {
            case 0:  r = value; g = value * (1.0 - saturation * (1.0 - (h - i))); b = var1; break;
            case 1:  r = value * (1.0 - saturation * (h - i)); g = value; b = var1; break;
            case 2:  r = var1; g = value; b = value * (1.0 - saturation * (1.0 - (h - i))); break;
            case 3:  r = var1; g = value * (1.0 - saturation * (h - i)); b = value; break;
            case 4:  r = value * (1.0 - saturation * (1.0 - (h - i))); g = var1; b = value; break;
            default: r = value; g = var1; b = value * (1.0 - saturation * (h - i)); break;
        }
        return Color::FromArgb(255, (int)(r * 255.0f), (int)(g * 255.0f), (int)(b * 255.0f));
    }
};

/* A location-mode node: buffer cell plus original layout coordinate */
struct BarsLocation
{
    int bx;
    int by;
    int locX;
    int locY;
};

}

class FxBars : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        PropDesc& bt = s.Enum("BarType", "Bar Type", "Configuration", BT_Flat, {"Flat", "Zig Zag"});
        bt.description = "Selects either a flat or an angled zig zag styled bar.";
        /* Bars.BarType setter: zig zag forces Speed motion and a slower speed */
        bt.onChanged = [](PropertyBag& b, const PropValue&)
        {
            if(b.I("BarType") == BT_ZigZag)
            {
                b.Set("MovementType", (int)BM_Speed);
                b.Set("SpeedCurve", Curve({0.0, 100.0}, {10.0, 10.0}));
            }
            else
            {
                b.Set("MovementType", (int)BM_Iterations);
                b.Set("SpeedCurve", Curve({0.0, 100.0}, {50.0, 50.0}));
            }
        };

        s.Enum("Direction", "Direction", "Configuration", BD_Up,
               {"Moves Up", "Moves Down", "Expands", "Compresses", "Moves Left", "Moves Right",
                "Horizontal Expand", "Horizontal Compress", "Alternate Up", "Alternate Down",
                "Alternate Left", "Alternate Right"}).description = "Controls the direction of the effect.";

        s.CurveP("RotationAngle", "Rotation", "Configuration", Curve({0.0, 100.0}, {50.0, 50.0})).description =
            "Controls the rotation of the bars. 100 = 180 degrees anticlockwise rotation. 0 = 180 degrees clockwise rotation.";

        PropDesc& mt = s.Enum("MovementType", "Motion", "Configuration", BM_Iterations, {"Iterations", "Speed"});
        mt.description = "Controls how the effect progresses across time between speed or iterations.";
        mt.visible = [](const PropertyBag& b) { return b.I("BarType") == BT_Flat; };

        /*-------------------------------------------------*\
        | Vixen forces MovementType to Speed for zig zag    |
        | bars, which hides Iterations and shows Speed.     |
        \*-------------------------------------------------*/
        PropDesc& it = s.Int("Speed", "Iterations", "Configuration", 1, 0, 20);
        it.description = "Controls the number of times the pattern repeats over the timespan.";
        it.visible = [](const PropertyBag& b) { return b.I("BarType") == BT_Flat && b.I("MovementType") != BM_Speed; };

        PropDesc& sc = s.CurveP("SpeedCurve", "Speed", "Configuration", Curve({0.0, 100.0}, {50.0, 50.0}));
        sc.description = "Controls the speed of the bars.";
        sc.curveIsSpeed = true;
        sc.visible = [](const PropertyBag& b) { return b.I("BarType") == BT_ZigZag || b.I("MovementType") == BM_Speed; };

        PropDesc& rp = s.Int("Repeat", "Repeat", "Configuration", 1, 1, 10);
        rp.description = "Controls the number of times the colour pattern repeats within the pattern.";
        rp.visible = [](const PropertyBag& b) { return b.I("BarType") == BT_Flat; };

        s.Bool("Highlight", "Highlight", "Configuration", false).description = "Controls whether there are highlights added.";

        PropDesc& hp = s.Int("HighlightPercentage", "Highlight %", "Configuration", 5, 1, 100);
        hp.description = "Controls the percentage of the bar that is highlighted.";
        hp.visible = [](const PropertyBag& b)
        {
            return b.B("Highlight") && b.Has("TargetPositioning") && b.I("TargetPositioning") == (int)TargetPositioning::Locations;
        };

        s.Bool("Show3D", "3D", "Configuration", false).description = "Adds a 3D effect.";

        s.GradientList("Colors", "Gradients", "Color", {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)})
            .description = "Controls the colour of the effect.";

        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve({0.0, 100.0}, {100.0, 100.0})).description =
            "Controls the brightness of the effect.";

        PropDesc& za = s.Int("ZigZagAmplitude", "Amplitude", "Zig Zag Configuration", 25, 0, 100);
        za.description = "Controls the height of the zig zag's crest.";
        za.visible = [](const PropertyBag& b) { return b.I("BarType") == BT_ZigZag; };

        PropDesc& zp = s.Int("ZigZagPeriod", "Period", "Zig Zag Configuration", 25, 1, 100);
        zp.description = "Controls the width or wavelength of the zig zag.";
        zp.visible = [](const PropertyBag& b) { return b.I("BarType") == BT_ZigZag; };

        PropDesc& zt = s.Int("ZigZagBarThickness", "Thickness", "Zig Zag Configuration", 5, 1, 100);
        zt.description = "Controls the thickness of the zig zag.";
        zt.visible = [](const PropertyBag& b) { return b.I("BarType") == BT_ZigZag; };

        PropDesc& zs = s.Int("ZigZagSpacing", "Spacing", "Zig Zag Configuration", 5, 0, 100);
        zs.description = "Controls the blank area between each zig zag colour.";
        zs.visible = [](const PropertyBag& b) { return b.I("BarType") == BT_ZigZag; };
    }

protected:
    /*-----------------------------------------------------*\
    | Cached properties                                     |
    \*-----------------------------------------------------*/
    std::vector<ColorGradient> Colors_;
    int     Direction_     = BD_Up;
    int     MovementType_  = BM_Iterations;
    int     BarType_       = BT_Flat;
    int     Speed_         = 1;
    int     Repeat_        = 1;
    bool    Highlight_     = false;
    int     HighlightPct_  = 5;
    bool    Show3D_        = false;
    int     ZzAmplitudeP_  = 25;
    int     ZzPeriodP_     = 25;
    int     ZzThicknessP_  = 5;
    int     ZzSpacingP_    = 5;
    Curve   SpeedCurve_;
    Curve   LevelCurve_;
    Curve   RotationCurve_;

    /*-----------------------------------------------------*\
    | Render state (mirrors Vixen private fields)           |
    \*-----------------------------------------------------*/
    double  _position = 0;
    bool    _negPosition = false;
    std::unique_ptr<PixelFrameBuffer> _staticFlatFrameBuffer;
    int     _flatBarsBarHeight = 1;
    std::unique_ptr<PixelFrameBuffer> _staticZigZagTileFrameBuffer;
    int     _staticZigZagTileFrameBufferHeight = 0;
    int     _heightOfTile = 1;
    int     _widthOfTile = 1;
    int     _yTileStartPosition = 0;
    int     _zigZagThickness = 1;
    int     _zigZagSpacing = 0;
    int     _zigZagAmplitude = 0;
    int     _zigZagPeriod = 2;
    int     _scaleValue = 0;
    int     _bufferHt = 0;
    int     _bufferWi = 0;
    int     _length = 0;
    bool    _noColors = false;
    std::vector<BarsLocation> _locations;

    int ColorCount() const { return (int)Colors_.size(); }

    bool IsAlternating() const
    {
        return Direction_ == BD_AlternateUp || Direction_ == BD_AlternateDown ||
               Direction_ == BD_AlternateLeft || Direction_ == BD_AlternateRight;
    }

    /*-----------------------------------------------------*\
    | SetupRender                                           |
    \*-----------------------------------------------------*/
    void SetupRender() override
    {
        Colors_        = P->GL("Colors");
        Direction_     = P->I("Direction");
        MovementType_  = P->I("MovementType");
        BarType_       = P->I("BarType");
        Speed_         = P->I("Speed");
        Repeat_        = P->I("Repeat");
        Highlight_     = P->B("Highlight");
        HighlightPct_  = P->I("HighlightPercentage");
        Show3D_        = P->B("Show3D");
        ZzAmplitudeP_  = P->I("ZigZagAmplitude");
        ZzPeriodP_     = P->I("ZigZagPeriod");
        ZzThicknessP_  = P->I("ZigZagBarThickness");
        ZzSpacingP_    = P->I("ZigZagSpacing");
        SpeedCurve_    = P->Cv("SpeedCurve");
        LevelCurve_    = P->Cv("LevelCurve");
        RotationCurve_ = P->Cv("RotationAngle");

        _position    = 0;
        _negPosition = false;
        _noColors    = Colors_.empty();
        if(_noColors) return;

        /* Diagonal length of the display element plus a margin */
        _length = (int)std::round(std::sqrt((double)BufferHt * BufferHt + (double)BufferWi * BufferWi)) + 2;

        if(Positioning == TargetPositioning::Strings)
        {
            const std::vector<CurvePoint>& pts = RotationCurve_.Points();
            bool angleIsZero = pts.size() == 2 &&
                               pts[0].x == 0.0 && pts[0].y == 50.0 &&
                               pts[1].x == 100.0 && pts[1].y == 50.0;
            if(angleIsZero)
            {
                _bufferWi = BufferWi;
                _bufferHt = BufferHt;
            }
            else
            {
                _bufferWi = _length;
                _bufferHt = _length;
            }
        }
        else
        {
            _bufferWi = BufferWi;
            _bufferHt = BufferHt;
        }

        if(BarType_ == BT_ZigZag)
        {
            _scaleValue        = std::min(BufferHt, BufferWi);
            _zigZagThickness   = GetZigZagThickness(_scaleValue);
            _zigZagSpacing     = GetZigZagSpacing(_scaleValue);
            _heightOfTile      = GetZigZagRepeatingHeight(_zigZagSpacing, _zigZagThickness);
            _zigZagPeriod      = GetZigZagPeriod(_scaleValue);
            _widthOfTile       = GetZigZagRepeatingWidth(_scaleValue);
            _zigZagAmplitude   = GetZigZagAmplitude(_scaleValue);
            _yTileStartPosition = GetZigZagTileYStartPosition();
            _staticZigZagTileFrameBufferHeight = _heightOfTile + _yTileStartPosition;
            _staticZigZagTileFrameBuffer = std::make_unique<PixelFrameBuffer>(_widthOfTile, _staticZigZagTileFrameBufferHeight, Colors::Transparent);
            SetupRenderZigZag();
        }
        else
        {
            SetupRenderFlat();
        }

        BuildLocations();
    }

    void CleanUpRender() override
    {
        _staticFlatFrameBuffer.reset();
        _staticZigZagTileFrameBuffer.reset();
        _locations.clear();
    }

    /*-----------------------------------------------------*\
    | Location list in Vixen's ElementLocations order       |
    | (leaf order, one entry per element node)              |
    \*-----------------------------------------------------*/
    void BuildLocations()
    {
        _locations.clear();
        if(Positioning != TargetPositioning::Locations) return;
        int yMax = BufferHtOffset + BufferHt - 1;
        for(int leaf : Out->leaves)
        {
            if(leaf < 0 || leaf >= (int)Tree->leaves.size()) continue;
            const ElementNode* n = Tree->Find(Tree->leaves[leaf]);
            if(!n) continue;
            BarsLocation l;
            l.locX = n->locX;
            l.locY = n->locY;
            l.bx   = n->locX - BufferWiOffset;
            l.by   = yMax - n->locY;
            _locations.push_back(l);
        }
    }

    /*-----------------------------------------------------*\
    | RenderEffect (string mode, and location mode per      |
    | frame since the framework renders frame by frame)     |
    \*-----------------------------------------------------*/
    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        if(_noColors) return;

        if(Positioning == TargetPositioning::Locations)
        {
            if(BarType_ == BT_Flat) RenderEffectByLocationFlatFrame(frame, frameBuffer);
            else                    RenderEffectByLocationZigZagFrame(frame, frameBuffer);
            return;
        }

        double angle = GetRotationAngle(frame);
        if(angle == 0.0)
        {
            RenderEffectStringsInternal(frame, frameBuffer);
        }
        else
        {
            PixelFrameBuffer virtualFrameBuffer(_bufferWi, _bufferHt, Colors::Transparent);
            RenderEffectStringsInternal(frame, virtualFrameBuffer);
            for(int x = 0; x < BufferWi; x++)
            {
                for(int y = 0; y < BufferHt; y++)
                {
                    int rotatedX = x;
                    int rotatedY = y;
                    GetRotatedPosition(rotatedX, rotatedY, angle, false);
                    frameBuffer.SetPixel(x, y, virtualFrameBuffer.GetColorAt(rotatedX, rotatedY));
                }
            }
        }
    }

    void RenderEffectStringsInternal(int frame, PixelFrameBuffer& frameBuffer)
    {
        if(BarType_ == BT_Flat) RenderEffectFlat(frame, frameBuffer);
        else                    RenderEffectStringsZigZag(frame, frameBuffer);
    }

    /*-----------------------------------------------------*\
    | Zig zag sizing                                        |
    \*-----------------------------------------------------*/
    int GetZigZagAmplitude(int scaleValue) const
    {
        return (int)(ZzAmplitudeP_ / 100.0 * scaleValue);
    }

    int GetZigZagPeriod(int scaleValue) const
    {
        int period = (int)(ZzPeriodP_ / 100.0 * scaleValue);
        if(period < 2) period = 2;
        return period;
    }

    int GetZigZagSpacing(int scaleValue) const
    {
        return (int)(ZzSpacingP_ / 100.0 * scaleValue);
    }

    int GetZigZagRepeatingHeight(int zigZagThickness, int zigZagSpacing) const
    {
        return ColorCount() * (zigZagThickness + zigZagSpacing);
    }

    int GetZigZagRepeatingWidth(int scaleValue) const
    {
        return 2 * GetZigZagPeriod(scaleValue) - 2;
    }

    int GetZigZagThickness(int scaleValue) const
    {
        int thickness = (int)(ZzThicknessP_ / 100.0 * scaleValue);
        if(thickness == 0) thickness = 1;
        return thickness;
    }

    int GetZigZagTileYStartPosition() const
    {
        return (_zigZagAmplitude + _zigZagThickness - 1 + _zigZagSpacing) + (ColorCount() - 1) * (_zigZagThickness + _zigZagSpacing);
    }

    /*-----------------------------------------------------*\
    | Colours                                               |
    \*-----------------------------------------------------*/
    const ColorGradient& Grad(int idx) const
    {
        int n = ColorCount();
        idx = ((idx % n) + n) % n;    /* Vixen would throw on an out of range index */
        return Colors_[idx];
    }

    Color GetHighlightColor(int colorIndex) const
    {
        Color highlightColor = Grad(colorIndex).GetColorAt(0);
        VixenHSV hsv = VixenHSV::FromRGB(highlightColor);
        hsv.S = 0.0;
        return hsv.ToRGB();
    }

    Color Get3DColor(int colorIndex, int currentThicknessCounter, int barThickness) const
    {
        Color color = Grad(colorIndex).GetColorAt(currentThicknessCounter / (double)barThickness);
        VixenHSV hsv = VixenHSV::FromRGB(color);
        hsv.V *= (float)(barThickness - currentThicknessCounter) / barThickness;
        return hsv.ToRGB();
    }

    Color GetBarColor(int colorIndex, int currentThicknessCounter, int barThickness) const
    {
        int highLightRow = 0;
        if(Positioning == TargetPositioning::Locations)
        {
            highLightRow = (int)(barThickness * HighlightPct_ / 100.0);
        }

        if(Highlight_ && currentThicknessCounter <= highLightRow)
        {
            return GetHighlightColor(colorIndex);
        }
        else if(Show3D_)
        {
            return Get3DColor(colorIndex, currentThicknessCounter, barThickness);
        }
        return Grad(colorIndex).GetColorAt(currentThicknessCounter / (double)barThickness);
    }

    Color AdjustIntensity(Color color, int frame) const
    {
        double intervalPosFactor = GetEffectTimeIntervalPosition(frame) * 100;
        double level = LevelCurve_.GetValue(intervalPosFactor) / 100;
        if(level < 1 && !IsTransparentColor(color))
        {
            VixenHSV hsv = VixenHSV::FromRGB(color);
            hsv.V *= level;
            color = hsv.ToRGB();
        }
        return color;
    }

    /*-----------------------------------------------------*\
    | Static tiles                                          |
    \*-----------------------------------------------------*/
    void SetupRenderZigZag()
    {
        int colorIndex = 0;
        int currentThicknessCounter = 0;
        Color color = GetBarColor(colorIndex, currentThicknessCounter, _zigZagThickness);

        double dZigZagIncrement = (_zigZagAmplitude - 1) / (double)(_zigZagPeriod - 1);
        if(dZigZagIncrement < 0) dZigZagIncrement = 0;

        for(int y = 0; y < _staticZigZagTileFrameBufferHeight; y++)
        {
            double y1 = 0;
            double increment = dZigZagIncrement;

            for(int x = 0; x < _widthOfTile; x++)
            {
                if((y + y1) < _staticZigZagTileFrameBufferHeight)
                {
                    _staticZigZagTileFrameBuffer->SetPixel(x, (int)(y + y1), color);
                }
                y1 += increment;
                if(y1 >= (_zigZagAmplitude - 1))
                {
                    increment = -dZigZagIncrement;
                }
                else if(y1 <= 0)
                {
                    increment = dZigZagIncrement;
                }
            }

            currentThicknessCounter++;

            if((!IsTransparentColor(color) && currentThicknessCounter == _zigZagThickness) ||
               (IsTransparentColor(color) && currentThicknessCounter == _zigZagSpacing))
            {
                currentThicknessCounter = 0;
                if(!IsTransparentColor(color) && _zigZagSpacing != 0)
                {
                    color = Colors::Transparent;
                }
                else
                {
                    colorIndex++;
                    if(colorIndex == ColorCount()) colorIndex = 0;
                    color = GetBarColor(colorIndex, currentThicknessCounter, _zigZagThickness);
                }
            }
            else if(!IsTransparentColor(color))
            {
                color = GetBarColor(colorIndex, currentThicknessCounter, _zigZagThickness);
            }
        }
    }

    int GetFlatBarsBufferHeight() const
    {
        switch(Direction_)
        {
            case BD_Up:
            case BD_Down:
            case BD_Expand:
            case BD_Compress:
            case BD_AlternateUp:
            case BD_AlternateDown:
                return BufferHt;
            case BD_Left:
            case BD_Right:
            case BD_HExpand:
            case BD_HCompress:
            case BD_AlternateLeft:
            case BD_AlternateRight:
                return BufferWi;
            default:
                return 0;
        }
    }

    void SetupRenderFlat()
    {
        int colorcnt = ColorCount();
        int barCount = Repeat_ * colorcnt;
        if(barCount < 1) barCount = 1;

        int barHt = GetFlatBarsBufferHeight() / barCount + 1;
        if(barHt < 1) barHt = 1;
        _flatBarsBarHeight = barHt;

        _heightOfTile = colorcnt * barHt;
        if(_heightOfTile < 1) _heightOfTile = 1;

        _widthOfTile = 1;
        _staticFlatFrameBuffer = std::make_unique<PixelFrameBuffer>(_widthOfTile, _heightOfTile, Colors::Transparent);

        int y = 0;
        for(int colorIndex = 0; colorIndex < colorcnt; colorIndex++)
        {
            for(int thicknessCounter = 0; thicknessCounter < barHt; thicknessCounter++)
            {
                _staticFlatFrameBuffer->SetPixel(0, y, GetBarColor(colorIndex, thicknessCounter, barHt));
                y++;
            }
        }
    }

    /*-----------------------------------------------------*\
    | Speed / position                                      |
    \*-----------------------------------------------------*/
    double CalculateFlatBarSpeed(double intervalPos) const
    {
        return ScaleCurveToValue(SpeedCurve_.GetValue(intervalPos), 15, -15);
    }

    double CalculateRotationAngle(double intervalPos) const
    {
        return ScaleCurveToValue(RotationCurve_.GetValue(intervalPos), 180, -180);
    }

    double GetRotationAngle(int frame) const
    {
        return CalculateRotationAngle(GetEffectTimeIntervalPosition(frame) * 100);
    }

    double CalculateZigZagSpeed(double intervalPos) const
    {
        int newScaleValue = (int)(_scaleValue * 0.20);
        return ScaleCurveToValue(SpeedCurve_.GetValue(intervalPos), newScaleValue, 0);
    }

    int GetZigZagYValue(int frame) const
    {
        /* Vixen passes the 0..1 interval position here (not 0..100) */
        return (int)(frame * (FrameTime / 50.0) * CalculateZigZagSpeed(GetEffectTimeIntervalPosition(frame)));
    }

    void UpdateZigZagPosition(int frame)
    {
        double intervalPosFactor = GetEffectTimeIntervalPosition(frame) * 100;
        if(frame == 0)
        {
            _position = CalculateZigZagSpeed(intervalPosFactor);
        }
        _position += CalculateZigZagSpeed(intervalPosFactor) / 100;
    }

    void UpdateFlatPosition(int frame)
    {
        double intervalPosFactor = GetEffectTimeIntervalPosition(frame) * 100;
        if(MovementType_ == BM_Iterations)
        {
            _position = std::fmod(GetEffectTimeIntervalPosition(frame) * Speed_, 1.0);
        }
        else
        {
            if(frame == 0)
            {
                _position = CalculateFlatBarSpeed(intervalPosFactor);
            }
            _position += CalculateFlatBarSpeed(intervalPosFactor) / 100;
        }
    }

    Color GetFlatBarsAlternatingColor(int y, int frame, int blockHt, int barCount, int barHt)
    {
        if(Direction_ == BD_AlternateUp || Direction_ == BD_AlternateLeft)
        {
            int h = GetFlatBarsBufferHeight();
            y = h - y;
            if(h > 0)
            {
                while(y < 0) y += h;
            }
        }

        UpdateFlatPosition(frame);

        int fOffset = (int)(std::floor(_position * barCount) * barHt);
        int indexAdjust = 1;
        int n = y + fOffset;
        int colorIdx = ((n + indexAdjust) % blockHt) / barHt;
        return GetBarColor(colorIdx, (n + indexAdjust) % barHt, barHt);
    }

    int InitializeFlatBarTileYPosition(bool /*increment*/, int heightOfTile, int /*barThickness*/, int /*frame*/) const
    {
        int tileY = (int)(_position * _heightOfTile * Repeat_);
        return tileY % heightOfTile;
    }

    int InitializeZigZagTileYPosition(bool increment, int heightOfTile, int barThickness, int frame) const
    {
        int tileY;
        if(increment)
        {
            tileY = GetZigZagYValue(frame) % heightOfTile;
        }
        else
        {
            tileY = (int)(std::floor(_position * ColorCount()) * barThickness);
            tileY = tileY % heightOfTile;
        }
        return tileY;
    }

    static int UpdateZigZagTileYPosition(bool increment, int tileY, int heightOfTile)
    {
        if(increment)
        {
            tileY++;
            if(tileY == heightOfTile) tileY = 0;
        }
        else
        {
            tileY--;
            if(tileY < 0) tileY = heightOfTile - 1;
        }
        return tileY;
    }

    void SetPixelTile(bool horizontal, int frame, PixelFrameBuffer& frameBuffer, int x, int y, int tileX, int tileY, int yTileStartPosition) const
    {
        Color c = AdjustIntensity(_staticZigZagTileFrameBuffer->GetColorAt(tileX, tileY + yTileStartPosition), frame);
        if(horizontal) frameBuffer.SetPixel(y, x, c);
        else           frameBuffer.SetPixel(x, y, c);
    }

    /*-----------------------------------------------------*\
    | Location helpers                                      |
    \*-----------------------------------------------------*/
    void ConvertFromHorizontalLocationToStringCoordinates(int x, int y, int& xOut, int& yOut) const
    {
        y = std::abs((BufferWiOffset - y) + (_bufferWi - 1 + BufferWiOffset));
        yOut = y - BufferWiOffset;
        xOut = x - BufferHtOffset;
    }

    void ConvertLocation(bool horizontalFlip, int x, int y, int& xOut, int& yOut) const
    {
        if(horizontalFlip)
        {
            ConvertFromHorizontalLocationToStringCoordinates(y, x, xOut, yOut);
        }
        else
        {
            y = std::abs((BufferHtOffset - y) + (_bufferHt - 1 + BufferHtOffset));
            yOut = y - BufferHtOffset;
            xOut = x - BufferWiOffset;
        }
    }

    static int CalculateZigZagYTilePosition(bool incrementing, int y, int movementY, int heightOfTile, int yOffset = 0)
    {
        int yTile;
        if(incrementing) yTile = (y + movementY) % heightOfTile;
        else             yTile = y - yOffset - movementY;
        if(yTile < 0) yTile += heightOfTile;
        yTile = yTile % heightOfTile;
        return yTile;
    }

    Color CalculateMovingColor(const PixelFrameBuffer& tileFrameBuffer, int x, int y, int heightOfTile, int widthOfTile,
                               bool movesRight, int yTileStartPosition, int movementY) const
    {
        int yTile = CalculateZigZagYTilePosition(movesRight, y, movementY, heightOfTile);
        int xTile = x % widthOfTile;
        if(movesRight) return tileFrameBuffer.GetColorAt(xTile, yTile + yTileStartPosition);
        return tileFrameBuffer.GetColorAt(xTile, (heightOfTile - 1) - yTile + yTileStartPosition);
    }

    Color CalculateAlternatingColor(int y, int frame, int heightOfTile)
    {
        int barCount = Repeat_ * ColorCount();
        int barHt = GetFlatBarsBufferHeight() / barCount + 1;
        return GetFlatBarsAlternatingColor(y, frame, heightOfTile, barCount, barHt);
    }

    void GetRotatedPosition(int& x, int& y, double angle, bool swapXY) const
    {
        int xOffset;
        int yOffset;
        if(swapXY)
        {
            yOffset = (_length - BufferWi) / 2;
            xOffset = (_length - BufferHt) / 2;
        }
        else
        {
            yOffset = (_length - BufferHt) / 2;
            xOffset = (_length - BufferWi) / 2;
        }

        double center = (_length - 1) / 2.0;

        /*-------------------------------------------------*\
        | WPF RotateTransform(-angle, center, center):      |
        | Matrix.RotateAt reduces the angle mod 360, builds |
        | (cos, sin, -sin, cos, dx, dy) and MultiplyPoint   |
        | applies it in this exact operation order, so the  |
        | banker's rounding below sees identical values.    |
        \*-------------------------------------------------*/
        double deg = std::fmod(-angle, 360.0);
        double theta = deg * (PI / 180.0);
        double sn = std::sin(theta);
        double cs = std::cos(theta);
        double dx = (center * (1.0 - cs)) + (center * sn);
        double dy = (center * (1.0 - cs)) - (center * sn);
        double px = x + xOffset;
        double py = y + yOffset;
        double xadd = py * -sn + dx;
        double yadd = px * sn + dy;
        double tx = px * cs + xadd;
        double ty = py * cs + yadd;

        x = (int)BankersRound(tx);
        y = (int)BankersRound(ty);
    }

    /*-----------------------------------------------------*\
    | Common location renderers (one frame)                 |
    \*-----------------------------------------------------*/
    void RenderLocationExpandCompress(int frame, PixelFrameBuffer& frameBuffer, bool downIncreases, int heightOfTile,
                                      int widthOfTile, int yTileStartPosition, double angle, bool swapXY,
                                      bool horizontalFlip, const PixelFrameBuffer& tileFrameBuffer, bool zigZag, int height)
    {
        int movementY = zigZag ? InitializeZigZagTileYPosition(true, heightOfTile, 0, frame)
                               : InitializeFlatBarTileYPosition(true, heightOfTile, 0, frame);

        for(const BarsLocation& node : _locations)
        {
            int x, y;
            ConvertLocation(horizontalFlip, node.locX, node.locY, x, y);

            if(angle != 0)
            {
                GetRotatedPosition(x, y, angle, swapXY);
                height = _length;
            }

            bool down = (y < height / 2);
            int yTile = CalculateZigZagYTilePosition(downIncreases ? down : !down, y, movementY, heightOfTile, height / 2);
            int repeatingX = x % widthOfTile;

            if(down)
            {
                yTile = (height / 2 - yTile) % heightOfTile;
                if(yTile < 0) yTile += heightOfTile;
            }

            Color c;
            if(Direction_ == BD_Compress || Direction_ == BD_HCompress)
            {
                c = tileFrameBuffer.GetColorAt(repeatingX, yTile + yTileStartPosition);
            }
            else
            {
                c = tileFrameBuffer.GetColorAt(repeatingX, (heightOfTile - 1) - yTile + yTileStartPosition);
            }
            frameBuffer.SetPixel(node.bx, node.by, AdjustIntensity(c, frame));
        }
    }

    void RenderLocationBars(int frame, PixelFrameBuffer& frameBuffer, int heightOfTile, int widthOfTile, int yTileStartPosition,
                            int barThickness, bool leftRight, bool movesRight, bool swapXY, bool horizontalFlip,
                            const PixelFrameBuffer& tileFrameBuffer, bool zigZag, bool alternatingColor)
    {
        double angle = GetRotationAngle(frame);
        if(swapXY) angle = -angle;

        int movementY = zigZag ? InitializeZigZagTileYPosition(leftRight, heightOfTile, barThickness, frame)
                               : InitializeFlatBarTileYPosition(leftRight, heightOfTile, barThickness, frame);

        for(const BarsLocation& node : _locations)
        {
            int x, y;
            ConvertLocation(horizontalFlip, node.locX, node.locY, x, y);

            if(angle != 0.0)
            {
                GetRotatedPosition(x, y, angle, swapXY);
            }

            Color color = alternatingColor
                ? CalculateAlternatingColor(y, frame, heightOfTile)
                : CalculateMovingColor(tileFrameBuffer, x, y, heightOfTile, widthOfTile, movesRight, yTileStartPosition, movementY);

            frameBuffer.SetPixel(node.bx, node.by, AdjustIntensity(color, frame));
        }
    }

    /*-----------------------------------------------------*\
    | Location mode: flat bars                              |
    \*-----------------------------------------------------*/
    void RenderEffectByLocationFlatFrame(int frame, PixelFrameBuffer& fb)
    {
        if(!IsAlternating())
        {
            UpdateFlatPosition(frame);
        }

        const PixelFrameBuffer& tile = *_staticFlatFrameBuffer;
        bool alternating = IsAlternating();

        switch(Direction_)
        {
            case BD_Up:
            case BD_Down:
            case BD_AlternateUp:
            case BD_AlternateDown:
                RenderLocationBars(frame, fb, _heightOfTile, _widthOfTile, 0, _flatBarsBarHeight,
                                   (Direction_ == BD_Down || Direction_ == BD_Up),
                                   (Direction_ == BD_Down || Direction_ == BD_AlternateDown),
                                   false, false, tile, false, alternating);
                break;
            case BD_Left:
            case BD_Right:
            case BD_AlternateLeft:
            case BD_AlternateRight:
                RenderLocationBars(frame, fb, _heightOfTile, _widthOfTile, 0, _flatBarsBarHeight,
                                   (Direction_ == BD_Left || Direction_ == BD_Right),
                                   (Direction_ == BD_Right || Direction_ == BD_AlternateRight),
                                   true, true, tile, false, alternating);
                break;
            case BD_Expand:
                RenderLocationExpandCompress(frame, fb, true, _heightOfTile, _widthOfTile, 0, GetRotationAngle(frame),
                                             false, false, tile, false, _bufferHt);
                break;
            case BD_Compress:
                RenderLocationExpandCompress(frame, fb, false, _heightOfTile, _widthOfTile, 0, GetRotationAngle(frame),
                                             false, false, tile, false, _bufferHt);
                break;
            case BD_HExpand:
                RenderLocationExpandCompress(frame, fb, true, _heightOfTile, _widthOfTile, 0, -GetRotationAngle(frame),
                                             true, true, tile, false, _bufferWi);
                break;
            case BD_HCompress:
                RenderLocationExpandCompress(frame, fb, false, _heightOfTile, _widthOfTile, 0, -GetRotationAngle(frame),
                                             true, true, tile, false, _bufferWi);
                break;
            default:
                break;
        }
    }

    /*-----------------------------------------------------*\
    | Location mode: zig zag bars                           |
    \*-----------------------------------------------------*/
    void RenderEffectByLocationZigZagFrame(int frame, PixelFrameBuffer& fb)
    {
        if(IsAlternating())
        {
            UpdateZigZagPosition(frame);
        }

        const PixelFrameBuffer& tile = *_staticZigZagTileFrameBuffer;
        int thick = _zigZagThickness + _zigZagSpacing;

        switch(Direction_)
        {
            case BD_Up:
            case BD_Down:
            case BD_AlternateUp:
            case BD_AlternateDown:
                RenderLocationBars(frame, fb, _heightOfTile, _widthOfTile, _yTileStartPosition, thick,
                                   (Direction_ == BD_Down || Direction_ == BD_Up),
                                   (Direction_ == BD_Down || Direction_ == BD_AlternateDown),
                                   false, false, tile, true, false);
                break;
            case BD_Left:
            case BD_Right:
            case BD_AlternateLeft:
            case BD_AlternateRight:
                RenderLocationBars(frame, fb, _heightOfTile, _widthOfTile, _yTileStartPosition, thick,
                                   (Direction_ == BD_Left || Direction_ == BD_Right),
                                   (Direction_ == BD_Right || Direction_ == BD_AlternateRight),
                                   true, true, tile, true, false);
                break;
            case BD_Expand:
                RenderLocationExpandCompress(frame, fb, true, _heightOfTile, _widthOfTile, _yTileStartPosition,
                                             GetRotationAngle(frame), false, false, tile, true, _bufferHt);
                break;
            case BD_Compress:
                RenderLocationExpandCompress(frame, fb, false, _heightOfTile, _widthOfTile, _yTileStartPosition,
                                             GetRotationAngle(frame), false, false, tile, true, _bufferHt);
                break;
            case BD_HExpand:
                RenderLocationExpandCompress(frame, fb, true, _heightOfTile, _widthOfTile, _yTileStartPosition,
                                             -GetRotationAngle(frame), true, true, tile, true, _bufferWi);
                break;
            case BD_HCompress:
                RenderLocationExpandCompress(frame, fb, false, _heightOfTile, _widthOfTile, _yTileStartPosition,
                                             -GetRotationAngle(frame), true, true, tile, true, _bufferWi);
                break;
            default:
                break;
        }
    }

    /*-----------------------------------------------------*\
    | String mode: zig zag bars                             |
    \*-----------------------------------------------------*/
    void RenderEffectStringsZigZag(int frame, PixelFrameBuffer& frameBuffer)
    {
        if(IsAlternating())
        {
            UpdateZigZagPosition(frame);
        }

        switch(Direction_)
        {
            case BD_Up:
            case BD_Down:
            case BD_AlternateUp:
            case BD_AlternateDown:
                RenderEffectZigZag(frame, frameBuffer, _heightOfTile, _widthOfTile, _zigZagThickness + _zigZagSpacing,
                                   _yTileStartPosition,
                                   (Direction_ == BD_Down || Direction_ == BD_Up),
                                   (Direction_ == BD_Down || Direction_ == BD_AlternateDown),
                                   _bufferHt, _bufferWi, false);
                break;
            case BD_Left:
            case BD_Right:
            case BD_AlternateLeft:
            case BD_AlternateRight:
                RenderEffectZigZag(frame, frameBuffer, _heightOfTile, _widthOfTile, _zigZagThickness + _zigZagSpacing,
                                   _yTileStartPosition,
                                   (Direction_ == BD_Left || Direction_ == BD_Right),
                                   (Direction_ == BD_Left || Direction_ == BD_AlternateLeft),
                                   _bufferWi, _bufferHt, true);
                break;
            case BD_Expand:
                RenderEffectZigZagExpandCompress(frame, frameBuffer, true, _heightOfTile, _widthOfTile, _yTileStartPosition,
                                                 _bufferHt, _bufferWi, false);
                break;
            case BD_Compress:
                RenderEffectZigZagExpandCompress(frame, frameBuffer, false, _heightOfTile, _widthOfTile, _yTileStartPosition,
                                                 _bufferHt, _bufferWi, false);
                break;
            case BD_HExpand:
                RenderEffectZigZagExpandCompress(frame, frameBuffer, true, _heightOfTile, _widthOfTile, _yTileStartPosition,
                                                 _bufferWi, _bufferHt, true);
                break;
            case BD_HCompress:
                RenderEffectZigZagExpandCompress(frame, frameBuffer, false, _heightOfTile, _widthOfTile, _yTileStartPosition,
                                                 _bufferWi, _bufferHt, true);
                break;
            default:
                break;
        }
    }

    void RenderEffectZigZag(int frame, PixelFrameBuffer& frameBuffer, int heightOfTile, int widthOfTile, int barThickness,
                            int yTileStartPosition, bool leftRight, bool moveRight, int yLength, int xLength, bool horizontal)
    {
        int tileY = InitializeZigZagTileYPosition(leftRight, heightOfTile, barThickness, frame);

        for(int y = 0; y < yLength; y++)
        {
            for(int x = 0; x < xLength; x++)
            {
                int tileX = x % widthOfTile;
                SetPixelTile(horizontal, frame, frameBuffer, x, y, tileX, tileY, yTileStartPosition);
            }
            tileY = UpdateZigZagTileYPosition(moveRight, tileY, heightOfTile);
        }
    }

    void RenderEffectZigZagExpandCompress(int frame, PixelFrameBuffer& frameBuffer, bool expand, int heightOfTile, int widthOfTile,
                                          int yTileStartPosition, int yLength, int xLength, bool horizontal)
    {
        int tileY = GetZigZagYValue(frame) % heightOfTile;

        for(int y = yLength / 2 - 1; y >= 0; y--)
        {
            for(int x = 0; x < xLength; x++)
            {
                int tileX = x % widthOfTile;
                SetPixelTile(horizontal, frame, frameBuffer, x, y, tileX, tileY, yTileStartPosition);
            }
            tileY = UpdateZigZagTileYPosition(!expand, tileY, heightOfTile);
        }

        tileY = GetZigZagYValue(frame) % heightOfTile;

        for(int y = yLength / 2; y < yLength; y++)
        {
            for(int x = 0; x < xLength; x++)
            {
                int tileX = x % widthOfTile;
                SetPixelTile(horizontal, frame, frameBuffer, x, y, tileX, tileY, yTileStartPosition);
            }
            tileY = UpdateZigZagTileYPosition(!expand, tileY, heightOfTile);
        }
    }

    /*-----------------------------------------------------*\
    | String mode: flat bars (original Vixen algorithm)     |
    \*-----------------------------------------------------*/
    Color ShadeFlat(Color c, int k, int bar, double level) const
    {
        if(Highlight_ || Show3D_)
        {
            VixenHSV hsv = VixenHSV::FromRGB(c);
            if(Highlight_ && k == 0) hsv.S = 0.0;
            if(Show3D_) hsv.V *= (float)(bar - k - 1) / bar;
            hsv.V *= level;
            c = hsv.ToRGB();
        }
        else if(level < 1)
        {
            VixenHSV hsv = VixenHSV::FromRGB(c);
            hsv.V *= level;
            c = hsv.ToRGB();
        }
        return c;
    }

    void RenderEffectFlat(int frame, PixelFrameBuffer& frameBuffer)
    {
        int x, y, n, colorIdx;
        int colorcnt = ColorCount();
        int barCount = Repeat_ * colorcnt;
        double intervalPosFactor = GetEffectTimeIntervalPosition(frame) * 100;

        _negPosition = false;

        if(MovementType_ == BM_Iterations)
        {
            _position = std::fmod(GetEffectTimeIntervalPosition(frame) * Speed_, 1.0);
        }
        else
        {
            if(frame == 0) _position = CalculateFlatBarSpeed(intervalPosFactor);
            _position += CalculateFlatBarSpeed(intervalPosFactor) / 100;
            if(_position < 0)
            {
                _negPosition = true;
                _position = -_position;
            }
        }

        if(barCount < 1) barCount = 1;
        double level = LevelCurve_.GetValue(intervalPosFactor) / 100;

        if(Direction_ < BD_Left || Direction_ == BD_AlternateUp || Direction_ == BD_AlternateDown)
        {
            int barHt = BufferHt / barCount + 1;
            if(barHt < 1) barHt = 1;
            int halfHt = _bufferHt / 2;
            int blockHt = colorcnt * barHt;
            if(blockHt < 1) blockHt = 1;
            int fOffset = (int)(_position * blockHt * Repeat_);
            if(Direction_ == BD_AlternateUp || Direction_ == BD_AlternateDown)
            {
                fOffset = (int)(std::floor(_position * barCount) * barHt);
            }

            int indexAdjust = 1;

            for(y = 0; y < _bufferHt; y++)
            {
                n = y + fOffset;
                colorIdx = ((n + indexAdjust) % blockHt) / barHt;
                double colorPosition = (n + indexAdjust) % barHt / (double)barHt;
                Color c = Grad(colorIdx).GetColorAt(colorPosition);
                c = ShadeFlat(c, (n + indexAdjust) % barHt, barHt, level);

                switch(Direction_)
                {
                    case BD_Down:
                    case BD_AlternateDown:
                        if(_negPosition)
                        {
                            for(x = 0; x < _bufferWi; x++) frameBuffer.SetPixel(x, _bufferHt - y - 1, c);
                        }
                        else
                        {
                            for(x = 0; x < _bufferWi; x++) frameBuffer.SetPixel(x, y, c);
                        }
                        break;
                    case BD_Compress:
                        if(_negPosition)
                        {
                            if(y <= halfHt)
                            {
                                for(x = 0; x < _bufferWi; x++)
                                {
                                    frameBuffer.SetPixel(x, y, c);
                                    frameBuffer.SetPixel(x, _bufferHt - y - 1, c);
                                }
                            }
                        }
                        else
                        {
                            if(y >= halfHt)
                            {
                                for(x = 0; x < _bufferWi; x++)
                                {
                                    frameBuffer.SetPixel(x, y, c);
                                    frameBuffer.SetPixel(x, _bufferHt - y - 1, c);
                                }
                            }
                        }
                        break;
                    case BD_Expand:
                        if(!_negPosition)
                        {
                            if(y <= halfHt)
                            {
                                for(x = 0; x < _bufferWi; x++)
                                {
                                    frameBuffer.SetPixel(x, y, c);
                                    frameBuffer.SetPixel(x, _bufferHt - y - 1, c);
                                }
                            }
                        }
                        else
                        {
                            if(y >= halfHt)
                            {
                                for(x = 0; x < _bufferWi; x++)
                                {
                                    frameBuffer.SetPixel(x, y, c);
                                    frameBuffer.SetPixel(x, _bufferHt - y - 1, c);
                                }
                            }
                        }
                        break;
                    default:
                        /* Up and AlternateUp */
                        if(!_negPosition)
                        {
                            for(x = 0; x < _bufferWi; x++) frameBuffer.SetPixel(x, _bufferHt - y - 1, c);
                        }
                        else
                        {
                            for(x = 0; x < _bufferWi; x++) frameBuffer.SetPixel(x, y, c);
                        }
                        break;
                }
            }
        }
        else
        {
            int barWi = BufferWi / barCount + 1;
            if(barWi < 1) barWi = 1;
            int halfWi = _bufferWi / 2;
            int blockWi = colorcnt * barWi;
            if(blockWi < 1) blockWi = 1;
            int fOffset = (int)(_position * blockWi * Repeat_);
            if(Direction_ > BD_AlternateDown)
            {
                fOffset = (int)(std::floor(_position * barCount) * barWi);
            }

            for(x = 0; x < _bufferWi; x++)
            {
                n = x + fOffset;
                colorIdx = ((n + 1) % blockWi) / barWi;
                double colorPosition = (n + 1) % barWi / (double)barWi;
                Color c = Grad(colorIdx).GetColorAt(colorPosition);
                c = ShadeFlat(c, (n + 1) % barWi, barWi, level);

                switch(Direction_)
                {
                    case BD_Right:
                    case BD_AlternateRight:
                        for(y = 0; y < _bufferHt; y++) frameBuffer.SetPixel(_bufferWi - x - 1, y, c);
                        break;
                    case BD_HExpand:
                        if(x <= halfWi)
                        {
                            for(y = 0; y < _bufferHt; y++)
                            {
                                frameBuffer.SetPixel(x, y, c);
                                frameBuffer.SetPixel(_bufferWi - x - 1, y, c);
                            }
                        }
                        break;
                    case BD_HCompress:
                        if(x >= halfWi)
                        {
                            for(y = 0; y < _bufferHt; y++)
                            {
                                frameBuffer.SetPixel(x, y, c);
                                frameBuffer.SetPixel(_bufferWi - x - 1, y, c);
                            }
                        }
                        break;
                    default:
                        /* Left and AlternateLeft */
                        for(y = 0; y < _bufferHt; y++) frameBuffer.SetPixel(x, y, c);
                        break;
                }
            }
        }
    }
};

SEQ_REGISTER_EFFECT(FxBars, "Bars", "Bars", "Pixel Lighting", 255, 140, 60,
                    "Applies a bar like effect to pixel elements: flat or zig zag bars that move, expand, compress or alternate.")

}
