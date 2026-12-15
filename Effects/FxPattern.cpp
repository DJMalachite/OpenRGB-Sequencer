/*---------------------------------------------------------*\
| Pattern                                                   |
|   Ported from Vixen 3 Pattern module (originally Weave).  |
|   Draws a small repeating tile (a basket weave or a brick |
|   wall), then scrolls, expands, compresses and rotates    |
|   it across the display element.                          |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include <algorithm>
#include <cmath>
#include <memory>
#include "EffectBase.h"

namespace Seq
{

namespace
{

enum class PatternTypes { Weave = 0, Brick = 1 };

enum class WeaveDirection
{
    Up = 0,
    Down,
    Expand,
    Compress,
    Left,
    Right,
    HorizontalExpand,
    HorizontalCompress,
    CenterCompress,
    CenterExpand
};

const std::vector<std::string>& WeaveDirectionNames()
{
    static const std::vector<std::string> n =
    {
        "Moves Up", "Moves Down", "Vertical Expands", "Vertical Compress", "Moves Left", "Moves Right",
        "Horizontal Expand", "Horizontal Compress", "Center Compress", "Center Expand"
    };
    return n;
}

/*---------------------------------------------------------*\
| System.Windows.Media.RotateTransform(angle, cx, cy)       |
| applied to a point.                                       |
\*---------------------------------------------------------*/
void RotateAt(double angle, double cx, double cy, double& x, double& y)
{
    double rad = std::fmod(angle, 360.0) * (PI / 180.0);
    double s   = std::sin(rad);
    double c   = std::cos(rad);
    double ox  = cx * (1.0 - c) + cy * s;
    double oy  = cy * (1.0 - c) - cx * s;
    double nx  = x * c - y * s + ox;
    double ny  = x * s + y * c + oy;
    x = nx;
    y = ny;
}

}

