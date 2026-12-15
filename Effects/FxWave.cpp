/*---------------------------------------------------------*\
| FxWave.cpp                                                |
|                                                           |
|   Port of Vixen 3 VixenModules.Effect.Wave: one or more   |
|   waveforms (sine, triangle, square, decaying sine,       |
|   fractal ivy, sawtooth) scroll across a pixel matrix.    |
|   Like Vixen, the waves advance on a fixed 50 ms logical  |
|   clock whatever the sequence frame rate.                 |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <deque>
#include <utility>
#include <vector>

namespace Seq
{

namespace
{

/*---------------------------------------------------------*\
| Enums (same order as Vixen)                               |
\*---------------------------------------------------------*/
enum WaveType
{
    WtSine         = 0,
    WtTriangle     = 1,
    WtSquare       = 2,
    WtDecayingSine = 3,
    WtFractalIvey  = 4,
    WtSawtooth     = 5
};

enum DirectionType
{
    DirLeftToRight = 0,
    DirRightToLeft = 1,
    DirTopToBottom = 2,
    DirBottomToTop = 3
};

enum WaveMovementType
{
    MoveContinuous    = 0,
    MoveSnake         = 1,
    MoveGrowAndShrink = 2
};

enum WaveColorHandling
{
    ColorAlong  = 0,
    ColorAcross = 1
};

enum class LoopControl
{
    BreakLoop,
    ContinueLoop,
    Normal
};

constexpr int    MaxWaveVelocity  = 10;
constexpr int    MaxWaveThickness = 100;
constexpr int    MaxWaveFrequency = 3600;
constexpr int    MinWaveFrequency = 180;
constexpr int    MaxWaveHeight    = 100;
constexpr int    MinWaveYOffset   = -250;
constexpr int    MaxWaveYOffset   = 250;
constexpr double Pi180            = PI / 180.0;

/*---------------------------------------------------------*\
| .NET (Core 3+) saturating double -> int conversion        |
\*---------------------------------------------------------*/
int SatInt(double v)
{
    if(std::isnan(v)) return 0;
    if(v >= 2147483647.0) return INT_MAX;
    if(v <= -2147483648.0) return INT_MIN;
    return (int)v;
}

int MathSign(double v)
{
    return v > 0 ? 1 : (v < 0 ? -1 : 0);
}

/*---------------------------------------------------------*\
| Waveform item schema (Vixen Waveform)                     |
\*---------------------------------------------------------*/
bool IsIvey(const PropertyBag& b)    { return b.I("WaveType") == WtFractalIvey; }
bool IsDecaying(const PropertyBag& b){ return b.I("WaveType") == WtDecayingSine; }

void WaveformSchema(PropertySchema& s)
{
    const std::string cat = "Waveform";

    s.Enum("WaveType", "Wave Type", cat, WtSine,
           {"Sine", "Triangle", "Square", "Decaying Sine", "Fractal Ivey", "Sawtooth"}).description =
        "Determines the type of of waveform.";

    PropDesc& um = s.Bool("UseMarks", "Use Marks", cat, false);
    um.description = "Enables the Mark Collection drop down to select a mark collection to determine when the "
                     "Decaying Sine will bounce back to the normal amplitude.";
    um.visible = [](const PropertyBag& b) { return IsDecaying(b); };

    PropDesc& mc = s.MarkCollection("MarkCollectionId", "Mark Collection", cat);
    mc.description = "Mark collection used to determine when the amplitude bounces back.";
    mc.visible = [](const PropertyBag& b) { return IsDecaying(b) && b.B("UseMarks"); };

    PropDesc& mt = s.Enum("MovementType", "Movement Type", cat, MoveContinuous, {"Continuous", "Snake", "Grow and Shrink"});
    mt.description = "Determines the movement of the waveform.";
    mt.visible = [](const PropertyBag& b) { return !IsIvey(b) && !IsDecaying(b); };

    PropDesc& wp = s.Int("WindowPercentage", "Snake Length", cat, 25, 1, 50);
    wp.description = "Determines the length of the snake.";
    wp.visible = [](const PropertyBag& b) { return b.I("MovementType") == MoveSnake; };

    PropDesc& pw = s.Bool("PrimeWave", "Prime Wave", cat, false);
    pw.description = "By default the wave grows across the display element. This setting primes the waveform such "
                     "that it fills the entire display element at the start of the effect.";
    pw.visible = [](const PropertyBag& b) { return !IsIvey(b) && !IsDecaying(b); };

    s.Enum("Direction", "Direction", cat, DirLeftToRight,
           {"Left To Right", "Right To Left", "Top To Bottom", "Bottom To Top"}).description =
        "Determines the direction of the waveform. This setting allows for multiple waveforms to move in opposing directions.";

    s.Bool("Mirror", "Mirror", cat, false).description = "Mirrors the waveform across an imaginary y-axis.";

    PropDesc& fr = s.CurveP("Frequency", "Frequency", cat, Curve(26.0));
    fr.description = "Determines how many times the waveform repeats on the display element.";
    fr.visible = [](const PropertyBag& b) { return !IsIvey(b); };

    PropDesc& ps = s.Int("PhaseShift", "Phase Shift", cat, 0, 0, 180);
    ps.description = "Determines how far the waveform is shifted horizontally from the usual position. "
                     "The phase shift is adjustable from zero to 180 degrees.";
    ps.visible = [](const PropertyBag& b) { return !IsIvey(b) && !IsDecaying(b); };

    s.CurveP("Thickness", "Thickness", cat, Curve(5.0)).description = "Determines the vertical thickness of the waveform.";

    PropDesc& ht = s.CurveP("Height", "Amplitude", cat, Curve(50.0));
    ht.description = "Determines the height of the waveform.";
    ht.visible = [](const PropertyBag& b) { return !IsIvey(b); };

    PropDesc& yo = s.CurveP("YOffset", "Y Offset", cat, Curve(50.0));
    yo.description = "Moves the waveform up or down in the display element.";
    yo.visible = [](const PropertyBag& b) { return !IsIvey(b); };

    s.CurveP("Speed", "Speed", cat, Curve(10.0)).description =
        "Determines how fast the waveform moves. The speed determines how many columns of the waveform are rendered "
        "each frame. Each 10 units in the curve editor equals 1 column.";

    s.Gradient("Color", "Color", cat, ColorGradient(Colors::Blue)).description =
        "Determines the colour of the wave over the duration of the effect.";

    s.Enum("ColorHandling", "Color Handling", cat, ColorAlong, {"Along Wave", "Across Wave"}).description =
        "Controls how the colour gradient is applied to the wave.";
}

