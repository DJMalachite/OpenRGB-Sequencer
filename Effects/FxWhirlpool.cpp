/*---------------------------------------------------------*\
| FxWhirlpool.cpp                                           |
|                                                           |
|   Port of Vixen 3 VixenModules.Effect.Whirlpool: one or a |
|   grid of rectangular whirls that spiral in, out, or in   |
|   and out; drawn as continuous whirls, concentric rings   |
|   or a meteor travelling the whirl path.                  |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <vector>

namespace Seq
{

namespace
{

/*---------------------------------------------------------*\
| Enums (same order as Vixen)                               |
\*---------------------------------------------------------*/
enum WhirlpoolMode
{
    WmRecurrentWhirls   = 0,    /* "Continuous Whirls"  */
    WmSymmetricalWhirls = 1,    /* "Concentric Whirls"  */
    WmMeteor            = 2
};

enum WhirlpoolDirection
{
    WdIn       = 0,
    WdOut      = 1,
    WdInAndOut = 2
};

enum WhirlpoolRotation
{
    WrClockwise        = 0,
    WrCounterClockwise = 1
};

enum WhirlpoolStartLocation
{
    WsTopLeft     = 0,
    WsBottomLeft  = 1,
    WsTopRight    = 2,
    WsBottomRight = 3
};

enum WhirlpoolColorMode
{
    WcGradientOverTime = 0,     /* "Single Color" */
    WcLegColors        = 1,     /* "Side Colors"  */
    WcRectangularRings = 2,     /* "Color Rings"  */
    WcBands            = 3      /* "Color Bands"  */
};

enum WhirlpoolSideType
{
    LeftSide,
    RightSide,
    TopSide,
    BottomSide
};

const std::vector<std::string>& ModeNames()
{
    static const std::vector<std::string> n = {"Continuous Whirls", "Concentric Whirls", "Meteor"};
    return n;
}

const std::vector<std::string>& DirectionNames()
{
    static const std::vector<std::string> n = {"In", "Out", "In & Out"};
    return n;
}

const std::vector<std::string>& RotationNames()
{
    static const std::vector<std::string> n = {"Clockwise", "Counter-Clockwise"};
    return n;
}

const std::vector<std::string>& StartLocationNames()
{
    static const std::vector<std::string> n = {"Top Left", "Bottom Left", "Top Right", "Bottom Right"};
    return n;
}

const std::vector<std::string>& ColorModeNames()
{
    static const std::vector<std::string> n = {"Single Color", "Side Colors", "Color Rings", "Color Bands"};
    return n;
}

/*---------------------------------------------------------*\
| .NET Core saturating double -> int conversion             |
\*---------------------------------------------------------*/
int SatInt(double v)
{
    if(std::isnan(v)) return 0;
    if(v >= 2147483647.0) return INT_MAX;
    if(v <= -2147483648.0) return INT_MIN;
    return (int)v;
}

/*---------------------------------------------------------*\
| WhirlVortexMetadata                                       |
\*---------------------------------------------------------*/
struct WhirlVortexMetadata
{
    int  LastX      = 0;
    int  LastY      = 0;
    int  LastWidth  = 0;
    int  LastHeight = 0;
    bool DrawTop    = false;
    bool DrawRight  = false;
    bool DrawLeft   = false;
    bool DrawBottom = false;
};

/*---------------------------------------------------------*\
| Flags (Left, Top, Right, Bottom) the CalculateNumberOf-   |
| Pixels* methods assign when the whirl runs out of room.   |
\*---------------------------------------------------------*/
struct SideFlags
{
    bool L, T, R, B;
};

/*---------------------------------------------------------*\
| The eight Vixen CalculateNumberOfPixels<Start><Rotation>  |
| methods share one shape; they differ only in whether the  |
| first leg runs along the width or the height and in the   |
| side flags recorded at each early exit.                   |
\*---------------------------------------------------------*/
struct PixelCountSpec
{
    bool      firstIsWidth;
    SideFlags else3;    /* last leg does not fit         */
    SideFlags else2;    /* third leg does not fit        */
    SideFlags else1;    /* second leg does not fit       */
};

/*                                        first  else3 (L,T,R,B)              else2                        else1                        */
const PixelCountSpec SpecTopLeftCW      = {true,  {false, true,  true,  true }, {false, true,  true,  false}, {false, true,  false, false}};
const PixelCountSpec SpecTopRightCCW    = {true,  {true,  true,  false, true }, {true,  true,  false, false}, {false, true,  false, false}};
const PixelCountSpec SpecBottomLeftCCW  = {true,  {false, true,  true,  true }, {false, false, true,  true }, {false, false, false, true }};
const PixelCountSpec SpecBottomRightCW  = {true,  {true,  true,  false, true }, {true,  false, false, true }, {false, false, false, true }};
const PixelCountSpec SpecBottomRightCCW = {false, {true,  true,  true,  false}, {false, true,  true,  false}, {false, false, true,  false}};
const PixelCountSpec SpecBottomLeftCW   = {false, {true,  true,  true,  false}, {true,  true,  false, false}, {true,  false, false, false}};
const PixelCountSpec SpecTopRightCW     = {false, {true,  false, true,  true }, {false, false, true,  true }, {false, false, true,  false}};
const PixelCountSpec SpecTopLeftCCW     = {false, {true,  false, true,  true }, {true,  false, false, true }, {true,  false, false, false}};

/*---------------------------------------------------------*\
| Draw sequences for the Draw<Start><Rotation>In/Out        |
| wrappers: which dimension is length1 and the four sides.  |
\*---------------------------------------------------------*/
struct DrawSpec
{
    bool                length1IsWidth;
    WhirlpoolSideType   s1, s2, s3, s4;
    bool                positiveOffset;     /* +(thickness + spacing) vs -(thickness + spacing) */
};

/* [start][rotation] */
const DrawSpec DrawInSpecs[4][2] =
{
    /* TopLeft     */ {{true,  TopSide,    RightSide,  BottomSide, LeftSide,   false}, {false, LeftSide,   BottomSide, RightSide,  TopSide,    false}},
    /* BottomLeft  */ {{false, LeftSide,   TopSide,    RightSide,  BottomSide, false}, {true,  BottomSide, RightSide,  TopSide,    LeftSide,   false}},
    /* TopRight    */ {{false, RightSide,  BottomSide, LeftSide,   TopSide,    true }, {true,  TopSide,    LeftSide,   BottomSide, RightSide,  true }},
    /* BottomRight */ {{true,  BottomSide, LeftSide,   TopSide,    RightSide,  true }, {false, RightSide,  TopSide,    LeftSide,   BottomSide, false}},
};

const DrawSpec DrawOutSpecs[4][2] =
{
    /* TopLeft     */ {{false, LeftSide,   BottomSide, RightSide,  TopSide,    true }, {true,  TopSide,    RightSide,  BottomSide, LeftSide,   true }},
    /* BottomLeft  */ {{true,  BottomSide, RightSide,  TopSide,    LeftSide,   true }, {false, LeftSide,   TopSide,    RightSide,  BottomSide, true }},
    /* TopRight    */ {{true,  TopSide,    LeftSide,   BottomSide, RightSide,  false}, {false, RightSide,  BottomSide, LeftSide,   TopSide,    false}},
    /* BottomRight */ {{false, RightSide,  TopSide,    LeftSide,   BottomSide, true }, {true,  BottomSide, LeftSide,   TopSide,    RightSide,  false}},
};