class FxPattern : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        auto isWeave = [](const PropertyBag& b) { return b.I("PatternType") == (int)PatternTypes::Weave; };
        auto isBrick = [](const PropertyBag& b) { return b.I("PatternType") == (int)PatternTypes::Brick; };

        /*-------------------------------------------------*\
        | Configuration                                     |
        \*-------------------------------------------------*/
        s.Enum("PatternType", "Pattern Type", "Configuration", (int)PatternTypes::Weave, {"Weave", "Brick"})
            .description = "Selects the pattern (Weave or Brick) to animate.";
        s.Enum("Direction", "Direction", "Configuration", (int)WeaveDirection::Up, WeaveDirectionNames())
            .description = "Controls the direction of movement of the pattern.";
        s.CurveP("RotationAngle", "Rotation", "Configuration", Curve(50.0)).description =
            "Controls the rotation of the pattern. 100 = 180 degrees anticlockwise rotation, 0 = 180 degrees clockwise rotation.";
        s.CurveP("SpeedCurve", "Speed", "Configuration", Curve(10.0)).description =
            "Controls the speed of movement of the pattern.";
        s.Bool("Highlight", "Highlight", "Configuration", false).description =
            "Controls whether a white highlight is added to the pattern colour bars and bricks.";
        PropDesc& hp = s.Int("HighlightPercentage", "Highlight %", "Configuration", 5, 1, 100);
        hp.description = "Controls the percentage of the bar that is highlighted.";
        hp.visible = [](const PropertyBag& b)
        {
            return b.B("Highlight") && b.Has("TargetPositioning") && b.I("TargetPositioning") == (int)TargetPositioning::Locations;
        };
        s.Bool("Show3D", "3D", "Configuration", false).description = "Adds a 3D effect.";

        PropDesc& adv = s.Bool("AdvancedSizing", "Advanced Sizing", "Configuration", false);
        adv.description = "Allows the horizontal and vertical weave bar thickness and spacing to be configured independently.";
        adv.visible = isWeave;
        /* Pattern.AdvancedSizing setter: enabling copies the simple sizes across */
        adv.onChanged = [](PropertyBag& b, const PropValue&)
        {
            if(!b.B("AdvancedSizing")) return;
            b.Set("WeaveVerticalSpacing", b.I("WeaveSpacing"));
            b.Set("WeaveVerticalThickness", b.I("WeaveThickness"));
            b.Set("WeaveHorizontalSpacing", b.I("WeaveSpacing"));
            b.Set("WeaveHorizontalThickness", b.I("WeaveThickness"));
        };

        auto simpleSizing   = [](const PropertyBag& b) { return b.I("PatternType") == (int)PatternTypes::Weave && !b.B("AdvancedSizing"); };
        auto advancedSizing = [](const PropertyBag& b) { return b.I("PatternType") == (int)PatternTypes::Weave && b.B("AdvancedSizing"); };

        PropDesc& wt = s.Int("WeaveThickness", "Thickness", "Configuration", 5, 1, 100);
        wt.onChanged = [](PropertyBag& b, const PropValue&) { b.Set("BrickHeight", b.I("WeaveThickness")); };
        wt.description = "Controls the thickness of the weave bars.";
        wt.visible = simpleSizing;
        PropDesc& ws = s.Int("WeaveSpacing", "Spacing", "Configuration", 5, 1, 100);
        ws.description = "Controls the blank area between each weave colour bar.";
        ws.visible = simpleSizing;
        PropDesc& wht = s.Int("WeaveHorizontalThickness", "Horizontal Bar Thickness", "Configuration", 5, 1, 100);
        wht.description = "Controls the thickness of the horizontal weave bars. This value is a percentage of the display element.";
        wht.visible = advancedSizing;
        PropDesc& whs = s.Int("WeaveHorizontalSpacing", "Horizontal Spacing", "Configuration", 5, 1, 100);
        whs.description = "Controls the blank area between each horizontal weave bar. This value is a percentage of the display element.";
        whs.visible = advancedSizing;
        PropDesc& wvt = s.Int("WeaveVerticalThickness", "Vertical Bar Thickness", "Configuration", 5, 1, 100);
        wvt.description = "Controls the thickness of the vertical weave bars. This value is a percentage of the display element.";
        wvt.visible = advancedSizing;
        PropDesc& wvs = s.Int("WeaveVerticalSpacing", "Vertical Spacing", "Configuration", 5, 1, 100);
        wvs.description = "Controls the blank area between each vertical weave bar. This value is a percentage of the display element.";
        wvs.visible = advancedSizing;

        /*-------------------------------------------------*\
        | Vixen stores BrickHeight in WeaveThickness and    |
        | BrickColors in HorizontalColors (shared data), so |
        | values carry across a Pattern Type switch. Here   |
        | they are separate keys kept in step on each edit. |
        \*-------------------------------------------------*/
        PropDesc& bh = s.Int("BrickHeight", "Brick Height", "Configuration", 5, 1, 100);
        bh.description = "Controls the height of the bricks.";
        bh.visible = isBrick;
        bh.onChanged = [](PropertyBag& b, const PropValue&) { b.Set("WeaveThickness", b.I("BrickHeight")); };
        PropDesc& bw = s.Int("BrickWidth", "Brick Width", "Configuration", 15, 1, 100);
        bw.description = "Controls the width of the bricks.";
        bw.visible = isBrick;
        PropDesc& mh = s.Int("MortarHeight", "Mortar Height", "Configuration", 5, 1, 100);
        mh.description = "Controls the width and height of the mortar between bricks.";
        mh.visible = isBrick;
        PropDesc& rb = s.Bool("RotateBrick", "Rotate Brick", "Configuration", false);
        rb.description = "Rotates the bricks by 90 degrees.";
        rb.visible = isBrick;

        /*-------------------------------------------------*\
        | Colour                                            |
        \*-------------------------------------------------*/
        PropDesc& hc = s.GradientList("HorizontalColors", "Horizontal Gradients", "Color", {ColorGradient(Colors::Red)});
        hc.onChanged = [](PropertyBag& b, const PropValue&) { b.Set("BrickColors", b.GL("HorizontalColors")); };
        hc.description = "Controls the colour of the horizontal weave bars. Gradients are applied across the bar.";
        hc.visible = isWeave;
        PropDesc& vc = s.GradientList("VerticalColors", "Vertical Gradients", "Color",
                                      {ColorGradient(Colors::Green), ColorGradient(Colors::White)});
        vc.description = "Controls the colour of the vertical weave bars. Gradients are applied across the bar.";
        vc.visible = isWeave;
        PropDesc& bc = s.GradientList("BrickColors", "Brick Colors", "Color", {ColorGradient(Colors::Red)});
        bc.description = "Controls the colour of the bricks. Gradients are applied across the brick.";
        bc.visible = isBrick;
        bc.onChanged = [](PropertyBag& b, const PropValue&) { b.Set("HorizontalColors", b.GL("BrickColors")); };
        PropDesc& mc = s.Gradient("MortarColor", "Mortar Color", "Color", ColorGradient(Colors::Black));
        mc.description = "Controls the colour of the mortar between the bricks. The gradient is sampled over the duration of the effect.";
        mc.visible = isBrick;

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve(100.0)).description =
            "Controls the brightness of the effect.";
    }

