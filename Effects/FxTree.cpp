/*---------------------------------------------------------*\
| Tree                                                      |
|   Ported from Vixen 3 Tree module.                        |
|   Copyright Vixen Team, BSD-style licence; see            |
|   THIRD_PARTY_NOTICES.md.                                 |
\*---------------------------------------------------------*/

#include "EffectBase.h"

namespace Seq
{

namespace
{

enum class TreeBranchDirection
{
    Up = 0, Down, Left, Right, UpRight, UpLeft, DownRight, DownLeft, Alternate, None
};

enum class TreeColorType { Static = 0, Twinkle = 1, Alternate = 2, AlternatePixel = 3 };

Curve TreeFlatCurve(double v)
{
    return Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{v, v});
}

}

class FxTree : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, false);

        s.Int("Speed", "Speed", "Configuration", 10, 1, 30).description =
            "Controls how fast the garlands are drawn around the tree.";
        s.CurveP("LevelCurve", "Overall Intensity", "Configuration", TreeFlatCurve(100.0)).description =
            "Controls the overall intensity envelope of the entire effect over the duration of the effect.";

        s.Gradient("BackgroundColor", "Color", "Tree", ColorGradient(Colors::Red)).description =
            "Controls the intensity of the tree background colour over the duration of the effect.";
        s.CurveP("BackgroundLevelCurve", "Intensity", "Tree", TreeFlatCurve(70.0)).description =
            "Controls the intensity of the tree background over the duration of the effect.";

        s.Enum("BranchDirection", "Branch Direction", "Branches", (int)TreeBranchDirection::Up,
               {"Up", "Down", "Left", "Right", "Up/Right", "Up/Left", "Down/Right", "Down/Left", "Alternate", "None"}).description =
            "Selects the direction in which branches are drawn.";
        s.Int("Branches", "Branches", "Branches", 10, 1, 20).description =
            "Controls the number of branches to divide the tree into. Determines the number of garland rings to apply to the tree.";
        s.Enum("ColorType", "Color Type", "Branches", (int)TreeColorType::Static,
               {"Static", "Twinkle", "Alternate Segment", "Alternate Pixel"}).description =
            "Controls how colour is applied to the garlands.";
        s.GradientList("Colors", "Color", "Branches",
            {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)}).description =
            "Controls the colour of the effect.";

        s.CurveP("BlendCurve", "Blend", "Blending", TreeFlatCurve(70.0)).description =
            "Controls the amount of blending or tapering of each branch level.";
        s.Bool("ToggleBlend", "TreeBlendDirection", "Blending", true).description =
            "Toggles Blend Direction Up/Down";
    }