/*---------------------------------------------------------*\
| Whirl (Vixen Whirl partial classes)                       |
\*---------------------------------------------------------*/
class Whirl
{
public:
    /* IWhirl properties */
    bool                Enabled         = true;
    int                 X               = 0;
    int                 Y               = 0;
    int                 XOffset         = 0;
    int                 YOffset         = 0;
    int                 Width           = 0;
    int                 Height          = 0;
    int                 WhirlMode       = WmRecurrentWhirls;
    int                 TailLength      = 10;
    int                 StartLocation   = WsTopLeft;
    int                 WhirlDirection  = WdIn;
    int                 Rotation        = WrClockwise;
    bool                ReverseDraw     = false;
    int                 Spacing         = 2;
    int                 Thickness       = 2;
    bool                Show3D          = false;
    int                 ColorMode       = WcGradientOverTime;
    int                 BandLength      = 10;
    ColorGradient       LeftColor       = ColorGradient(Colors::Blue);
    ColorGradient       RightColor      = ColorGradient(Colors::Yellow);
    ColorGradient       TopColor        = ColorGradient(Colors::Red);
    ColorGradient       BottomColor     = ColorGradient(Colors::Green);
    ColorGradient       SingleColor     = ColorGradient(Colors::Red);
    std::vector<ColorGradient> ColorsList = {ColorGradient(Colors::Red), ColorGradient(Colors::White)};
    double              Intensity       = 1.0;
    int                 PauseAtEnd      = 0;

    /*-----------------------------------------------------*\
    | ResetPixelNumber                                      |
    \*-----------------------------------------------------*/
    void ResetPixelNumber()
    {
        if(_internalReverseDraw)
        {
            _numberOfPixelsToDraw = _totalNumberOfPixels - 1;
        }
        else
        {
            _numberOfPixelsToDraw = 0;
        }
    }

    /*-----------------------------------------------------*\
    | SetupRender                                           |
    \*-----------------------------------------------------*/
    void SetupRender(int numberOfFrames)
    {
        _internalReverseDraw = ReverseDraw;
        _drawingTail         = false;
        _numberOfFrames      = numberOfFrames;

        double framesAtEnd = (numberOfFrames * PauseAtEnd) / 100.0;

        if(WhirlMode != WmSymmetricalWhirls)
        {
            const PixelCountSpec* spec = nullptr;
            switch(StartLocation)
            {
                case WsTopLeft:     spec = Rotation == WrClockwise ? &SpecTopLeftCW     : &SpecTopLeftCCW;     break;
                case WsBottomLeft:  spec = Rotation == WrClockwise ? &SpecBottomLeftCW  : &SpecBottomLeftCCW;  break;
                case WsTopRight:    spec = Rotation == WrClockwise ? &SpecTopRightCW    : &SpecTopRightCCW;    break;
                case WsBottomRight: spec = Rotation == WrClockwise ? &SpecBottomRightCW : &SpecBottomRightCCW; break;
                default: break;
            }
            if(spec)
            {
                _totalNumberOfPixels = CalculateNumberOfPixels(*spec, 0, 0, Width, Height,
                                                               CalculateThickness(Thickness), CalculateSpacing(Spacing), true);
            }

            double numberOfPixels = _totalNumberOfPixels;
            if(WhirlDirection == WdInAndOut)
            {
                numberOfPixels = numberOfPixels * 2;
            }

            _pixelsToDrawPerFrame = numberOfPixels / (numberOfFrames - framesAtEnd);

            ResetPixelNumber();
        }
        else
        {
            _numberOfSymmetricRectangles = CalculateNumberOfRectangles(0, 0, Width, Height,
                                                                       CalculateThickness(Thickness), CalculateSpacing(Spacing));

            /*---------------------------------------------*\
            | Vixen divides by the rectangle count here and |
            | would throw when nothing fits; guard instead. |
            \*---------------------------------------------*/
            _framesPerRectangle = _numberOfSymmetricRectangles > 0
                                ? SatInt(numberOfFrames - framesAtEnd) / _numberOfSymmetricRectangles
                                : 0;

            if(WhirlDirection == WdInAndOut)
            {
                _framesPerRectangle = _framesPerRectangle / 2;
            }
        }
    }

    /*-----------------------------------------------------*\
    | RenderEffect                                          |
    \*-----------------------------------------------------*/
    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer, double intervalPos)
    {
        if(WhirlDirection == WdInAndOut && frame == _numberOfFrames / 2)
        {
            _internalReverseDraw = !ReverseDraw;
            ResetPixelNumber();
        }

        if(_internalReverseDraw)
        {
            _numberOfPixelsToDraw -= _pixelsToDrawPerFrame;
        }
        else
        {
            _numberOfPixelsToDraw += _pixelsToDrawPerFrame;
            if(_numberOfPixelsToDraw > _totalNumberOfPixels)
            {
                _numberOfPixelsToDraw = _totalNumberOfPixels;
            }
        }

        if(_numberOfPixelsToDraw >= _totalNumberOfPixels - CalculateThickness(Thickness))
        {
            _drawingTail = true;
        }

        _colorIndex     = 0;
        _bandPixelCount = 0;

        int thickness = CalculateThickness(Thickness);
        int spacing   = CalculateSpacing(Spacing);

        if(WhirlMode == WmSymmetricalWhirls)
        {
            /* Vixen would divide by zero here; draw every level instead */
            int rectangleLevels = _framesPerRectangle > 0 ? frame / _framesPerRectangle : _numberOfSymmetricRectangles;

            if(WhirlDirection == WdIn)
            {
                DrawWhirlSymmetricalIn(frameBuffer, 0, 0, Width, Height, thickness, spacing, intervalPos, rectangleLevels);
            }
            else if(WhirlDirection == WdOut)
            {
                DrawWhirlSymmetricalOut(frameBuffer, _vortexMetadata.LastX, _vortexMetadata.LastY,
                                        _vortexMetadata.LastWidth, _vortexMetadata.LastHeight,
                                        thickness, spacing, intervalPos, rectangleLevels);
            }
            else
            {
                if(frame < _numberOfFrames / 2)
                {
                    DrawWhirlSymmetricalIn(frameBuffer, 0, 0, Width, Height, thickness, spacing, intervalPos, rectangleLevels);
                }
                else
                {
                    rectangleLevels = _framesPerRectangle > 0
                                    ? _numberOfSymmetricRectangles - (frame - _numberOfFrames / 2) / _framesPerRectangle
                                    : 0;
                    if(rectangleLevels > 0)
                    {
                        DrawWhirlSymmetricalIn(frameBuffer, 0, 0, Width, Height, thickness, spacing, intervalPos, rectangleLevels);
                    }
                }
            }
        }
        else
        {
            /*---------------------------------------------*\
            | RenderEffectTopLeft/BottomLeft/TopRight/      |
            | BottomRight all follow the same dispatch:     |
            |  In:       Reverse ? Out : In                 |
            |  Out:      Reverse ? In  : Out                |
            |  In & Out: In                                 |
            \*---------------------------------------------*/
            int start = std::clamp(StartLocation, 0, 3);
            int rot   = Rotation == WrCounterClockwise ? 1 : 0;
            int n     = SatInt(_numberOfPixelsToDraw);

            bool drawOut = false;
            switch(WhirlDirection)
            {
                case WdIn:  drawOut = ReverseDraw;  break;
                case WdOut: drawOut = !ReverseDraw; break;
                default:    drawOut = false;        break;
            }

            if(drawOut)
            {
                const DrawSpec& d = DrawOutSpecs[start][rot];
                int w = _vortexMetadata.LastWidth;
                int h = _vortexMetadata.LastHeight;
                int off = d.positiveOffset ? spacing + thickness : -spacing - thickness;
                DrawOut(frameBuffer, _vortexMetadata.LastX, _vortexMetadata.LastY, w, h, n, thickness, spacing, intervalPos,
                        d.length1IsWidth ? w : h, d.length1IsWidth ? h : w, true,
                        SideFlag(d.s1), d.s1, SideFlag(d.s2), d.s2, SideFlag(d.s3), d.s3, SideFlag(d.s4), d.s4, off);
            }
            else
            {
                const DrawSpec& d = DrawInSpecs[start][rot];
                int off = d.positiveOffset ? thickness + spacing : -thickness - spacing;
                DrawIn(frameBuffer, 0, 0, Width, Height, n, thickness, spacing, intervalPos,
                       d.length1IsWidth ? Width : Height, d.length1IsWidth ? Height : Width,
                       d.s1, d.s2, d.s3, d.s4, off, true);
            }
        }
    }