BagPtr MakeWaveform()
{
    auto sub = std::make_shared<PropertySchema>();
    WaveformSchema(*sub);
    return std::make_shared<PropertyBag>(sub);
}

/*---------------------------------------------------------*\
| IMarkCollection.MarksInclusiveOfTime                      |
\*---------------------------------------------------------*/
std::vector<Mark> MarksInclusiveOfTime(const MarkCollection& mc, double start, double end)
{
    std::vector<Mark> sorted = mc.marks;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Mark& a, const Mark& b) { return a.startMs < b.startMs; });
    std::vector<Mark> out;
    for(const Mark& m : sorted)
    {
        if(m.startMs + m.durationMs < start) continue;
        if(m.startMs > end) break;
        out.push_back(m);
    }
    return out;
}

/*---------------------------------------------------------*\
| Runtime waveform (IWaveform model + render state)         |
\*---------------------------------------------------------*/
using PixelColumn = std::vector<std::pair<Color, int>>;

struct Waveform
{
    /* Properties */
    int             WaveType       = WtSine;
    int             Direction      = DirLeftToRight;
    int             MovementType   = MoveContinuous;
    int             ColorHandling  = ColorAlong;
    int             PhaseShift     = 0;
    int             WindowPercentage = 25;
    bool            Mirror         = false;
    bool            PrimeWave      = false;
    Curve           Speed;
    Curve           Thickness;
    Curve           Frequency;
    Curve           Height;
    Curve           YOffset;
    ColorGradient   Color;
    const MarkCollection* Marks    = nullptr;

    /* Render state */
    int             BufferHt       = 0;
    int             BufferWi       = 0;
    std::vector<int> IveyYValues;
    int             DecayFactor    = 0;
    int             SawToothX      = 0;
    int             SawToothMaxY   = 0;
    int             SawToothMinY   = 0;
    int             LastSawToothY  = 0;
    int             LastLastSawToothY = 0;
    double          Degrees        = 0;
    bool            Shrink         = false;
    int             WindowStart    = 0;
    int             WindowStop     = 0;
    int             TriangleCounter = 0;
    int             LastWaveThickness = 0;
    std::deque<PixelColumn> Pixels;

    double YC() const { return BufferHt / 2.0; }
    double GetDegreesPerX(int numberOfWaves) const { return ((double)numberOfWaves) / BufferWi; }
};

}

class FxWave : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Horizontal, true);

        PropDesc& w = s.ObjectList("Waves", "Waves", "Configuration", "Waveform", WaveformSchema);
        w.description = "Waves";

        BagList def;
        def.items.push_back(MakeWaveform());

        /* 2nd wave is purple and white and offset by 90 degrees */
        BagPtr second = MakeWaveform();
        second->Set("Color", ColorGradient({ColorPoint{Colors::Purple, 0.0, 0.5}, ColorPoint{Colors::White, 1.0, 0.5}}));
        second->Set("ColorHandling", (int)ColorAcross);
        second->Set("PhaseShift", 90);
        second->Set("Direction", (int)DirRightToLeft);
        def.items.push_back(second);

        w.def = def;
    }