protected:
    void SetupRender() override
    {
        patternType     = (PatternTypes)P->I("PatternType");
        direction       = (WeaveDirection)P->I("Direction");
        rotationCurve   = &P->Cv("RotationAngle");
        speedCurve      = &P->Cv("SpeedCurve");
        levelCurve      = &P->Cv("LevelCurve");
        highlight       = P->B("Highlight");
        highlightPct    = P->I("HighlightPercentage");
        show3D          = P->B("Show3D");
        advancedSizing  = P->B("AdvancedSizing");
        mortarColor     = &P->G("MortarColor");
        verticalColors  = &P->GL("VerticalColors");

        /* Vixen's BrickColors property is the same list as HorizontalColors */
        horizontalColors = patternType == PatternTypes::Brick ? &P->GL("BrickColors") : &P->GL("HorizontalColors");

        valid = !horizontalColors->empty() && (patternType == PatternTypes::Brick || !verticalColors->empty());

        /*-------------------------------------------------*\
        | Diagonal length plus a margin, so a rotation can  |
        | never take a pixel location negative.             |
        \*-------------------------------------------------*/
        length = (int)std::round(std::sqrt((double)BufferHt * BufferHt + (double)BufferWi * BufferWi)) + 2;

        if(Positioning == TargetPositioning::Strings)
        {
            const std::vector<CurvePoint>& pts = rotationCurve->Points();
            bool angleIsZero = pts.size() == 2 &&
                               pts[0].x == 0.0 && pts[0].y == 50.0 &&
                               pts[1].x == 100.0 && pts[1].y == 50.0;
            if(angleIsZero)
            {
                bufWi = BufferWi;
                bufHt = BufferHt;
            }
            else
            {
                bufWi = length;
                bufHt = length;
            }
        }
        else
        {
            bufWi = BufferWi;
            bufHt = BufferHt;
        }

        scaleValue = std::min(BufferHt, BufferWi);

        if(valid && patternType == PatternTypes::Weave)
        {
            InitializeTile(0);
        }
    }

    void CleanUpRender() override
    {
        tile.reset();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        if(!valid) return;

        if(Positioning == TargetPositioning::Locations)
        {
            RenderEffectByLocation(frame, frameBuffer);
            return;
        }

        double angle = GetRotationAngle(frame);
        if(angle == 0.0)
        {
            RenderEffectStringsInternal(frame, frameBuffer);
        }
        else
        {
            PixelFrameBuffer virtualFrameBuffer(bufWi, bufHt);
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

private:
    PatternTypes                        patternType = PatternTypes::Weave;
    WeaveDirection                      direction = WeaveDirection::Up;
    const Curve*                        rotationCurve = nullptr;
    const Curve*                        speedCurve = nullptr;
    const Curve*                        levelCurve = nullptr;
    const ColorGradient*                mortarColor = nullptr;
    const std::vector<ColorGradient>*   horizontalColors = nullptr;
    const std::vector<ColorGradient>*   verticalColors = nullptr;
    bool                                highlight = false;
    int                                 highlightPct = 5;
    bool                                show3D = false;
    bool                                advancedSizing = false;
    bool                                valid = false;

    std::unique_ptr<PixelFrameBuffer>   tile;
    int     scaleValue = 0;
    int     bufHt = 0;
    int     bufWi = 0;
    int     length = 0;
    int     heightOfTile = 0;
    int     widthOfTile = 0;

    int     weaveHorizontalThickness = 0;
    int     weaveVerticalThickness = 0;
    int     weaveHorizontalSpacing = 0;
    int     weaveVerticalSpacing = 0;

    /*=====================================================*\
    | Common                                                |
    \*=====================================================*/
    void RenderEffectStringsInternal(int frame, PixelFrameBuffer& frameBuffer)
    {
        /* The brick mortar gradient is sampled every frame */
        if(patternType == PatternTypes::Brick)
        {
            InitializeTile(frame);
        }
        RenderEffectStringsWeave(frame, frameBuffer);
    }

    void InitializeTile(int frame)
    {
        if(patternType == PatternTypes::Weave) InitializeWeaveTile();
        else                                   InitializeBrickTile(frame);
    }

    Color TileAt(int x, int y) const
    {
        return tile ? tile->GetColorAt(x, y) : Colors::Transparent;
    }

    Color AdjustIntensity(Color color, int frame) const
    {
        double intervalPosFactor = GetEffectTimeIntervalPosition(frame) * 100;
        double level = levelCurve->GetValue(intervalPosFactor) / 100;
        if(level < 1 && color != Colors::Transparent)
        {
            HSV hsv = HSV::FromRGB(color);
            hsv.V *= level;
            color = hsv.ToRGB();
        }
        return color;
    }

    int GetWeaveYValue(int frame) const
    {
        return (int)(frame * (FrameTime / 50.0) * CalculateWeaveSpeed(GetEffectTimeIntervalPosition(frame) * 100));
    }

    double CalculateWeaveSpeed(double intervalPos) const
    {
        int newScaleValue = (int)(scaleValue * 0.20);
        return ScaleCurveToValue(speedCurve->GetValue(intervalPos), newScaleValue, 0);
    }

    double GetRotationAngle(int frame) const
    {
        double intervalPosFactor = GetEffectTimeIntervalPosition(frame) * 100;
        return ScaleCurveToValue(rotationCurve->GetValue(intervalPosFactor), 180, -180);
    }

    void GetRotatedPosition(int& x, int& y, double angle, bool swapXY) const
    {
        int xOffset;
        int yOffset;
        if(swapXY)
        {
            yOffset = (length - BufferWi) / 2;
            xOffset = (length - BufferHt) / 2;
        }
        else
        {
            yOffset = (length - BufferHt) / 2;
            xOffset = (length - BufferWi) / 2;
        }

        double center = (length - 1) / 2.0;
        double px = x + xOffset;
        double py = y + yOffset;
        RotateAt(-angle, center, center, px, py);

        x = (int)BankersRound(px);
        y = (int)BankersRound(py);
    }

    static int UpdateWeaveTileYPosition(bool increment, int tileY, int tileHeight)
    {
        if(increment)
        {
            tileY++;
            if(tileY == tileHeight) tileY = 0;
        }
        else
        {
            tileY--;
            if(tileY < 0) tileY = tileHeight - 1;
        }
        return tileY;
    }

    static int CalculateWeaveYTilePosition(bool incrementing, int y, int movementY, int tileHeight, int yOffset = 0)
    {
        int yTile;
        if(incrementing) yTile = (y + movementY) % tileHeight;
        else             yTile = y - yOffset - movementY;
        if(yTile < 0) yTile += tileHeight;
        yTile = yTile % tileHeight;
        return yTile;
    }

    /* SetPixelVertical / SetPixelHorizontal */
    void SetTilePixel(bool horizontal, int frame, PixelFrameBuffer& frameBuffer, int x, int y, int tileX, int tileY,
                      int yTileStartPosition) const
    {
        Color c = AdjustIntensity(TileAt(tileX, tileY + yTileStartPosition), frame);
        if(horizontal) frameBuffer.SetPixel(y, x, c);
        else           frameBuffer.SetPixel(x, y, c);
    }

    /*=====================================================*\
    | String mode                                           |
    \*=====================================================*/
    void RenderEffectStringsWeave(int frame, PixelFrameBuffer& frameBuffer)
    {
        switch(direction)
        {
            case WeaveDirection::Up:
            case WeaveDirection::Down:
                RenderEffectWeave(frame, frameBuffer, 0, direction == WeaveDirection::Down, bufHt, bufWi, false);
                break;
            case WeaveDirection::Left:
            case WeaveDirection::Right:
                RenderEffectWeave(frame, frameBuffer, 0, direction == WeaveDirection::Left, bufWi, bufHt, true);
                break;
            case WeaveDirection::Expand:
                RenderEffectWeaveExpandCompress(frame, frameBuffer, true, 0, bufHt, bufWi, false);
                break;
            case WeaveDirection::Compress:
                RenderEffectWeaveExpandCompress(frame, frameBuffer, false, 0, bufHt, bufWi, false);
                break;
            case WeaveDirection::HorizontalExpand:
                RenderEffectWeaveExpandCompress(frame, frameBuffer, true, 0, bufWi, bufHt, true);
                break;
            case WeaveDirection::HorizontalCompress:
                RenderEffectWeaveExpandCompress(frame, frameBuffer, false, 0, bufWi, bufHt, true);
                break;
            case WeaveDirection::CenterCompress:
                RenderEffectWeaveExpandCompressCenter(frame, frameBuffer, false, 0, bufHt, bufWi, false);
                break;
            case WeaveDirection::CenterExpand:
                RenderEffectWeaveExpandCompressCenter(frame, frameBuffer, true, 0, bufHt, bufWi, false);
                break;
        }
    }

    void RenderEffectWeave(int frame, PixelFrameBuffer& frameBuffer, int yTileStartPosition, bool moveRight,
                           int yLength, int xLength, bool horizontal)
    {
        int tileY = GetWeaveYValue(frame) % heightOfTile;
        for(int y = 0; y < yLength; y++)
        {
            for(int x = 0; x < xLength; x++)
            {
                int tileX = x % widthOfTile;
                SetTilePixel(horizontal, frame, frameBuffer, x, y, tileX, tileY, yTileStartPosition);
            }
            tileY = UpdateWeaveTileYPosition(moveRight, tileY, heightOfTile);
        }
    }

    void DrawQuadrantRow(int frame, PixelFrameBuffer& frameBuffer, bool expand, int y, int xLength, int startTileX,
                         int tileY, int yTileStartPosition, bool horizontal, bool decrementing)
    {
        for(int x = 0; x < xLength / 2; x++)
        {
            int tileX;
            if(expand) tileX = (x + startTileX) % widthOfTile;
            else       tileX = (x + xLength - startTileX) % widthOfTile;

            int xPos = decrementing ? xLength - x - 1 : x;
            SetTilePixel(horizontal, frame, frameBuffer, xPos, y, tileX, tileY, yTileStartPosition);
        }
    }

    void RenderEffectWeaveExpandCompressCenter(int frame, PixelFrameBuffer& frameBuffer, bool expand,
                                               int yTileStartPosition, int yLength, int xLength, bool horizontal)
    {
        int tileY      = GetWeaveYValue(frame) % heightOfTile;
        int startTileX = GetWeaveYValue(frame) % widthOfTile;

        for(int y = yLength / 2 - 1; y >= 0; y--)
        {
            DrawQuadrantRow(frame, frameBuffer, expand, y, xLength, startTileX, tileY, yTileStartPosition, horizontal, false);
            DrawQuadrantRow(frame, frameBuffer, expand, y, xLength, startTileX, tileY, yTileStartPosition, horizontal, true);
            tileY = UpdateWeaveTileYPosition(!expand, tileY, heightOfTile);
        }

        tileY      = GetWeaveYValue(frame) % heightOfTile;
        startTileX = GetWeaveYValue(frame) % widthOfTile;

        for(int y = yLength / 2; y < yLength; y++)
        {
            DrawQuadrantRow(frame, frameBuffer, expand, y, xLength, startTileX, tileY, yTileStartPosition, horizontal, false);
            DrawQuadrantRow(frame, frameBuffer, expand, y, xLength, startTileX, tileY, yTileStartPosition, horizontal, true);
            tileY = UpdateWeaveTileYPosition(!expand, tileY, heightOfTile);
        }
    }

    void RenderEffectWeaveExpandCompress(int frame, PixelFrameBuffer& frameBuffer, bool expand,
                                         int yTileStartPosition, int yLength, int xLength, bool horizontal)
    {
        int tileY = GetWeaveYValue(frame) % heightOfTile;
        for(int y = yLength / 2 - 1; y >= 0; y--)
        {
            for(int x = 0; x < xLength; x++)
            {
                int tileX = x % widthOfTile;
                SetTilePixel(horizontal, frame, frameBuffer, x, y, tileX, tileY, yTileStartPosition);
            }
            tileY = UpdateWeaveTileYPosition(!expand, tileY, heightOfTile);
        }

        tileY = GetWeaveYValue(frame) % heightOfTile;
        for(int y = yLength / 2; y < yLength; y++)
        {
            for(int x = 0; x < xLength; x++)
            {
                int tileX = x % widthOfTile;
                SetTilePixel(horizontal, frame, frameBuffer, x, y, tileX, tileY, yTileStartPosition);
            }
            tileY = UpdateWeaveTileYPosition(!expand, tileY, heightOfTile);
        }
    }

    /*=====================================================*\
    | Location mode                                         |
    |   The framework hands locations over as a zero-based, |
    |   Y-up buffer. Vixen's two location-to-string         |
    |   conversions reduce to these on that buffer.         |
    \*=====================================================*/
    void ConvertVertical(int bx, int by, int& x, int& y) const
    {
        x = bx;
        y = by;
    }

    void ConvertHorizontalFlip(int bx, int by, int& x, int& y) const
    {
        x = BufferHt - 1 - by;
        y = bufWi - 1 - bx;
    }

    void Convert(bool horizontal, int bx, int by, int& x, int& y) const
    {
        if(horizontal) ConvertHorizontalFlip(bx, by, x, y);
        else           ConvertVertical(bx, by, x, y);
    }

    void RenderEffectByLocation(int frame, PixelFrameBuffer& frameBuffer)
    {
        if(patternType == PatternTypes::Brick)
        {
            InitializeTile(frame);
        }

        switch(direction)
        {
            case WeaveDirection::Up:
            case WeaveDirection::Down:
                RenderLocationMoving(frame, frameBuffer, direction == WeaveDirection::Down, false);
                break;
            case WeaveDirection::Left:
            case WeaveDirection::Right:
                RenderLocationMoving(frame, frameBuffer, direction == WeaveDirection::Right, true);
                break;
            case WeaveDirection::Expand:
                RenderLocationExpandCompress(frame, frameBuffer, true, GetRotationAngle(frame), false, bufHt);
                break;
            case WeaveDirection::Compress:
                RenderLocationExpandCompress(frame, frameBuffer, false, GetRotationAngle(frame), false, bufHt);
                break;
            case WeaveDirection::HorizontalExpand:
                RenderLocationExpandCompress(frame, frameBuffer, true, -GetRotationAngle(frame), true, bufWi);
                break;
            case WeaveDirection::HorizontalCompress:
                RenderLocationExpandCompress(frame, frameBuffer, false, -GetRotationAngle(frame), true, bufWi);
                break;
            case WeaveDirection::CenterCompress:
                RenderLocationExpandCompressCenter(frame, frameBuffer, false, GetRotationAngle(frame), false, bufHt, bufWi);
                break;
            case WeaveDirection::CenterExpand:
                RenderLocationExpandCompressCenter(frame, frameBuffer, true, GetRotationAngle(frame), false, bufHt, bufWi);
                break;
        }
    }

    /* CalculateMovingColor */
    Color CalculateMovingColor(int x, int y, bool movesRight, int yTileStartPosition, int movementY) const
    {
        int yTile = CalculateWeaveYTilePosition(movesRight, y, movementY, heightOfTile);
        int xTile = x % widthOfTile;
        if(movesRight) return TileAt(xTile, yTile + yTileStartPosition);
        return TileAt(xTile, (heightOfTile - 1) - yTile + yTileStartPosition);
    }

    void RenderLocationMoving(int frame, PixelFrameBuffer& frameBuffer, bool movesRight, bool swapXY)
    {
        double angle = GetRotationAngle(frame);
        if(swapXY) angle = -angle;

        int movementY = GetWeaveYValue(frame) % heightOfTile;

        for(int bx = 0; bx < BufferWi; bx++)
        {
            for(int by = 0; by < BufferHt; by++)
            {
                int x, y;
                Convert(swapXY, bx, by, x, y);
                if(angle != 0.0) GetRotatedPosition(x, y, angle, swapXY);

                Color color = CalculateMovingColor(x, y, movesRight, 0, movementY);
                frameBuffer.SetPixel(bx, by, AdjustIntensity(color, frame));
            }
        }
    }

    void RenderLocationExpandCompress(int frame, PixelFrameBuffer& frameBuffer, bool downIncreases, double angle,
                                      bool swapXY, int height)
    {
        int movementY = GetWeaveYValue(frame) % heightOfTile;
        bool compress = direction == WeaveDirection::Compress || direction == WeaveDirection::HorizontalCompress;

        for(int bx = 0; bx < BufferWi; bx++)
        {
            for(int by = 0; by < BufferHt; by++)
            {
                int x, y;
                Convert(swapXY, bx, by, x, y);

                if(angle != 0)
                {
                    GetRotatedPosition(x, y, angle, swapXY);
                    height = length;
                }

                bool down = (y < height / 2);
                int yTile = CalculateWeaveYTilePosition(downIncreases ? down : !down, y, movementY, heightOfTile, height / 2);
                int repeatingX = x % widthOfTile;

                if(down)
                {
                    yTile = (height / 2 - yTile) % heightOfTile;
                    if(yTile < 0) yTile += heightOfTile;
                }

                Color c = compress ? TileAt(repeatingX, yTile) : TileAt(repeatingX, (heightOfTile - 1) - yTile);
                frameBuffer.SetPixel(bx, by, AdjustIntensity(c, frame));
            }
        }
    }

    void RenderLocationExpandCompressCenter(int frame, PixelFrameBuffer& frameBuffer, bool downIncreases, double angle,
                                            bool swapXY, int height, int width)
    {
        int movementY = GetWeaveYValue(frame) % heightOfTile;
        int movementX = GetWeaveYValue(frame) % widthOfTile;
        bool compress = direction == WeaveDirection::Compress || direction == WeaveDirection::HorizontalCompress;

        for(int bx = 0; bx < BufferWi; bx++)
        {
            for(int by = 0; by < BufferHt; by++)
            {
                int x, y;
                Convert(swapXY, bx, by, x, y);

                if(angle != 0)
                {
                    GetRotatedPosition(x, y, angle, swapXY);
                    height = length;
                    width  = length;
                }

                bool down  = (y < height / 2);
                bool xDown = (x < width / 2);

                int yTile = CalculateWeaveYTilePosition(downIncreases ? down : !down, y, movementY, heightOfTile, height / 2);
                int xTile = CalculateWeaveYTilePosition(downIncreases ? xDown : !xDown, x, movementX, widthOfTile, width / 2);

                int repeatingX = xTile % widthOfTile;
                if(xDown)
                {
                    repeatingX = (width / 2 - repeatingX) % widthOfTile;
                    if(repeatingX < 0) repeatingX += widthOfTile;
                }

                if(down)
                {
                    yTile = (height / 2 - yTile) % heightOfTile;
                    if(yTile < 0) yTile += heightOfTile;
                }

                Color c = compress ? TileAt(repeatingX, yTile) : TileAt(repeatingX, (heightOfTile - 1) - yTile);
                frameBuffer.SetPixel(bx, by, AdjustIntensity(c, frame));
            }
        }
    }

    /*=====================================================*\
    | Weave tile (PatternWeave.cs)                          |
    \*=====================================================*/
    static int PctOf(int pct, int scale, bool atLeastOne)
    {
        int v = (int)(pct / 100.0 * scale);
        if(atLeastOne && v == 0) v = 1;
        return v;
    }

    void InitializeWeaveTile()
    {
        if(advancedSizing)
        {
            weaveHorizontalSpacing   = PctOf(P->I("WeaveHorizontalSpacing"), scaleValue, false);
            weaveVerticalSpacing     = PctOf(P->I("WeaveVerticalSpacing"), scaleValue, false);
            weaveHorizontalThickness = PctOf(P->I("WeaveHorizontalThickness"), scaleValue, true);
            weaveVerticalThickness   = PctOf(P->I("WeaveVerticalThickness"), scaleValue, true);
        }
        else
        {
            weaveHorizontalSpacing   = PctOf(P->I("WeaveSpacing"), scaleValue, false);
            weaveVerticalSpacing     = weaveHorizontalSpacing;
            weaveHorizontalThickness = PctOf(P->I("WeaveThickness"), scaleValue, true);
            weaveVerticalThickness   = weaveHorizontalThickness;
        }

        heightOfTile = (2 * weaveHorizontalThickness + 2 * weaveHorizontalSpacing) * (int)horizontalColors->size();
        widthOfTile  = (2 * weaveVerticalThickness + 2 * weaveVerticalSpacing) * (int)verticalColors->size();

        tile = std::make_unique<PixelFrameBuffer>(widthOfTile, heightOfTile);

        /* Vertical bars */
        DrawBars(widthOfTile, weaveVerticalThickness, weaveHorizontalThickness, weaveVerticalSpacing,
                 weaveHorizontalSpacing, heightOfTile, *verticalColors, true, false);

        /* Horizontal bars */
        DrawBars(heightOfTile, weaveHorizontalThickness, weaveVerticalThickness, weaveHorizontalSpacing,
                 weaveVerticalSpacing, widthOfTile, *horizontalColors, false, true);
    }

    void DrawBars(int dimensionLength, int barThickness, int otherBarThickness, int barSpacing, int otherBarSpacing,
                  int barLength, const std::vector<ColorGradient>& colors, bool verticalBars, bool odd)
    {
        int d = 0;
        int barCounter = 0;
        int barCounterCheck = odd ? 1 : 0;
        int colorIndex = 0;

        while(d < dimensionLength)
        {
            if((d + barThickness) <= dimensionLength)
            {
                bool flag = barCounter % 2 == barCounterCheck;
                DrawLine(d, barLength, colors, flag, flag, barThickness, otherBarThickness, otherBarSpacing,
                         colorIndex, verticalBars);
                barCounter++;
                colorIndex++;
                if(colorIndex > (int)colors.size() - 1) colorIndex = 0;
            }
            d = d + barThickness + barSpacing;
        }
    }

    void DrawLine(int dStart, int d2Length, const std::vector<ColorGradient>& colors, bool overOrUnder, bool onOff,
                  int barThickness, int otherBarThickness, int barSpacing, int colorIndex, bool verticalBars)
    {
        for(int d1 = 0; d1 < barThickness; d1++)
        {
            int  offCounter = 0;
            bool penOn = onOff;
            bool over  = overOrUnder;

            for(int d2 = 0; d2 < d2Length; d2++)
            {
                if(penOn)
                {
                    Color c = GetBarColor(colorIndex, d1, barThickness, colors);
                    if(verticalBars) tile->SetPixel(d1 + dStart, d2, c);   /* SetPixelX */
                    else             tile->SetPixel(d2, d1 + dStart, c);   /* SetPixelY */
                }
                else
                {
                    offCounter++;
                }

                if(offCounter == otherBarThickness)
                {
                    penOn = true;
                }

                if((d2 + 1) % (otherBarThickness + barSpacing) == 0)
                {
                    over = !over;
                    offCounter = 0;
                    if(!over) penOn = false;
                }
            }
        }
    }

    static Color HighlightColor(const ColorGradient& g)
    {
        HSV hsv = HSV::FromRGB(g.GetColorAt(0));
        hsv.S = 0.0;
        return hsv.ToRGB();
    }

    static Color Color3D(const ColorGradient& g, int currentThicknessCounter, int barThickness)
    {
        Color color = g.GetColorAt(currentThicknessCounter / (double)barThickness);
        HSV hsv = HSV::FromRGB(color);
        hsv.V *= (float)(barThickness - currentThicknessCounter) / barThickness;
        return hsv.ToRGB();
    }

    /* GetBarColor (weave) and GetBrickColor (brick) are identical */
    Color GetShadedColor(const ColorGradient& g, int currentThicknessCounter, int barThickness) const
    {
        int highLightRow = 0;
        if(Positioning == TargetPositioning::Locations)
        {
            highLightRow = (int)(barThickness * highlightPct / 100.0);
        }

        if(highlight && currentThicknessCounter <= highLightRow) return HighlightColor(g);
        if(show3D) return Color3D(g, currentThicknessCounter, barThickness);
        return g.GetColorAt(currentThicknessCounter / (double)barThickness);
    }

    Color GetBarColor(int colorIndex, int currentThicknessCounter, int barThickness,
                      const std::vector<ColorGradient>& colors) const
    {
        return GetShadedColor(colors[colorIndex], currentThicknessCounter, barThickness);
    }

    /*=====================================================*\
    | Brick tile (PatternBrick.cs)                          |
    \*=====================================================*/
    void InitializeBrickTile(int frame)
    {
        int brickWidth   = PctOf(P->I("BrickWidth"), scaleValue, true);
        int brickHeight  = PctOf(P->I("BrickHeight"), scaleValue, true);
        int mortarHeight = PctOf(P->I("MortarHeight"), scaleValue, true);

        int count = (int)horizontalColors->size();
        widthOfTile  = count * brickWidth + count * mortarHeight;
        heightOfTile = 2 * brickHeight + 2 * mortarHeight;

        tile = std::make_unique<PixelFrameBuffer>(widthOfTile, heightOfTile);

        SetupRenderBrick(brickWidth, brickHeight, mortarHeight, frame);

        if(P->B("RotateBrick"))
        {
            auto transposed = std::make_unique<PixelFrameBuffer>(heightOfTile, widthOfTile);
            for(int x = 0; x < widthOfTile; x++)
            {
                for(int y = 0; y < heightOfTile; y++)
                {
                    transposed->SetPixel(heightOfTile - y - 1, x, tile->GetColorAt(x, y));
                }
            }
            tile = std::move(transposed);
            std::swap(widthOfTile, heightOfTile);
        }
    }

    void SetupRenderBrick(int brickWidth, int brickHeight, int mortarHeight, int frame)
    {
        std::vector<ColorGradient> colors;
        if(horizontalColors->size() < 2)
        {
            colors.push_back((*horizontalColors)[0]);
            colors.push_back((*horizontalColors)[0]);
        }
        else
        {
            colors = *horizontalColors;
        }

        int skipY = 0;
        for(int colorIndex = 0; colorIndex < 2; colorIndex++)
        {
            int  skipX = 0;
            bool firstRow = colorIndex % 2 == 0;

            if(firstRow)
            {
                for(const ColorGradient& g : colors)
                {
                    DrawBrickAndMortar(skipX, skipY, brickWidth, brickHeight, g, mortarHeight, frame);
                    skipX += brickWidth + mortarHeight;
                }
            }
            else
            {
                int secondHalfBrickWidth = brickWidth / 2;
                if(brickWidth % 2 != 0) secondHalfBrickWidth++;

                const ColorGradient& firstColor = (*horizontalColors)[0];

                DrawHalfBrick(0, skipY, brickHeight, brickWidth / 2, firstColor);
                DrawMortar(skipX + brickWidth / 2, skipY, mortarHeight, brickHeight, frame);
                skipX = brickWidth / 2 + mortarHeight;

                for(size_t c2 = 1; c2 < colors.size(); c2++)
                {
                    DrawBrickAndMortar(skipX, skipY, brickWidth, brickHeight, colors[c2], mortarHeight, frame);
                    skipX += brickWidth + mortarHeight;
                }

                DrawHalfBrick(skipX, skipY, brickHeight, secondHalfBrickWidth, firstColor);
            }

            DrawMortar(0, skipY + brickHeight, widthOfTile, mortarHeight, frame);
            skipY += brickHeight + mortarHeight;
        }
    }

    void DrawBrickAndMortar(int x, int y, int brickWidth, int brickHeight, const ColorGradient& g, int mortarHeight, int frame)
    {
        DrawFullBrick(x, y, brickWidth, brickHeight, g);
        DrawMortar(x + brickWidth, y, mortarHeight, brickHeight, frame);
    }

    void DrawMortar(int x, int y, int mortarWidth, int brickHeight, int frame)
    {
        Color c = mortarColor->GetColorAt(GetEffectTimeIntervalPosition(frame));
        for(int h = 0; h < brickHeight; h++)
        {
            for(int w = 0; w < mortarWidth; w++)
            {
                tile->SetPixel(x + w, y + h, c);
            }
        }
    }

    void DrawFullBrick(int x, int y, int brickWidth, int brickHeight, const ColorGradient& g)
    {
        for(int h = 0; h < brickHeight; h++)
        {
            Color c = GetShadedColor(g, h, brickHeight);
            for(int w = 0; w < brickWidth; w++)
            {
                tile->SetPixel(x + w, y + h, c);
            }
        }
    }

    void DrawHalfBrick(int x, int y, int brickHeight, int halfWidth, const ColorGradient& g)
    {
        for(int h = 0; h < brickHeight; h++)
        {
            Color c = GetShadedColor(g, h, brickHeight);
            for(int w = 0; w < halfWidth; w++)
            {
                tile->SetPixel(x + w, y + h, c);
            }
        }
    }
};

SEQ_REGISTER_EFFECT(FxPattern, "Pattern", "Pattern", "Pixel Lighting", 200, 120, 255,
                    "Animates a repeating weave or brick pattern across pixel elements.")

}