private:
    /*-----------------------------------------------------*\
    | Render state                                          |
    \*-----------------------------------------------------*/
    int                 _numberOfFrames              = 0;
    double              _totalNumberOfPixels         = 0;
    bool                _drawingTail                 = false;
    double              _pixelsToDrawPerFrame        = 0;
    double              _numberOfPixelsToDraw        = 0;
    int                 _framesPerRectangle          = 0;
    int                 _numberOfSymmetricRectangles = 0;
    int                 _colorIndex                  = 0;
    int                 _bandPixelCount              = 0;
    bool                _internalReverseDraw         = false;
    WhirlVortexMetadata _vortexMetadata;

    bool SideFlag(WhirlpoolSideType side) const
    {
        switch(side)
        {
            case LeftSide:   return _vortexMetadata.DrawLeft;
            case RightSide:  return _vortexMetadata.DrawRight;
            case TopSide:    return _vortexMetadata.DrawTop;
            case BottomSide: return _vortexMetadata.DrawBottom;
        }
        return false;
    }

    /*-----------------------------------------------------*\
    | Percent-of-display-element helpers                    |
    \*-----------------------------------------------------*/
    int CalculateSpacing(int spacing) const
    {
        return (int)(spacing / 100.0 * std::max(Width, Height));
    }

    int CalculateThickness(int thickness) const
    {
        int whirlThickness = (int)(thickness / 100.0 * std::max(Width, Height));
        if(whirlThickness < 1) whirlThickness = 1;
        return whirlThickness;
    }

    int GetTailLength() const
    {
        int tailLength = (int)(TailLength / 100.0 * std::max(Width, Height));
        if(tailLength < 1) tailLength = 1;
        return tailLength;
    }

    int GetBandLength() const
    {
        int bandLength = (int)(BandLength / 100.0 * std::max(Width, Height));
        if(bandLength < 1) bandLength = 1;
        return bandLength;
    }

    /*-----------------------------------------------------*\
    | Colour                                                |
    \*-----------------------------------------------------*/
    Color ColorAtIndex(double intervalPos) const
    {
        /* Vixen indexes the list directly; an empty list would throw */
        if(_colorIndex < 0 || _colorIndex >= (int)ColorsList.size()) return Colors::Transparent;
        return ColorsList[_colorIndex].GetColorAt(intervalPos);
    }

    Color GetColor(WhirlpoolSideType side, double intervalPos, int whirlIndex, int totalNumberOfPixelsRemaining)
    {
        Color color = Colors::Transparent;

        switch(ColorMode)
        {
            case WcGradientOverTime:
                if(WhirlMode == WmMeteor)
                {
                    if(totalNumberOfPixelsRemaining <= GetTailLength())
                    {
                        double tailLength   = GetTailLength();
                        double tailInterval = (tailLength - totalNumberOfPixelsRemaining) / tailLength;
                        color = SingleColor.GetColorAt(tailInterval);
                    }
                }
                else
                {
                    color = SingleColor.GetColorAt(intervalPos);
                }
                break;
            case WcLegColors:
                switch(side)
                {
                    case LeftSide:   color = LeftColor.GetColorAt(intervalPos);   break;
                    case RightSide:  color = RightColor.GetColorAt(intervalPos);  break;
                    case TopSide:    color = TopColor.GetColorAt(intervalPos);    break;
                    case BottomSide: color = BottomColor.GetColorAt(intervalPos); break;
                }
                break;
            case WcBands:
                color = ColorAtIndex(intervalPos);
                UpdateSelectedColorBand();
                break;
            case WcRectangularRings:
                color = ColorAtIndex(intervalPos);
                break;
            default:
                break;
        }

        if(Show3D)
        {
            color = Get3DColor(whirlIndex, CalculateThickness(Thickness), color);
        }

        HSV hsv = HSV::FromRGB(color);
        hsv.V = hsv.V * Intensity;
        return hsv.ToRGB();
    }

    void UpdateColor()
    {
        if(ColorMode == WcRectangularRings)
        {
            _colorIndex++;
            if(_colorIndex > (int)ColorsList.size() - 1)
            {
                _colorIndex = 0;
            }
        }
    }

    static Color Get3DColor(int currentThicknessCounter, int whirlThickness, const Color& color)
    {
        HSV hsv = HSV::FromRGB(color);
        hsv.V *= (float)(whirlThickness - currentThicknessCounter) / whirlThickness;
        return hsv.ToRGB();
    }

    void UpdateSelectedColorBand()
    {
        if(ColorMode == WcBands)
        {
            _bandPixelCount++;
            if(_bandPixelCount >= GetBandLength())
            {
                _colorIndex++;
                if(_colorIndex > (int)ColorsList.size() - 1)
                {
                    _colorIndex = 0;
                }
                _bandPixelCount = 0;
            }
        }
    }

    /*-----------------------------------------------------*\
    | Whirl_CalculateMethods                                |
    \*-----------------------------------------------------*/
    static bool DoubleThickness(int length, int thickness)
    {
        return (length - 2 * thickness >= 0);
    }

    void SetFlags(const SideFlags& f)
    {
        _vortexMetadata.DrawLeft   = f.L;
        _vortexMetadata.DrawTop    = f.T;
        _vortexMetadata.DrawRight  = f.R;
        _vortexMetadata.DrawBottom = f.B;
    }

    void RecordEarlyExit(int x, int y, int width, int height, const SideFlags& f, int& numberOfPixels)
    {
        _vortexMetadata.LastWidth  = width;
        _vortexMetadata.LastHeight = height;
        numberOfPixels++;
        SetFlags(f);
        _vortexMetadata.LastX = x;
        _vortexMetadata.LastY = y;
    }

    int CalculateNumberOfPixels(const PixelCountSpec& spec, int x, int y, int width, int height, int thickness, int spacing, bool firstPass)
    {
        int numberOfPixels = 0;

        SetFlags({true, true, true, true});

        /* Along-first-leg and across lengths */
        int a = spec.firstIsWidth ? width  : height;
        int b = spec.firstIsWidth ? height : width;

        if(firstPass)
        {
            numberOfPixels += a - 1;
        }
        else
        {
            numberOfPixels += a + thickness + spacing - 1;
        }

        if(b - thickness >= thickness)
        {
            numberOfPixels += b - 1;

            if(a - thickness >= thickness && DoubleThickness(b, thickness))
            {
                numberOfPixels += a - 1;

                if(b - thickness - spacing >= thickness && DoubleThickness(a, thickness))
                {
                    numberOfPixels += b - thickness - spacing - 1;
                }
                else
                {
                    RecordEarlyExit(x, y, width, height, spec.else3, numberOfPixels);
                }
            }
            else
            {
                RecordEarlyExit(x, y, width, height, spec.else2, numberOfPixels);
            }
        }
        else
        {
            RecordEarlyExit(x, y, width, height, spec.else1, numberOfPixels);
        }

        width  -= 2 * (thickness + spacing);
        height -= 2 * (thickness + spacing);

        if(width >= thickness && height >= thickness)
        {
            numberOfPixels += CalculateNumberOfPixels(spec, x + thickness + spacing, y + thickness + spacing,
                                                      width, height, thickness, spacing, false);
        }
        else
        {
            _vortexMetadata.LastWidth  = width  + 2 * (thickness + spacing);
            _vortexMetadata.LastHeight = height + 2 * (thickness + spacing);

            if(_vortexMetadata.DrawLeft && _vortexMetadata.DrawBottom &&
               _vortexMetadata.DrawTop  && _vortexMetadata.DrawRight)
            {
                numberOfPixels++;
            }

            _vortexMetadata.LastX = x;
            _vortexMetadata.LastY = y;
        }

        return numberOfPixels;
    }

    int CalculateNumberOfRectangles(int x, int y, int width, int height, int thickness, int spacing)
    {
        int numberOfRectangles = 0;

        if(width >= thickness && height >= thickness)
        {
            numberOfRectangles = 1;

            width  -= 2 * (thickness + spacing);
            height -= 2 * (thickness + spacing);

            if(width >= thickness && height >= thickness)
            {
                x += thickness + spacing;
                y += thickness + spacing;
                numberOfRectangles += CalculateNumberOfRectangles(x, y, width, height, thickness, spacing);
            }
            else
            {
                _vortexMetadata.LastWidth  = width  + 2 * (thickness + spacing);
                _vortexMetadata.LastHeight = height + 2 * (thickness + spacing);
                _vortexMetadata.LastX = x;
                _vortexMetadata.LastY = y;
            }
        }

        return numberOfRectangles;
    }

    /*-----------------------------------------------------*\
    | Side drawing (Whirl.cs)                               |
    \*-----------------------------------------------------*/
    bool LeadingEdge(int length, int numberOfPixels, int thickness, int index) const
    {
        return numberOfPixels <= length - (thickness - index) ||
               (numberOfPixels <= length && _drawingTail);
    }

    void SetPixel(PixelFrameBuffer& frameBuffer, int x, int y, const Color& color, int totalNumberOfPixelsRemaining)
    {
        int xOffset = X + XOffset;
        int yOffset = Y + YOffset;

        if(WhirlMode == WmMeteor)
        {
            if(totalNumberOfPixelsRemaining <= GetTailLength())
            {
                frameBuffer.SetPixel(x + xOffset, y + yOffset, color);
            }
        }
        else
        {
            frameBuffer.SetPixel(x + xOffset, y + yOffset, color);
        }
    }

    int CalcNumPixels(int pixels, int numberOfPixels) const
    {
        if(_drawingTail && pixels + 1 == numberOfPixels)
        {
            return pixels + 1;
        }
        return pixels;
    }

    void DrawSide(WhirlpoolSideType side, PixelFrameBuffer& frameBuffer, int x, int y, int width, int height,
                  int thickness, int numberOfPixels, int maxNumberOfPixels, double intervalPos, int offset,
                  bool firstPass, int totalNumberOfPixelsRemaining)
    {
        int savedTotalNumberOfPixelsRemaining = totalNumberOfPixelsRemaining;

        int nextColorIndex     = 0;
        int nextBandPixelCount = 0;

        int colorIndex     = _colorIndex;
        int bandPixelCount = _bandPixelCount;

        for(int index = 0; index < thickness; index++)
        {
            _colorIndex     = colorIndex;
            _bandPixelCount = bandPixelCount;

            bool leadingEdge = LeadingEdge(CalcNumPixels(maxNumberOfPixels, numberOfPixels), numberOfPixels, thickness, index);

            if(!firstPass)
            {
                for(int cIndex = 0; cIndex < index; cIndex++)
                {
                    UpdateSelectedColorBand();
                }
            }

            totalNumberOfPixelsRemaining = savedTotalNumberOfPixelsRemaining;

            if(WhirlMode == WmMeteor && !leadingEdge)
            {
                DrawSidePixels(frameBuffer, side, x, y, offset, index, width, height, intervalPos,
                               totalNumberOfPixelsRemaining, firstPass, numberOfPixels);
            }
            else
            {
                int numOfPixels;
                if(_drawingTail)
                {
                    numOfPixels = CalcNumPixels(maxNumberOfPixels, numberOfPixels);
                }
                else
                {
                    numOfPixels = CalcNumPixels(maxNumberOfPixels, numberOfPixels) - index;
                }

                numOfPixels = std::min(numberOfPixels, numOfPixels);

                DrawSidePixels(frameBuffer, side, x, y, offset, index, width, height, intervalPos,
                               totalNumberOfPixelsRemaining, firstPass, numOfPixels);
            }

            if(index == 0)
            {
                nextColorIndex     = _colorIndex;
                nextBandPixelCount = _bandPixelCount;
            }
        }

        _colorIndex     = nextColorIndex;
        _bandPixelCount = nextBandPixelCount;
    }

    void GetPixelPosition(int rotation, WhirlpoolSideType side, int x, int y, int pixel, int offset, int index,
                          int width, int /*height*/, int& xPos, int& yPos) const
    {
        xPos = 0;
        yPos = 0;

        if((WhirlDirection == WdOut && !_internalReverseDraw) ||
           (WhirlDirection == WdIn && ReverseDraw))
        {
            rotation = rotation == WrClockwise ? WrCounterClockwise : WrClockwise;
        }

        if(rotation == WrCounterClockwise)
        {
            switch(side)
            {
                case BottomSide:
                    xPos = (x + pixel) + offset;
                    yPos = y + index;
                    break;
                case LeftSide:
                    xPos = x + index;
                    yPos = Height - 1 - (y + pixel + offset);
                    break;
                case RightSide:
                    xPos = x + width - 1 - index;
                    yPos = pixel + y + offset;
                    break;
                case TopSide:
                    xPos = Width - 1 - x - pixel + offset;
                    yPos = Height - 1 - y - index;
                    break;
            }
        }
        else
        {
            switch(side)
            {
                case BottomSide:
                    xPos = Width - 1 - (x + pixel) + offset;
                    yPos = y + index;
                    break;
                case LeftSide:
                    xPos = x + index;
                    yPos = (y + pixel) + offset;
                    break;
                case RightSide:
                    xPos = x + width - 1 - index;
                    yPos = Height - 1 - (y + pixel) + offset;
                    break;
                case TopSide:
                    xPos = x + pixel + offset;
                    yPos = Height - 1 - y - index;
                    break;
            }
        }
    }

    int DrawSidePixels(PixelFrameBuffer& frameBuffer, WhirlpoolSideType side, int x, int y, int offset, int index,
                       int width, int height, double intervalPos, int totalNumberOfPixelsRemaining, bool firstPass,
                       int numOfPixels)
    {
        for(int pixel = (firstPass || WhirlMode == WmMeteor) ? 0 : index; pixel < numOfPixels; pixel++)
        {
            int xPos, yPos;
            GetPixelPosition(Rotation, side, x, y, pixel, offset, index, width, height, xPos, yPos);

            Color color = GetColor(side, intervalPos, index, totalNumberOfPixelsRemaining);

            SetPixel(frameBuffer, xPos, yPos, color, totalNumberOfPixelsRemaining);

            totalNumberOfPixelsRemaining--;
        }
        return totalNumberOfPixelsRemaining;
    }

    /*-----------------------------------------------------*\
    | Whirl_DrawInMethods                                   |
    \*-----------------------------------------------------*/
    void DrawIn(PixelFrameBuffer& frameBuffer, int x, int y, int width, int height, int numberOfPixels,
                int thickness, int spacing, double intervalPos, int length1, int length2,
                WhirlpoolSideType draw1, WhirlpoolSideType draw2, WhirlpoolSideType draw3, WhirlpoolSideType draw4,
                int offset, bool firstPass)
    {
        int length;
        int lengthOffset;

        if(firstPass)
        {
            length       = length1 - 1;
            lengthOffset = 0;
        }
        else
        {
            length       = length1 + thickness + spacing - 1;
            lengthOffset = offset;
        }

        DrawSide(draw1, frameBuffer, x, y, width, height, thickness,
                 std::min(CalcNumPixels(length, numberOfPixels), numberOfPixels),
                 length, intervalPos, lengthOffset, firstPass, numberOfPixels);

        numberOfPixels -= std::min(CalcNumPixels(length, numberOfPixels), numberOfPixels);

        if(numberOfPixels > 0)
        {
            DrawSide(draw2, frameBuffer, x, y, width, height, thickness,
                     std::min(CalcNumPixels(length2 - 1, numberOfPixels), numberOfPixels),
                     length2 - 1, intervalPos, 0, false, numberOfPixels);

            numberOfPixels -= std::min(CalcNumPixels(length2 - 1, numberOfPixels), numberOfPixels);

            if(numberOfPixels > 0)
            {
                DrawSide(draw3, frameBuffer, x, y, width, height, thickness,
                         std::min(CalcNumPixels(length1 - 1, numberOfPixels), numberOfPixels),
                         length1 - 1, intervalPos, 0, false, numberOfPixels);

                numberOfPixels -= std::min(CalcNumPixels(length1 - 1, numberOfPixels), numberOfPixels);

                if(numberOfPixels > 0)
                {
                    DrawSide(draw4, frameBuffer, x, y, width, height, thickness,
                             std::min(CalcNumPixels(length2 - thickness - spacing - 1, numberOfPixels), numberOfPixels),
                             length2 - thickness - spacing - 1, intervalPos, 0, false, numberOfPixels);

                    numberOfPixels -= std::min(CalcNumPixels(length2 - thickness - spacing - 1, numberOfPixels), numberOfPixels);

                    width   -= 2 * (thickness + spacing);
                    height  -= 2 * (thickness + spacing);
                    length1 -= 2 * (thickness + spacing);
                    length2 -= 2 * (thickness + spacing);

                    if(width >= thickness && height >= thickness)
                    {
                        UpdateColor();

                        DrawIn(frameBuffer, x + thickness + spacing, y + thickness + spacing, width, height,
                               numberOfPixels, thickness, spacing, intervalPos, length1, length2,
                               draw1, draw2, draw3, draw4, offset, false);
                    }
                }
            }
        }
    }

    /*-----------------------------------------------------*\
    | Whirl_DrawOutMethods                                  |
    \*-----------------------------------------------------*/
    void DrawOut(PixelFrameBuffer& frameBuffer, int x, int y, int width, int height, int numberOfPixels,
                 int thickness, int spacing, double intervalPos, int length1, int length2, bool firstPass,
                 bool flag1, WhirlpoolSideType draw1, bool flag2, WhirlpoolSideType draw2,
                 bool flag3, WhirlpoolSideType draw3, bool flag4, WhirlpoolSideType draw4, int offset)
    {
        if(flag1)
        {
            DrawSide(draw1, frameBuffer, x, y, width, height, thickness,
                     std::min(length1 - thickness - spacing - 1, numberOfPixels),
                     length1 - thickness - spacing - 1, intervalPos, offset, firstPass, numberOfPixels);
            numberOfPixels -= std::min(length1 - thickness - spacing - 1, numberOfPixels);
        }

        if(numberOfPixels > 0)
        {
            if(flag2)
            {
                DrawSide(draw2, frameBuffer, x, y, width, height, thickness,
                         std::min(length2 - 1, numberOfPixels),
                         length2 - 1, intervalPos, 0, firstPass && !flag1, numberOfPixels);
                numberOfPixels -= std::min(length2 - 1, numberOfPixels);
            }

            if(numberOfPixels > 0)
            {
                if(flag3)
                {
                    DrawSide(draw3, frameBuffer, x, y, width, height, thickness,
                             std::min(length1 - 1, numberOfPixels),
                             length1 - 1, intervalPos, 0, firstPass && !flag1 && !flag2, numberOfPixels);
                    numberOfPixels -= std::min(length1 - 1, numberOfPixels);
                }

                if(numberOfPixels > 0)
                {
                    if(flag4)
                    {
                        DrawSide(draw4, frameBuffer, x, y, width, height, thickness,
                                 std::min(numberOfPixels, length2 + thickness + spacing - 1),
                                 length2 + thickness + spacing - 1, intervalPos, 0,
                                 firstPass && !flag1 && !flag2 && !flag3, numberOfPixels);
                        numberOfPixels -= std::min(numberOfPixels, length2 + thickness + spacing - 1);
                    }
                }

                if(numberOfPixels > 0)
                {
                    width   += 2 * (thickness + spacing);
                    height  += 2 * (thickness + spacing);
                    length1 += 2 * (thickness + spacing);
                    length2 += 2 * (thickness + spacing);

                    if(width <= Width && height <= Height)
                    {
                        UpdateColor();

                        DrawOut(frameBuffer, x - thickness - spacing, y - thickness - spacing, width, height,
                                numberOfPixels, thickness, spacing, intervalPos, length1, length2, false,
                                true, draw1, true, draw2, true, draw3, true, draw4, offset);
                    }
                }
            }
        }
    }

    /*-----------------------------------------------------*\
    | Whirl_ConcentricDrawMethods                           |
    \*-----------------------------------------------------*/
    void DrawSideSymmetryWhirl(PixelFrameBuffer& frameBuffer, int x, int y, int width, int thickness,
                               double intervalPos, int length, WhirlpoolSideType side)
    {
        int colorIndex     = _colorIndex;
        int bandPixelCount = _bandPixelCount;

        int nextColorIndex     = 0;
        int nextBandPixelCount = 0;

        for(int index = 0; index < thickness; index++)
        {
            _colorIndex     = colorIndex;
            _bandPixelCount = bandPixelCount;

            for(int cIndex = 0; cIndex < index; cIndex++)
            {
                UpdateSelectedColorBand();
            }

            for(int pixel = index; pixel < length - index - 1; pixel++)
            {
                Color color = GetColor(side, intervalPos, index, 0);

                int xPos, yPos;
                GetSymmetricalPixelPosition(side, x, y, pixel, index, width, xPos, yPos);

                SetPixel(frameBuffer, xPos, yPos, color, 0);
            }

            if(index == 0)
            {
                nextColorIndex     = _colorIndex;
                nextBandPixelCount = _bandPixelCount;
            }
        }

        _colorIndex     = nextColorIndex;
        _bandPixelCount = nextBandPixelCount;
    }

    void GetSymmetricalPixelPosition(WhirlpoolSideType side, int x, int y, int pixel, int index, int width,
                                     int& xPos, int& yPos) const
    {
        xPos = 0;
        yPos = 0;

        switch(side)
        {
            case BottomSide:
                xPos = x + pixel;
                yPos = y + index;
                break;
            case TopSide:
                xPos = Width - 1 - x - pixel;
                yPos = Height - 1 - y - index;
                break;
            case LeftSide:
                xPos = x + index;
                yPos = Height - 1 - (y + pixel);
                break;
            case RightSide:
                xPos = x + width - 1 - index;
                yPos = y + pixel;
                break;
        }
    }

    void DrawSymmetricalSides(PixelFrameBuffer& frameBuffer, int x, int y, int width, int height, int thickness, double intervalPos)
    {
        DrawSideSymmetryWhirl(frameBuffer, x, y, width, thickness, intervalPos, height, LeftSide);
        DrawSideSymmetryWhirl(frameBuffer, x, y, width, thickness, intervalPos, width,  BottomSide);
        DrawSideSymmetryWhirl(frameBuffer, x, y, width, thickness, intervalPos, height, RightSide);
        DrawSideSymmetryWhirl(frameBuffer, x, y, width, thickness, intervalPos, width,  TopSide);
    }

    void DrawWhirlSymmetricalOut(PixelFrameBuffer& frameBuffer, int x, int y, int width, int height,
                                 int thickness, int spacing, double intervalPos, int levels)
    {
        DrawSymmetricalSides(frameBuffer, x, y, width, height, thickness, intervalPos);

        width  += 2 * (thickness + spacing);
        height += 2 * (thickness + spacing);

        if(width <= Width && height <= Height && levels > 0)
        {
            UpdateColor();
            levels = levels - 1;
            DrawWhirlSymmetricalOut(frameBuffer, x - thickness - spacing, y - thickness - spacing,
                                    width, height, thickness, spacing, intervalPos, levels);
        }
    }

    void DrawWhirlSymmetricalIn(PixelFrameBuffer& frameBuffer, int x, int y, int width, int height,
                                int thickness, int spacing, double intervalPos, int levels)
    {
        DrawSymmetricalSides(frameBuffer, x, y, width, height, thickness, intervalPos);

        width  -= 2 * (thickness + spacing);
        height -= 2 * (thickness + spacing);

        if(width >= thickness && height >= thickness && levels > 0)
        {
            UpdateColor();
            levels = levels - 1;
            DrawWhirlSymmetricalIn(frameBuffer, x + thickness + spacing, y + thickness + spacing,
                                   width, height, thickness, spacing, intervalPos, levels);
        }
    }
};