protected:
    /*-----------------------------------------------------*\
    | State                                                 |
    \*-----------------------------------------------------*/
    std::vector<Waveform>   Waves;
    int                     bufHt = 0;
    int                     bufWi = 0;
    int                     speedIncrement = 1;
    int                     frame50ms = 0;
    int                     frameTimeAcc = 0;

    using ColumnRenderer = void (FxWave::*)(Waveform&, int, int, int, int, bool, int, const Color&);

    /*-----------------------------------------------------*\
    | Setup                                                 |
    \*-----------------------------------------------------*/
    void LoadWaves()
    {
        Waves.clear();
        for(const BagPtr& b : P->L("Waves").items)
        {
            if(!b) continue;
            Waveform w;
            w.WaveType         = b->I("WaveType");
            w.Direction        = b->I("Direction");
            w.MovementType     = b->I("MovementType");
            w.ColorHandling    = b->I("ColorHandling");
            w.PhaseShift       = b->I("PhaseShift");
            w.WindowPercentage = b->I("WindowPercentage");
            w.Mirror           = b->B("Mirror");
            w.PrimeWave        = b->B("PrimeWave");
            w.Speed            = b->Cv("Speed");
            w.Thickness        = b->Cv("Thickness");
            w.Frequency        = b->Cv("Frequency");
            w.Height           = b->Cv("Height");
            w.YOffset          = b->Cv("YOffset");
            w.Color            = b->G("Color");

            /* Vixen's MovementType setter forces PrimeWave on for Snake */
            if(w.MovementType == MoveSnake) w.PrimeWave = true;

            /*-------------------------------------------------*\
            | Mark collection. Vixen's IsMarkActive keys off    |
            | MarkCollectionName being non-empty, i.e. the      |
            | stored id resolving to a collection, whatever     |
            | UseMarks says. The first-collection fallback      |
            | only applies while the selection is active        |
            | (Decaying Sine with Use Marks ticked).            |
            \*-------------------------------------------------*/
            if(Ctx)
            {
                const std::string id = b->S("MarkCollectionId");
                if(!id.empty()) w.Marks = Ctx->FindMarks(id);
                if(!w.Marks && b->B("UseMarks") && w.WaveType == WtDecayingSine && !Ctx->marks.empty())
                {
                    w.Marks = &Ctx->marks.front();
                }
            }
            Waves.push_back(std::move(w));
        }
    }

    void SetupRender() override
    {
        LoadWaves();

        bufWi = BufferWi;
        bufHt = BufferHt;
        frame50ms = 0;
        frameTimeAcc = 0;

        double matrixWidth;
        if(Positioning == TargetPositioning::Strings)
        {
            matrixWidth = BufferWi;
        }
        else
        {
            /*---------------------------------------------*\
            | In Location mode Vixen's MaxPixelsPerString   |
            | still comes from the string analysis          |
            | (CalculateStringCounts), not from the virtual |
            | buffer the framework sets up, so recompute it |
            | from the leaf parents here.                   |
            \*---------------------------------------------*/
            int maxPixels = 0;
            if(Tree)
            {
                std::vector<NodeId> strings = Tree->LeafParents(TargetNodes);
                for(const NodeId& sn : strings)
                {
                    maxPixels = std::max(maxPixels, (int)Tree->LeafNodes(sn).size());
                }
            }
            matrixWidth = maxPixels;
        }
        /* Vixen divides by zero here (no strings); fall back to one column */
        speedIncrement = matrixWidth > 0 ? (int)std::round(BufferWi / matrixWidth) : 1;

        for(Waveform& wave : Waves)
        {
            wave.SawToothMinY = INT_MAX;
            wave.SawToothMaxY = 0;
            wave.SawToothX = 0;
            wave.DecayFactor = 0;
            wave.Degrees = 0;
            wave.TriangleCounter = 0;
            wave.Pixels.clear();

            if(wave.Direction == DirRightToLeft || wave.Direction == DirLeftToRight)
            {
                wave.BufferHt = bufHt;
                wave.BufferWi = bufWi;
            }
            else
            {
                wave.BufferHt = bufWi;
                wave.BufferWi = bufHt;
            }

            if(wave.WaveType == WtFractalIvey)
            {
                InitializeFractalIveyData(wave);
            }

            wave.WindowStart = 0;
            wave.WindowStop  = (int)(wave.BufferWi * (wave.WindowPercentage / 100.0));

            if(wave.PrimeWave)
            {
                for(int primeFrame = 0; primeFrame < wave.BufferWi; primeFrame++)
                {
                    double intervalPos = GetEffectTimeIntervalPosition(primeFrame);
                    double f = intervalPos * 100;
                    RenderWave(wave, primeFrame, wave.Mirror,
                               CalculateWaveFrequency(wave, f), CalculateWaveThickness(wave, f),
                               CalculateWaveHeight(wave, f), CalculateWaveSpeed(wave, f, false),
                               CalculateWaveYOffset(wave, f), wave.Color.GetColorAt(intervalPos),
                               wave.WaveType, wave.PhaseShift, nullptr, wave.Direction);
                }
            }
        }
    }

    void CleanUpRender() override
    {
        Waves.clear();
    }

    /*-----------------------------------------------------*\
    | Per frame                                             |
    \*-----------------------------------------------------*/
    void RenderEffect(int frameNum, PixelFrameBuffer& frameBuffer) override
    {
        double intervalPos = GetEffectTimeIntervalPosition(frameNum);
        double intervalPosFactor = intervalPos * 100;

        frameTimeAcc += FrameTime;

        if(frameTimeAcc >= 50)
        {
            int logicalFrames = frameTimeAcc / 50;
            for(int index = 0; index < logicalFrames; index++)
            {
                for(Waveform& wave : Waves)
                {
                    if(wave.PrimeWave)
                    {
                        frame50ms += wave.BufferWi;
                    }

                    PixelFrameBuffer* waveFrameBuffer = (index == logicalFrames - 1) ? &frameBuffer : nullptr;

                    RenderWave(wave, frame50ms, wave.Mirror,
                               CalculateWaveFrequency(wave, intervalPosFactor),
                               CalculateWaveThickness(wave, intervalPosFactor),
                               CalculateWaveHeight(wave, intervalPosFactor),
                               CalculateWaveSpeed(wave, intervalPosFactor, true),
                               CalculateWaveYOffset(wave, intervalPosFactor),
                               wave.Color.GetColorAt(intervalPos),
                               wave.WaveType, wave.PhaseShift, waveFrameBuffer, wave.Direction);
                }
                frame50ms++;
                frameTimeAcc -= 50;
            }
        }
        else
        {
            /* Faster than 20 Hz: repeat the last wave data */
            for(Waveform& wave : Waves)
            {
                RenderColumns(wave, &frameBuffer, wave.Direction, CalculateWaveSpeed(wave, intervalPosFactor, true), false);
            }
        }
    }

    /*-----------------------------------------------------*\
    | Curve scaling                                         |
    \*-----------------------------------------------------*/
    int CalculateWaveSpeed(const Waveform& w, double intervalPos, bool allowZero) const
    {
        int speed = (int)BankersRound(ScaleCurveToValue(w.Speed.GetValue(intervalPos), MaxWaveVelocity * speedIncrement, 0));
        if(speed == 0 && !allowZero) speed = 1;
        return speed;
    }

    int CalculateWaveThickness(const Waveform& w, double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(w.Thickness.GetValue(intervalPos), MaxWaveThickness, 0));
    }

    int CalculateWaveFrequency(const Waveform& w, double intervalPos) const
    {
        int frequency = (int)BankersRound(ScaleCurveToValue(w.Frequency.GetValue(intervalPos), MaxWaveFrequency, MinWaveFrequency));
        if(frequency == 0) frequency = 1;
        return frequency;
    }

    int CalculateWaveHeight(const Waveform& w, double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(w.Height.GetValue(intervalPos), MaxWaveHeight, 0));
    }

    int CalculateWaveYOffset(const Waveform& w, double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(w.YOffset.GetValue(intervalPos), MaxWaveYOffset, MinWaveYOffset));
    }

    /*-----------------------------------------------------*\
    | Column helpers                                        |
    \*-----------------------------------------------------*/
    static int CalculateBottomOfWave(double ystart, double r, int thicknessWave)
    {
        return SatInt(std::floor(ystart - (r * (thicknessWave / 100.0))));
    }

    static int CalculateTopOfWave(double ystart, double r, int thicknessWave)
    {
        return SatInt(std::ceil(ystart + (r * (thicknessWave / 100.0))));
    }

    static void CalculateTopAndBottomOfWave(double yStart, double r, int waveThickness, int& y1, int& y2)
    {
        y1 = CalculateBottomOfWave(yStart, r, waveThickness);
        y2 = CalculateTopOfWave(yStart, r, waveThickness);
        if(y2 <= y1) y2 = y1 + 1;
    }

    static void PopulateYPositions(int y1, int y2, int roundedWaveYOffset, PixelColumn& column, const Waveform& wave, Color fillColor)
    {
        for(int yNew = y1, y = 0; yNew < y2; yNew++, y++)
        {
            if(wave.ColorHandling == ColorAcross)
            {
                fillColor = wave.Color.GetColorAt((double)(((float)y) / (y2 - y1)));
            }
            column.emplace_back(fillColor, yNew + roundedWaveYOffset);
        }
    }

    static void PopulateYCoordinates(int y1, int y2, double yc, Waveform& wave, int yoffset, bool mirrorWave, const Color& fillColor)
    {
        wave.Pixels.emplace_back();
        PixelColumn& column = wave.Pixels.back();

        double waveYOffset = (wave.BufferHt / 2.0) * (yoffset * 0.01);
        int roundedWaveYOffset = (int)BankersRound(waveYOffset);

        PopulateYPositions(y1, y2, roundedWaveYOffset, column, wave, fillColor);

        if(mirrorWave)
        {
            int y1mirror = SatInt(yc + (yc - y1));
            int y2mirror = SatInt(yc + (yc - y2));
            if(y1mirror < y2mirror)
            {
                y1 = y1mirror;
                y2 = y2mirror;
            }
            else
            {
                y2 = y1mirror;
                y1 = y2mirror;
            }
            PopulateYPositions(y1, y2, roundedWaveYOffset, column, wave, fillColor);
        }
    }

    void GrowAndShrink(bool mirrorWave, int numberWaves, int thicknessWave, int waveHeight, int wspeed, int yoffset,
                       const Color& fillColor, int angleOffset, PixelFrameBuffer* frameBuffer, Waveform& wave,
                       int direction, ColumnRenderer renderColumn)
    {
        if(wave.MovementType == MoveGrowAndShrink && (int)wave.Pixels.size() >= wave.BufferWi)
        {
            wave.Shrink = true;
        }

        if(!wave.Shrink)
        {
            for(int s = 0; s < wspeed; s++)
            {
                (this->*renderColumn)(wave, angleOffset, waveHeight, numberWaves, thicknessWave, mirrorWave, yoffset, fillColor);
            }
        }
        else
        {
            for(int s = 0; s < wspeed; s++)
            {
                /* QueueExtension.Pop: removes the most recently added column */
                if(!wave.Pixels.empty()) wave.Pixels.pop_back();
            }
            if(wave.Pixels.empty())
            {
                wave.Shrink = false;
            }
        }

        RenderColumns(wave, frameBuffer, direction, wspeed, true);
    }

    void RenderColumns(Waveform& wave, PixelFrameBuffer* frameBuffer, int direction, int wspeed, bool updateWindow)
    {
        while((int)wave.Pixels.size() > wave.BufferWi)
        {
            wave.Pixels.pop_front();
        }

        if(updateWindow)
        {
            wave.WindowStart += wspeed;
            wave.WindowStop  += wspeed;
            if(wave.WindowStart >= wave.BufferWi)
            {
                wave.WindowStart = 0;
                wave.WindowStop  = (int)(wave.BufferWi * (wave.WindowPercentage / 100.0));
            }
        }

        for(int index = 0; index < (int)wave.Pixels.size(); index++)
        {
            const PixelColumn& column = wave.Pixels[index];
            for(const auto& px : column)
            {
                int yPos = px.second;
                switch(direction)
                {
                    case DirLeftToRight: RenderPixelToFrameBuffer(wave, index, index, yPos, px.first, frameBuffer); break;
                    case DirBottomToTop: RenderPixelToFrameBuffer(wave, index, yPos, index, px.first, frameBuffer); break;
                    case DirRightToLeft: RenderPixelToFrameBuffer(wave, index, wave.BufferWi - index - 1, yPos, px.first, frameBuffer); break;
                    default:             RenderPixelToFrameBuffer(wave, index, yPos, wave.BufferWi - index - 1, px.first, frameBuffer); break;
                }
            }
        }
    }

    static void RenderPixelToFrameBuffer(const Waveform& wave, int rawIndex, int x, int y, const Color& fillColor, PixelFrameBuffer* frameBuffer)
    {
        if(!frameBuffer) return;
        if(wave.MovementType == MoveSnake)
        {
            if(wave.WindowStart <= rawIndex && rawIndex <= wave.WindowStop)
            {
                frameBuffer->SetPixel(x, y, fillColor);
            }
        }
        else
        {
            frameBuffer->SetPixel(x, y, fillColor);
        }
    }

    static double Sine(double degree)
    {
        return std::sin(degree * Pi180);
    }

    void RenderWave(Waveform& wave, int frame, bool mirrorWave, int numberOfWaves, int thicknessWave, int waveHeight,
                    int wspeed, int yoffset, const Color& fillColor, int waveType, int angleOffset,
                    PixelFrameBuffer* frameBuffer, int direction)
    {
        switch(waveType)
        {
            case WtSine:
                GrowAndShrink(mirrorWave, numberOfWaves, thicknessWave, waveHeight, wspeed, yoffset, fillColor,
                              angleOffset, frameBuffer, wave, direction, &FxWave::RenderColumnSine);
                break;
            case WtSquare:
                GrowAndShrink(mirrorWave, numberOfWaves, thicknessWave, waveHeight, wspeed * 2, yoffset, fillColor,
                              angleOffset, frameBuffer, wave, direction, &FxWave::RenderSquareColumn);
                break;
            case WtTriangle:
                GrowAndShrink(mirrorWave, numberOfWaves, thicknessWave, waveHeight, wspeed, yoffset, fillColor,
                              angleOffset, frameBuffer, wave, direction, &FxWave::RenderColumnTriangle);
                break;
            case WtFractalIvey:
                RenderIveyWave(wave, numberOfWaves, thicknessWave, mirrorWave, fillColor, frameBuffer, frame, wspeed * 2, direction);
                break;
            case WtDecayingSine:
                RenderDecayingSineWave(wave, frame, mirrorWave, numberOfWaves, thicknessWave, waveHeight, wspeed, yoffset,
                                       fillColor, angleOffset, frameBuffer, direction);
                break;
            case WtSawtooth:
                GrowAndShrink(mirrorWave, numberOfWaves, thicknessWave, waveHeight, wspeed, yoffset, fillColor,
                              angleOffset, frameBuffer, wave, direction, &FxWave::RenderSawToothColumn);
                break;
            default:
                break;
        }
    }

    static void RenderVerticalLines(Waveform& wave, int y1, int y2, int yOffset, bool mirrorWave, int lines, const Color& fillColor)
    {
        for(int x = 0; x < lines; x++)
        {
            PopulateYCoordinates(y1, y2, wave.YC(), wave, yOffset, mirrorWave, fillColor);
        }
    }

    /*-----------------------------------------------------*\
    | Fractal Ivey                                          |
    \*-----------------------------------------------------*/
    void RenderIveyWave(Waveform& wave, int numberWaves, int waveThickness, bool mirrorWave, const Color& fillColor,
                        PixelFrameBuffer* frameBuffer, int frame, int wspeed, int direction)
    {
        int state = frame * wspeed;

        for(int x = 0; x < wave.BufferWi; x++)
        {
            int yStart = 0;
            LoopControl lc = RenderFractalIveyWave(wave, state, numberWaves, x, yStart);
            if(lc == LoopControl::BreakLoop) break;
            if(lc == LoopControl::ContinueLoop) continue;

            int y1 = 0;
            int y2 = 0;
            double r = wave.YC();
            CalculateTopAndBottomOfWave(yStart, r, waveThickness, y1, y2);
            PopulateYCoordinates(y1, y2, wave.YC(), wave, 0, mirrorWave, fillColor);
        }

        RenderColumns(wave, frameBuffer, direction, wspeed, true);
        wave.Pixels.clear();
    }

    static LoopControl RenderFractalIveyWave(const Waveform& wave, int state, int numberOfWaves, int x, int& ystart)
    {
        int effX = x + wave.BufferWi * (state / 2 / wave.BufferWi);

        if(effX >= numberOfWaves * wave.BufferWi)
        {
            return LoopControl::BreakLoop;
        }

        bool ok = (effX <= state / 2);
        if(!ok)
        {
            return LoopControl::ContinueLoop;
        }

        /* Vixen would throw if the frequency curve grew past the */
        /* initialised table; stop drawing instead.               */
        if(effX < 0 || effX >= (int)wave.IveyYValues.size())
        {
            return LoopControl::BreakLoop;
        }
        ystart = wave.IveyYValues[effX] / 2;
        return LoopControl::Normal;
    }

    void InitializeFractalIveyData(Waveform& wave)
    {
        int numberOfWaves = CalculateWaveFrequency(wave, 0);
        int delay = 0;
        int delta = 0;
        int count = numberOfWaves * wave.BufferWi;

        wave.IveyYValues.assign(std::max(count, 0), 0);

        for(int x1 = 0; x1 < count; ++x1)
        {
            wave.IveyYValues[x1] = SatInt((delay-- > 0) ? (double)(wave.IveyYValues[x1 - 1] + delta) : 2 * wave.YC());
            if(wave.IveyYValues[x1] >= 2 * wave.BufferHt) { delta = -2; wave.IveyYValues[x1] = 2 * wave.BufferHt - 1; if(delay > 1) delay = 1; }
            if(wave.IveyYValues[x1] < 0) { delta = 2; wave.IveyYValues[x1] = 0; if(delay > 1) delay = 1; }
            if(delay < 1)
            {
                delta = (Rand.Next() % 7) - 3;
                delay = 2 + (Rand.Next() % 3);
            }
        }
    }

    /*-----------------------------------------------------*\
    | Square                                                |
    \*-----------------------------------------------------*/
    void RenderSquareColumn(Waveform& wave, int angleOffset, int waveHeight, int numberOfWaves, int thicknessWave,
                            bool mirrorWave, int yoffset, const Color& fillColor)
    {
        double sinradMinus1 = Sine(wave.Degrees + angleOffset);
        wave.Degrees += wave.GetDegreesPerX(numberOfWaves);
        double sinrad = Sine(wave.Degrees + angleOffset);

        int y1 = 0;
        int y2 = 0;
        bool verticalLine = CalcSquareWave(wave, thicknessWave, waveHeight, sinrad, sinradMinus1, y1, y2, wave.YC(), (int)wave.Pixels.size());

        PopulateYCoordinates(y1, y2, wave.YC(), wave, yoffset, mirrorWave, fillColor);

        if(verticalLine)
        {
            RenderVerticalLines(wave, y1, y2, yoffset, mirrorWave, wave.LastWaveThickness - 1, fillColor);
        }
    }

    static bool CalcSquareWave(Waveform& wave, int thicknessWave, int waveHeight, double sinrad, double sinradMinus1,
                               int& y1, int& y2, double yc, int x)
    {
        bool verticalLine = false;

        if(MathSign(sinrad) != MathSign(sinradMinus1) && x != 1)
        {
            y1 = SatInt(yc - yc * (waveHeight / 100.0));
            y2 = SatInt(std::ceil(yc + yc * (waveHeight / 100.0)));
            verticalLine = true;
        }
        else if(sinrad > 0.0)
        {
            y1 = SatInt(yc + 1 + yc * (waveHeight / 100.0) * ((100.0 - thicknessWave) / 100.0));
            y2 = SatInt(std::ceil(yc + yc * (waveHeight / 100.0)));
        }
        else
        {
            y1 = SatInt(yc - yc * (waveHeight / 100.0));
            y2 = SatInt(yc - yc * (waveHeight / 100.0) * ((100.0 - thicknessWave) / 100.0));
        }

        if(y1 < 0) y1 = 0;
        if(y2 < 1) y2 = 1;
        if(y1 > wave.BufferHt - 1) y1 = wave.BufferHt - 1;
        if(y2 > wave.BufferHt) y2 = wave.BufferHt;
        if(y2 <= y1) y2 = y1 + 1;

        if(!verticalLine)
        {
            wave.LastWaveThickness = y2 - y1;
        }
        return verticalLine;
    }

    /*-----------------------------------------------------*\
    | Triangle                                              |
    \*-----------------------------------------------------*/
    void RenderColumnTriangle(Waveform& wave, int angleOffset, int waveHeight, int numberOfWaves, int thicknessWave,
                              bool mirrorWave, int yoffset, const Color& fillColor)
    {
        int ystart = CalculateYStartTriangleWave(wave, numberOfWaves, waveHeight, wave.TriangleCounter + angleOffset);
        wave.TriangleCounter++;

        int y1 = 0;
        int y2 = 0;
        double r = wave.YC();
        CalculateTopAndBottomOfWave(ystart, r, thicknessWave, y1, y2);
        PopulateYCoordinates(y1, y2, wave.YC(), wave, yoffset, mirrorWave, fillColor);
    }

    static int CalculateYStartTriangleWave(const Waveform& wave, int numberOfWaves, int waveHeight, int x)
    {
        double waves = numberOfWaves / 180.0 / 5;
        int amp = wave.BufferHt * waveHeight / 100;
        int yStart;
        if(amp == 0)
        {
            yStart = 0;
        }
        else
        {
            yStart = (wave.BufferHt - amp) / 2 + std::abs(SatInt(x * waves) % (2 * amp) - amp);
        }
        if(yStart > wave.BufferHt - 1)
        {
            yStart = wave.BufferHt - 1;
        }
        return yStart;
    }

    /*-----------------------------------------------------*\
    | Sawtooth                                              |
    \*-----------------------------------------------------*/
    void RenderSawToothColumn(Waveform& wave, int angleOffset, int waveHeight, int numberOfWaves, int thicknessWave,
                              bool mirrorWave, int yoffset, const Color& fillColor)
    {
        int toothGap = 0;
        double m = CalculateSlopeOfSawTooth(wave, numberOfWaves, waveHeight, toothGap);

        double sinradMinus1 = Sine(wave.Degrees + angleOffset);

        /* Integer division, as in Vixen */
        double degreePerX = numberOfWaves / wave.BufferWi;
        wave.Degrees += degreePerX;

        double sinrad = Sine(wave.Degrees + angleOffset);

        int y1 = CalculateBottomOfWave((int)wave.YC(), wave.YC(), waveHeight);

        int ystart = CalculateYPositionOnSawtooth(wave, sinrad, sinradMinus1, m, toothGap, y1);

        bool verticalLine = IsVerticalLine(sinrad, sinradMinus1);

        int y2 = 0;
        if(verticalLine)
        {
            y1 = wave.SawToothMinY;
            y2 = wave.SawToothMaxY;
        }
        else
        {
            double r = wave.YC();
            CalculateTopAndBottomOfWave(ystart, r, thicknessWave, y1, y2);
            wave.LastWaveThickness = y2 - y1;
        }

        if(wave.SawToothMaxY < y2) wave.SawToothMaxY = y2;
        if(wave.SawToothMinY > y1) wave.SawToothMinY = y1;

        PopulateYCoordinates(y1, y2, wave.YC(), wave, yoffset, mirrorWave, fillColor);

        if(verticalLine)
        {
            RenderVerticalLines(wave, y1, y2, yoffset, mirrorWave,
                                wave.LastWaveThickness - (wave.LastSawToothY - wave.LastLastSawToothY), fillColor);
        }

        wave.LastLastSawToothY = wave.LastSawToothY;
        wave.LastSawToothY = ystart;
    }

    static int CalculateYPositionOnSawtooth(Waveform& wave, double sinrad, double sinradMinus1, double m,
                                            int horizontalGapBetweenTeeth, int yc)
    {
        bool sinradPositive = sinrad >= 0;
        bool sinradMinus1Negative = sinradMinus1 < 0;

        if((sinradPositive && sinradMinus1Negative) || wave.SawToothX >= horizontalGapBetweenTeeth)
        {
            wave.SawToothX = 1;
        }
        else
        {
            wave.SawToothX++;
        }
        return SatInt(yc + m * wave.SawToothX);
    }

    static int FindToothGap(double degreePerX)
    {
        return SatInt(std::ceil(360.0 / degreePerX));
    }

    static double CalculateSlopeOfSawTooth(const Waveform& wave, int numberOfWaves, int waveHeight, int& toothGap)
    {
        /* Integer division, as in Vixen */
        double degreePerX = numberOfWaves / wave.BufferWi;
        toothGap = FindToothGap(degreePerX);

        int y1 = SatInt(wave.YC() - wave.YC() * (waveHeight / 100.0));
        int y2 = SatInt(wave.YC() + wave.YC() * (waveHeight / 100.0));
        double rise = (y2 - y1);
        return rise / toothGap;
    }

    static bool IsVerticalLine(double sinrad, double sinradMinus1)
    {
        return sinrad >= 0 && sinradMinus1 < 0;
    }

    /*-----------------------------------------------------*\
    | Sine                                                  |
    \*-----------------------------------------------------*/
    void RenderColumnSine(Waveform& wave, int angleOffset, int waveHeight, int numberOfWaves, int waveThickness,
                          bool mirrorWave, int yOffset, const Color& fillColor)
    {
        double sinrad = Sine(wave.Degrees + angleOffset);
        wave.Degrees += wave.GetDegreesPerX(numberOfWaves);
        RenderColumnSineY(sinrad, waveHeight, waveThickness, yOffset, mirrorWave, wave, wave.YC(), fillColor);
    }

    static void RenderColumnSineY(double sinrad, int waveHeight, int waveThickness, int yOffset, bool mirrorWave,
                                  Waveform& wave, double r, const Color& fillColor)
    {
        double ystart = r * (waveHeight / 100.0) * sinrad + wave.YC();
        int y1 = 0;
        int y2 = 0;
        CalculateTopAndBottomOfWave(ystart, r, waveThickness, y1, y2);
        PopulateYCoordinates(y1, y2, wave.YC(), wave, yOffset, mirrorWave, fillColor);
    }

    /*-----------------------------------------------------*\
    | Decaying sine                                         |
    \*-----------------------------------------------------*/
    void RenderDecayingSineWave(Waveform& wave, int frame, bool mirrorWave, int numberOfWaves, int waveThickness,
                                int waveHeight, int wspeed, int yOffset, const Color& fillColor, int angleOffset,
                                PixelFrameBuffer* frameBuffer, int direction)
    {
        int state = frame * wspeed;

        double r = wave.YC();
        r -= wave.DecayFactor;
        wave.DecayFactor += speedIncrement;

        if(r <= 0)
        {
            if(IsMarkActive(wave, frame))
            {
                wave.DecayFactor = 0;
            }
            else
            {
                r = 0;
            }
        }
        else
        {
            if(wave.Marks && IsMarkActive(wave, frame))
            {
                wave.DecayFactor = 0;
            }
        }

        for(int x = 0; x < wave.BufferWi; x++)
        {
            double sinrad = Sine(x * wave.GetDegreesPerX(numberOfWaves) + state + angleOffset);
            RenderColumnSineY(sinrad, waveHeight, waveThickness, yOffset, mirrorWave, wave, r, fillColor);
        }

        RenderColumns(wave, frameBuffer, direction, wspeed, true);
        wave.Pixels.clear();
    }

    bool IsMarkActive(const Waveform& wave, int frameNum) const
    {
        bool markActive = true;
        if(wave.Marks)
        {
            double msIntoEffect = (double)FrameTime * frameNum;
            double now = Ctx->startMs + msIntoEffect;
            std::vector<Mark> left = MarksInclusiveOfTime(*wave.Marks, now, Ctx->startMs + TimeSpanMs);
            markActive = false;
            if(!left.empty())
            {
                const Mark& mark = left[0];
                if(mark.startMs <= now && now <= mark.startMs + mark.durationMs)
                {
                    markActive = true;
                }
            }
        }
        return markActive;
    }
};

SEQ_REGISTER_EFFECT(FxWave, "Wave", "Wave", "Pixel Lighting", 90, 170, 230,
                    "Applies a wave effect to pixel elements.")

}