protected:
    void SetupRender() override
    {
        colors     = P->GL("Colors");
        colorType  = (TreeColorType)P->I("ColorType");
        direction  = (TreeBranchDirection)P->I("BranchDirection");
        speed      = P->I("Speed");
        branches   = P->I("Branches");
        if(branches < 1) branches = 1;
        toggleBlend = P->B("ToggleBlend");

        branchColor = 0;
        treeWidth   = 0;
        xLimit      = BufferWi;
        branch      = 0;
        m           = 0;
        colorIdx    = 0;
        row         = 0;
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        const int colorCount = (int)colors.size();

        double pos = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = pos * 100;
        double level = P->Cv("LevelCurve").GetValue(intervalPosFactor) / 100;
        double blendLevel = P->Cv("BlendCurve").GetValue(intervalPosFactor) / 100;
        double backgroundLevelCurve = P->Cv("BackgroundLevelCurve").GetValue(intervalPosFactor) / 100;
        HSV backgroundhsv = HSV::FromRGB(P->G("BackgroundColor").GetColorAt(pos));
        int x, y, mod, b;
        float V;

        /* FrameTimespan.Milliseconds is the 0..999 ms component */
        int cycleLen = (int)(frame * speed * ((FrameTime % 1000) / 50.0));
        int pixelsPerBranch = (int)(0.5 + (double)BufferHt / branches);
        if(pixelsPerBranch == 0)
        {
            pixelsPerBranch = 1;
        }
        if(frame == xLimit)
        {
            treeWidth = 0;
            xLimit += BufferWi;
        }
        treeWidth++;

        for(y = 0; y < BufferHt; y++)
        {
            mod = y % pixelsPerBranch;
            if(mod == 0) mod = pixelsPerBranch;
            V = toggleBlend /* fade between branches */
                ? (float)(1 - (1.0 * mod / pixelsPerBranch) * (1 - blendLevel))
                : (float)((1.0 * mod / pixelsPerBranch) * (blendLevel));
            backgroundhsv.V = backgroundLevelCurve * V;  /* background tree colour */
            SetBranch((y - 1) / pixelsPerBranch);
            if(branchColor >= colorCount || branch == 0)
                branchColor = 0;
            row = pixelsPerBranch - mod;    /* row 0 is the bottom of the branch */

            b = cycleLen / BufferWi % branches; /* which branch we are on based on frame */

            for(x = 0; x < BufferWi; x++)
            {
                Color col = backgroundhsv.ToRGB();
                SetM(x % 6);
                switch(colorType)
                {
                    case TreeColorType::Twinkle:
                        colorIdx = Rand.Next(0, colorCount);
                        break;
                    case TreeColorType::AlternatePixel:
                        colorIdx = colorCount > 0 ? (x % colorCount) : 0;
                        break;
                    case TreeColorType::Static:
                        colorIdx = branchColor;
                        break;
                    case TreeColorType::Alternate:
                        break;
                }

                bool garland = (row == 3 && (m == 0 || m == 5)) || (row == 2 && (m == 1 || m == 4)) || (row == 1 && (m == 2 || m == 3));
                bool lit = false;
                switch(direction)
                {
                    case TreeBranchDirection::UpRight:
                    case TreeBranchDirection::DownRight:
                    case TreeBranchDirection::UpLeft:
                    case TreeBranchDirection::DownLeft:
                        lit = branch <= b && x <= treeWidth && garland;
                        break;
                    case TreeBranchDirection::Up:
                    case TreeBranchDirection::Down:
                        lit = branch <= b && garland;
                        break;
                    case TreeBranchDirection::Left:
                        lit = (BufferWi - x) <= treeWidth && garland;
                        break;
                    case TreeBranchDirection::Alternate:
                        if(branch % 2 != 0) lit = (BufferWi - x) <= treeWidth && garland;
                        else                lit = x <= treeWidth && garland;
                        break;
                    case TreeBranchDirection::Right:
                        lit = x <= treeWidth && garland;
                        break;
                    case TreeBranchDirection::None:
                        lit = garland;
                        break;
                }
                if(lit && colorIdx >= 0 && colorIdx < colorCount)
                {
                    col = colors[colorIdx].GetColorAt(pos);
                }

                if(level < 1)
                {
                    HSV hsv = HSV::FromRGB(col);
                    hsv.V = hsv.V * level;  /* overall intensity */
                    col = hsv.ToRGB();
                }

                switch(direction)
                {
                    case TreeBranchDirection::Down:
                    case TreeBranchDirection::DownRight:
                        frameBuffer.SetPixel(x, BufferHt - y, col);
                        break;
                    case TreeBranchDirection::UpLeft:
                        frameBuffer.SetPixel(BufferWi - x, y, col);
                        break;
                    case TreeBranchDirection::DownLeft:
                        frameBuffer.SetPixel(BufferWi - x, BufferHt - y, col);
                        break;
                    default:
                        frameBuffer.SetPixel(x, y, col);
                        break;
                }
            }
            if(colorCount > 0) colorIdx = branch % colorCount;
        }
    }

private:
    std::vector<ColorGradient>  colors;
    TreeColorType               colorType   = TreeColorType::Static;
    TreeBranchDirection         direction   = TreeBranchDirection::Up;
    int                         speed       = 10;
    int                         branches    = 10;
    bool                        toggleBlend = true;

    int treeWidth   = 0;
    int xLimit      = 0;
    int branchColor = 0;
    int branch      = 0;
    int m           = 0;
    int colorIdx    = 0;
    int row         = 0;

    /* Vixen's Branch property setter */
    void SetBranch(int value)
    {
        if(branch != value) branchColor++;
        branch = value;
    }

    /* Vixen's M property setter: advances the colour on strand 3 */
    void SetM(int value)
    {
        if(m != value && value == 3)
        {
            colorIdx++;
            if(colorIdx == (int)colors.size())
            {
                colorIdx = 0;
            }
        }
        m = value;
    }
};

SEQ_REGISTER_EFFECT(FxTree, "Tree", "Tree", "Pixel Lighting", 60, 200, 90,
                    "Applies a tree-like effect with garlands to pixel elements.")

}