/*---------------------------------------------------------*\
| Shared whirl configuration properties. Vixen shows the    |
| same set on the effect (Whirl Configuration / Color) and  |
| on each item of the Whirls collection.                    |
\*---------------------------------------------------------*/
int EffectiveColorMode(const PropertyBag& b)
{
    /* Vixen's WhirlMode setter forces Single Color for Meteor */
    return b.I("WhirlMode") == WmMeteor ? (int)WcGradientOverTime : b.I("ColorMode");
}

void ColorProperties(PropertySchema& s, const std::string& cat)
{
    PropDesc& cm = s.Enum("ColorMode", "Color Mode", cat, WcGradientOverTime, ColorModeNames());
    cm.description = "Controls how color is applied to the whirlpool.";
    cm.visible = [](const PropertyBag& b) { return b.I("WhirlMode") != WmMeteor; };

    PropDesc& sc = s.Gradient("SingleColor", "Color", cat, ColorGradient(Colors::Red));
    sc.description = "Controls the color of the whirl.";
    sc.visible = [](const PropertyBag& b) { return EffectiveColorMode(b) == WcGradientOverTime; };

    PropDesc& bl = s.Int("BandLength", "Band Length", cat, 10, 1, 100);
    bl.description = "Controls the length of the whirlpool color bands as a percentage of the display element.";
    bl.visible = [](const PropertyBag& b) { return EffectiveColorMode(b) == WcBands; };

    PropDesc& cl = s.GradientList("Colors", "Colors", cat, {ColorGradient(Colors::Red), ColorGradient(Colors::White)});
    cl.description = "Controls the color of the whirls.";
    cl.visible = [](const PropertyBag& b)
    {
        int m = EffectiveColorMode(b);
        return m == WcRectangularRings || m == WcBands;
    };

    auto legs = [](const PropertyBag& b) { return EffectiveColorMode(b) == WcLegColors; };

    PropDesc& lc = s.Gradient("LeftColor", "Left Color", cat, ColorGradient(Colors::Blue));
    lc.description = "Controls the color of the left portion of the whirls.";
    lc.visible = legs;

    PropDesc& rc = s.Gradient("RightColor", "Right Color", cat, ColorGradient(Colors::Yellow));
    rc.description = "Controls the color of the right portion of the whirls.";
    rc.visible = legs;

    PropDesc& tc = s.Gradient("TopColor", "Top Color", cat, ColorGradient(Colors::Red));
    tc.description = "Controls the color of the top portion of the whirls.";
    tc.visible = legs;

    PropDesc& bc = s.Gradient("BottomColor", "Bottom Color", cat, ColorGradient(Colors::Green));
    bc.description = "Controls the color of the bottom portion of the whirls.";
    bc.visible = legs;
}

/*---------------------------------------------------------*\
| Whirl item schema (Vixen Whirl browsable properties, with |
| its own categories and ordering)                          |
\*---------------------------------------------------------*/
void WhirlItemSchema(PropertySchema& s)
{
    const std::string cfg   = "Configuration";
    const std::string whirl = "Whirl Configuration";

    s.Bool("Enabled", "Enabled", cfg, true).description =
        "Determines if the whirl is displayed.  This setting is helpful in determining which whirl is being configured.";

    s.Enum("WhirlMode", "Whirl Mode", whirl, WmRecurrentWhirls, ModeNames()).description =
        "Determines if the whirls are drawn as continous rings, concentric rings, or as a meteor travelling the whirlpool path.";

    PropDesc& tl = s.Int("TailLength", "Tail Length", whirl, 10, 1, 100);
    tl.description = "Determines the length of the meteor as percentage of the display element.";
    tl.visible = [](const PropertyBag& b) { return b.I("WhirlMode") == WmMeteor; };

    auto notSymmetrical = [](const PropertyBag& b) { return b.I("WhirlMode") != WmSymmetricalWhirls; };

    PropDesc& ro = s.Enum("Rotation", "Rotation", cfg, WrClockwise, RotationNames());
    ro.description = "Configures the direction of rotation (Clockwise vs Counter Clockwise) that the whirls are drawn.";
    ro.visible = notSymmetrical;

    PropDesc& sl = s.Enum("StartLocation", "Start Location", cfg, WsTopLeft, StartLocationNames());
    sl.description = "Controls  the corner of the matrix where the whirls start from.";
    sl.visible = notSymmetrical;

    s.Enum("WhirlDirection", "Direction", cfg, WdIn, DirectionNames()).description =
        "Controls whether the whirls are drawn moving In, Out, or In and Out.";

    s.Int("Spacing", "Spacing", cfg, 2, 0, 100).description =
        "Controls the amount of blank area between each whirl as a percentage of the display element.";

    s.Int("Thickness", "Thickness", cfg, 2, 1, 100).description =
        "Controls the thickness of the whirl as a percentage of the display element.";

    PropDesc& rd = s.Bool("ReverseDraw", "Reverse Draw", whirl, false);
    rd.description = "Reverses the drawing of the whirl.";
    rd.visible = notSymmetrical;

    PropDesc& s3 = s.Bool("Show3D", "3D", whirl, false);
    s3.description = "Adds a 3D effect to whirls.";
    s3.visible = [](const PropertyBag& b) { return b.I("Thickness") > 1; };

    ColorProperties(s, cfg);
}

}

/*---------------------------------------------------------*\
| Whirlpool effect                                          |
\*---------------------------------------------------------*/
class FxWhirlpool : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        /*-------------------------------------------------*\
        | String Setup                                      |
        \*-------------------------------------------------*/
        AddSetupProperties(s, StringOrientation::Vertical, true);

        PropDesc& rsf = s.Int("RenderScaleFactor", "Render Scale Factor", "Setup", 1, 1, 10);
        rsf.description = "Controls the fidelity of the location based marquee rendering.";
        rsf.visible = [](const PropertyBag& b) { return b.Has("TargetPositioning") && b.I("TargetPositioning") == 1; };

        /*-------------------------------------------------*\
        | Grid Panels                                       |
        \*-------------------------------------------------*/
        const std::string grid = "Grid Panels";
        auto multiPanel = [](const PropertyBag& b) { return b.I("Rows") > 1 || b.I("Columns") > 1; };

        s.Int("Columns", "Columns", grid, 1, 1, 10).description = "Controls the number of columns of whirlpools on the prop.";
        s.Int("Rows", "Rows", grid, 1, 1, 10).description = "Controls the number of rows of whirlpools on the prop.";

        PropDesc& ps = s.Int("PanelSpacing", "Panel Spacing", grid, 0, 0, 100);
        ps.description = "Controls the spacing between the whirlpool panels on the display element as a percentage of the display element.";
        ps.visible = multiPanel;

        PropDesc& ic = s.Bool("IndividualConfiguration", "Individual Configuration", grid, false);
        ic.description = "Enables each individual whirlpool to be configured separately.";
        ic.visible = multiPanel;

        /*-------------------------------------------------*\
        | Whirl Configuration                               |
        \*-------------------------------------------------*/
        const std::string wc = "Whirl Configuration";
        auto notSymmetrical = [](const PropertyBag& b) { return b.I("WhirlMode") != WmSymmetricalWhirls; };

        s.Enum("WhirlMode", "Whirl Mode", wc, WmRecurrentWhirls, ModeNames()).description =
            "Determines if the whirls are drawn as continous rings, concentric rings, or as a meteor travelling the whirlpool path.";

        PropDesc& tl = s.Int("TailLength", "Tail Length", wc, 10, 1, 100);
        tl.description = "Determines the length of the meteor as percentage of the display element.";
        tl.visible = [](const PropertyBag& b) { return b.I("WhirlMode") == WmMeteor; };

        PropDesc& ro = s.Enum("Rotation", "Rotation", wc, WrClockwise, RotationNames());
        ro.description = "Configures the direction of rotation (Clockwise vs Counter Clockwise) that the whirls are drawn.";
        ro.visible = notSymmetrical;

        PropDesc& sl = s.Enum("StartLocation", "Start Location", wc, WsTopLeft, StartLocationNames());
        sl.description = "Controls  the corner of the matrix where the whirls start from.";
        sl.visible = notSymmetrical;

        s.Enum("WhirlDirection", "Direction", wc, WdIn, DirectionNames()).description =
            "Controls whether the whirls are drawn moving In, Out, or In and Out.";

        PropDesc& inv = s.Bool("Inverted", "Reverse Draw", wc, false);
        inv.description = "Reverses the drawing of the whirl.";
        inv.visible = notSymmetrical;

        s.Int("Spacing", "Spacing", wc, 2, 0, 100).description =
            "Controls the amount of blank area between each whirl as a percentage of the display element.";

        s.Int("Thickness", "Thickness", wc, 2, 1, 100).description =
            "Controls the thickness of the whirl as a percentage of the display element.";

        PropDesc& s3 = s.Bool("Show3D", "3D", wc, false);
        s3.description = "Adds a 3D effect to whirls.";
        s3.visible = [](const PropertyBag& b) { return b.I("Thickness") > 1; };

        /*-------------------------------------------------*\
        | Whirls collection                                 |
        \*-------------------------------------------------*/
        PropDesc& wl = s.ObjectList("Whirls", "Whirls", "Whirls", "Whirl", WhirlItemSchema);
        wl.description = "Whirls";
        wl.visible = [](const PropertyBag& b) { return b.B("IndividualConfiguration"); };
        {
            /* WhirlpoolData starts with one WhirlData */
            auto sub = std::make_shared<PropertySchema>();
            WhirlItemSchema(*sub);
            BagList def;
            def.items.push_back(std::make_shared<PropertyBag>(sub));
            wl.def = def;
        }

        /*-------------------------------------------------*\
        | Configuration                                     |
        \*-------------------------------------------------*/
        s.Int("Iterations", "Iterations", "Configuration", 1, 1, 10).description =
            "Determines how many times the whirls are drawn during the effect duration.";
        s.Int("PauseAtEnd", "Pause At End", "Configuration", 5, 0, 100).description =
            "Determines the percentage of the effect's duration that the completed whirls will be displayed.";

        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        s.Int("XScale", "X-Scale", "Movement", 100, 1, 100).description = "Determines the size of the whirlpool along the x-axis.";
        s.Int("YScale", "Y-Scale", "Movement", 100, 1, 100).description = "Determines the size of the whirlpool along the y-axis.";
        s.CurveP("YOffsetCurve", "Vertical Offset", "Movement", Curve(50.0)).description =
            "Controls the position of the whirlpool on the display element in the Y axis.";
        s.CurveP("XOffsetCurve", "Horizontal Offset", "Movement", Curve(50.0)).description =
            "Controls the position of the whirlpool on the display element in the X axis.";

        /*-------------------------------------------------*\
        | Color                                             |
        \*-------------------------------------------------*/
        ColorProperties(s, "Color");

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("LevelCurve", "Brightness", "Brightness", Curve(100.0)).description = "Controls the brightness of the effect.";

        /*-------------------------------------------------*\
        | Vixen's effect-level setters copy each value to   |
        | every whirl (UpdateWhirlMode and friends), so the |
        | whirls mirror the effect until edited one by one. |
        \*-------------------------------------------------*/
        PropertySchema item;
        WhirlItemSchema(item);
        for(PropDesc& d : s.props)
        {
            if(d.key == "Whirls" || !item.Find(d.key)) continue;
            const std::string key = d.key;
            d.onChanged = [key](PropertyBag& b, const PropValue&)
            {
                BagList list = b.L("Whirls");
                for(BagPtr& w : list.items)
                {
                    if(!w) continue;
                    auto copy = std::make_shared<PropertyBag>(w->Clone());
                    copy->Set(key, b.Get(key));
                    w = copy;
                }
                b.Set("Whirls", list);
            };
        }
    }

protected:
    std::vector<Whirl>  Whirls;
    int                 renderScaleFactor = 1;
    int                 bufWi = 0;
    int                 bufHt = 0;
    int                 scaledBufferWi = 0;
    int                 scaledBufferHt = 0;
    int                 numberOfFramesPerIteration = 0;
    int                 iterationFrame = 0;

    bool IsLocations() const { return Positioning == TargetPositioning::Locations; }

    /*-----------------------------------------------------*\
    | Whirl from a property bag (the effect's own shared    |
    | settings, or one Whirls collection item)              |
    \*-----------------------------------------------------*/
    static Whirl WhirlFromBag(const PropertyBag& b, bool item)
    {
        Whirl w;
        w.Enabled        = item ? b.B("Enabled") : true;
        w.WhirlMode      = b.I("WhirlMode");
        w.TailLength     = b.I("TailLength");
        w.StartLocation  = b.I("StartLocation");
        w.WhirlDirection = b.I("WhirlDirection");
        w.Rotation       = b.I("Rotation");
        w.ReverseDraw    = item ? b.B("ReverseDraw") : b.B("Inverted");
        w.Spacing        = b.I("Spacing");
        w.Thickness      = b.I("Thickness");
        w.Show3D         = b.B("Show3D");
        w.ColorMode      = EffectiveColorMode(b);
        w.BandLength     = b.I("BandLength");
        w.SingleColor    = b.G("SingleColor");
        w.ColorsList     = b.GL("Colors");
        w.LeftColor      = b.G("LeftColor");
        w.RightColor     = b.G("RightColor");
        w.TopColor       = b.G("TopColor");
        w.BottomColor    = b.G("BottomColor");
        return w;
    }

    int GetPanelSpacing() const
    {
        return (int)(P->I("PanelSpacing") / 100.0 * std::max(BufferWi, BufferHt));
    }

    /*-----------------------------------------------------*\
    | UpdateGridPanels                                      |
    \*-----------------------------------------------------*/
    void UpdateGridPanels()
    {
        int rows    = std::max(1, P->I("Rows"));
        int columns = std::max(1, P->I("Columns"));
        int panels  = rows * columns;

        Whirls.clear();
        if(P->B("IndividualConfiguration"))
        {
            for(const BagPtr& b : P->L("Whirls").items)
            {
                if(!b) continue;
                if((int)Whirls.size() >= panels) break;
                Whirls.push_back(WhirlFromBag(*b, true));
            }
        }

        /* Grow by cloning the last whirl, as Vixen does */
        while((int)Whirls.size() < panels)
        {
            if(!Whirls.empty()) Whirls.push_back(Whirls.back());
            else                Whirls.push_back(WhirlFromBag(*P, false));
        }

        int panelWidth  = (scaledBufferWi - columns * GetPanelSpacing()) / columns;
        int panelHeight = (scaledBufferHt - rows * GetPanelSpacing()) / rows;

        int cellIndex = 0;
        for(int r = 0; r < rows; r++)
        {
            for(int c = 0; c < columns; c++)
            {
                Whirls[cellIndex].Width  = panelWidth;
                Whirls[cellIndex].Height = panelHeight;
                Whirls[cellIndex].X      = c * panelWidth + GetPanelSpacing() * c;
                Whirls[cellIndex].Y      = r * panelHeight + GetPanelSpacing() * r;
                cellIndex++;
            }
        }
    }

    int CalculateXOffset(double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(P->Cv("XOffsetCurve").GetValue(intervalPos),
                                                   (int)(bufWi / 2.0), (int)(-bufWi / 2.0)));
    }

    int CalculateYOffset(double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(P->Cv("YOffsetCurve").GetValue(intervalPos),
                                                   (int)(bufHt / 2.0), (int)(-bufHt / 2.0)));
    }

    /*-----------------------------------------------------*\
    | SetupRender                                           |
    \*-----------------------------------------------------*/
    void SetupRender() override
    {
        renderScaleFactor = std::max(1, P->I("RenderScaleFactor"));

        if(IsLocations())
        {
            bufWi = BufferWi / renderScaleFactor;
            bufHt = BufferHt / renderScaleFactor;
            if(BufferHt % renderScaleFactor != 0) bufHt++;
            if(BufferWi % renderScaleFactor != 0) bufWi++;
        }
        else
        {
            bufWi = BufferWi;
            bufHt = BufferHt;
        }

        scaledBufferWi = bufWi * P->I("XScale") / 100;
        scaledBufferHt = bufHt * P->I("YScale") / 100;

        UpdateGridPanels();

        iterationFrame = 0;

        int numberOfFrames = GetNumberFrames();
        numberOfFramesPerIteration = numberOfFrames / std::max(1, P->I("Iterations"));

        int pauseAtEnd = P->I("PauseAtEnd");
        for(Whirl& whirl : Whirls)
        {
            whirl.PauseAtEnd = pauseAtEnd;
            whirl.SetupRender(numberOfFramesPerIteration);
        }
    }

    /*-----------------------------------------------------*\
    | Vixen Whirlpool.RenderEffect                          |
    \*-----------------------------------------------------*/
    void RenderWhirls(int frame, PixelFrameBuffer& frameBuffer)
    {
        iterationFrame++;

        if(iterationFrame > numberOfFramesPerIteration)
        {
            iterationFrame = 0;
            for(Whirl& whirl : Whirls)
            {
                whirl.ResetPixelNumber();
            }
        }

        double intervalPos       = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100.0;

        double level = P->Cv("LevelCurve").GetValue(GetEffectTimeIntervalPosition(frame) * 100) / 100;

        for(Whirl& whirl : Whirls)
        {
            if(whirl.Enabled)
            {
                whirl.XOffset   = CalculateXOffset(intervalPosFactor);
                whirl.YOffset   = CalculateYOffset(intervalPosFactor);
                whirl.Intensity = level;
                whirl.RenderEffect(iterationFrame, frameBuffer, intervalPos);
            }
        }
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        if(!IsLocations())
        {
            RenderWhirls(frame, frameBuffer);
            return;
        }

        /*-------------------------------------------------*\
        | RenderEffectByLocation: render into a virtual     |
        | buffer reduced by the scale factor, then sample   |
        | it for each location pixel. The framework buffer  |
        | is already flipped and offset like Vixen's        |
        | UpdateFrameBufferForLocationPixel coordinates.    |
        \*-------------------------------------------------*/
        PixelFrameBuffer virtualFrameBuffer(bufWi, bufHt);
        RenderWhirls(frame, virtualFrameBuffer);

        for(int x = 0; x < BufferWi; x++)
        {
            for(int y = 0; y < BufferHt; y++)
            {
                frameBuffer.SetPixel(x, y, virtualFrameBuffer.GetColorAt(x / renderScaleFactor, y / renderScaleFactor));
            }
        }
    }

    void CleanUpRender() override
    {
        Whirls.clear();
    }
};

SEQ_REGISTER_EFFECT(FxWhirlpool, "Whirlpool", "Whirlpool", "Pixel Lighting", 70, 150, 220,
                    "Applies a Whirlpool like effect to pixel display elements.")

}
