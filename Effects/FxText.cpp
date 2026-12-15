/*---------------------------------------------------------*\
| FxText.cpp                                                |
|                                                           |
|   Port of the Vixen 3 Text effect                         |
|   (VixenModules.Effect.Text). Text is drawn into an       |
|   off-screen image exactly as Vixen draws it with GDI+    |
|   (single bit per pixel, linear gradient brushes) and the |
|   image is copied into the pixel buffer.                  |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QString>
#include <QStringList>
#include <QTransform>

namespace Seq
{

namespace
{

/*---------------------------------------------------------*\
| GDI+ emulation helpers                                    |
\*---------------------------------------------------------*/

/* System.Drawing.Drawing2D.LinearGradientMode */
enum class LgMode { Horizontal, Vertical, ForwardDiagonal, BackwardDiagonal };

/*---------------------------------------------------------*\
| LinearGradientBrush(rect, Black, Black, mode) with        |
| InterpolationColors = gradient.GetColorBlend(). The brush |
| uses GDI+'s default Tile wrap mode and its scalable-angle |
| diagonals (colour constant along the other diagonal).     |
\*---------------------------------------------------------*/
struct LgBrush
{
    ColorGradient   grad;
    double          x    = 0;
    double          y    = 0;
    double          w    = 1;
    double          h    = 1;
    LgMode          mode = LgMode::Horizontal;

    LgBrush() = default;
    LgBrush(const ColorGradient& g, double X, double Y, double W, double H, LgMode m)
        : grad(g), x(X), y(Y), w(W), h(H), mode(m) {}

    Color At(double px, double py) const
    {
        if(w <= 0 || h <= 0) return grad.GetColorAt(0);
        double u = (px - x) / w;
        double v = (py - y) / h;
        double t;
        switch(mode)
        {
            case LgMode::Vertical:          t = v;                   break;
            case LgMode::ForwardDiagonal:   t = (u + v) / 2.0;       break;
            case LgMode::BackwardDiagonal:  t = ((1.0 - u) + v) / 2.0; break;
            default:                        t = u;                   break;
        }
        t -= std::floor(t);
        return grad.GetColorAt(t);
    }
};

/*---------------------------------------------------------*\
| A Bitmap + Graphics pair. Shapes and text are rasterised  |
| (aliased) into a mask, then each covered pixel is filled  |
| from the brush evaluated in world (untransformed) space,  |
| as GDI+ does with a transformed Graphics.                 |
\*---------------------------------------------------------*/
class GdiCanvas
{
public:
    GdiCanvas(int w, int h)
        : img(std::max(w, 1), std::max(h, 1), QImage::Format_ARGB32),
          mask(std::max(w, 1), std::max(h, 1), QImage::Format_ARGB32)
    {
        img.fill(0);
        /* 96 DPI, as a GDI+ bitmap with the display scale removed */
        img.setDotsPerMeterX(3780);
        img.setDotsPerMeterY(3780);
        mask.setDotsPerMeterX(3780);
        mask.setDotsPerMeterY(3780);
    }

    QImage      img;
    QImage      mask;
    QTransform  xf;

    void Paint(const std::function<void(QPainter&)>& draw, const LgBrush& brush, QRect devBounds)
    {
        mask.fill(0);
        {
            QPainter p(&mask);
            p.setRenderHint(QPainter::Antialiasing, false);
            p.setRenderHint(QPainter::TextAntialiasing, false);
            p.setTransform(xf);
            draw(p);
        }
        bool invertible = false;
        QTransform inv = xf.inverted(&invertible);
        QRect r = devBounds.intersected(mask.rect());
        for(int y = r.top(); y <= r.bottom(); y++)
        {
            const QRgb* m = reinterpret_cast<const QRgb*>(mask.constScanLine(y));
            QRgb*       d = reinterpret_cast<QRgb*>(img.scanLine(y));
            for(int x = r.left(); x <= r.right(); x++)
            {
                if(qAlpha(m[x]) == 0) continue;
                QPointF wpt = invertible ? inv.map(QPointF(x + 0.5, y + 0.5)) : QPointF(x + 0.5, y + 0.5);
                Color c = brush.At(wpt.x(), wpt.y());
                if(c.a == 0) continue;
                d[x] = SourceOver(d[x], c);
            }
        }
    }

private:
    static QRgb SourceOver(QRgb dst, const Color& c)
    {
        int da = qAlpha(dst);
        if(c.a == 255 || da == 0) return qRgba(c.r, c.g, c.b, c.a);
        double sa = c.a / 255.0;
        double dA = da / 255.0;
        double oa = sa + dA * (1.0 - sa);
        auto ch = [&](int s, int d) { return (int)std::lround((s * sa + d * dA * (1.0 - sa)) / oa); };
        return qRgba(ch(c.r, qRed(dst)), ch(c.g, qGreen(dst)), ch(c.b, qBlue(dst)), (int)std::lround(oa * 255.0));
    }
};

struct SizeF
{
    double Width  = 0;
    double Height = 0;
};

/*---------------------------------------------------------*\
| A System.Drawing.Font at 96 DPI with GDI+ string metrics: |
| MeasureString adds 1/6 em padding either side and drops   |
| trailing spaces; DrawString draws the glyphs 1/6 em in    |
| from the given point with the top of the line at y.       |
\*---------------------------------------------------------*/
class GdiFont
{
public:
    GdiFont(const FontSpec& spec, double points, QPaintDevice* dev)
    {
        valid = points > 0 && std::isfinite(points);
        if(!valid) return;
        font = QFont(QString::fromStdString(spec.family));
        font.setPointSizeF(points);
        font.setBold(spec.bold);
        font.setItalic(spec.italic);
        font.setStyleStrategy(QFont::NoAntialias);
        fm      = std::make_unique<QFontMetricsF>(font, dev);
        em      = points * 96.0 / 72.0;
        pad     = em / 6.0;
        ascent  = fm->ascent();
        line    = fm->lineSpacing();
    }

    bool    valid   = false;
    QFont   font;
    std::unique_ptr<QFontMetricsF> fm;
    double  em      = 0;
    double  pad     = 0;
    double  ascent  = 0;
    double  line    = 0;

    static QStringList Lines(const QString& s)
    {
        QString t = s;
        t.remove(QChar('\r'));
        return t.split(QChar('\n'));
    }

    double Advance(const QString& s) const
    {
        return valid ? fm->horizontalAdvance(s) : 0.0;
    }

    SizeF Measure(const QString& s) const
    {
        SizeF out;
        if(!valid || s.isEmpty()) return out;
        QStringList lines = Lines(s);
        double w = 0;
        for(QString l : lines)
        {
            if(l.trimmed().isEmpty())
            {
                l.clear();
            }
            else
            {
                while(l.endsWith(QChar(' '))) l.chop(1);
            }
            w = std::max(w, fm->horizontalAdvance(l));
        }
        out.Width  = w + 2.0 * pad;
        out.Height = lines.size() * line;
        return out;
    }

    /* Graphics.DrawString(text, font, brush, point) or, with a clip, (..., RectangleF, format) */
    void Draw(GdiCanvas& c, const QString& s, const LgBrush& brush, double x, double y, const QRectF* clip = nullptr) const
    {
        if(!valid || s.isEmpty()) return;
        QStringList lines = Lines(s);
        double maxAdv = 0;
        for(const QString& l : lines) maxAdv = std::max(maxAdv, fm->horizontalAdvance(l));
        QRectF world(x - em, y - em, maxAdv + 2.0 * pad + 2.0 * em, lines.size() * line + 2.0 * em);
        if(clip) world = world.intersected(*clip);
        if(world.isEmpty()) return;
        QRect dev = c.xf.mapRect(world).toAlignedRect().adjusted(-2, -2, 2, 2);
        c.Paint([&](QPainter& p)
        {
            p.setFont(font);
            p.setPen(QColor(255, 255, 255, 255));
            if(clip) p.setClipRect(*clip);
            for(int i = 0; i < lines.size(); i++)
            {
                p.drawText(QPointF(x + pad, y + i * line + ascent), lines[i]);
            }
        }, brush, dev);
    }
};

/*---------------------------------------------------------*\
| Text effect enums                                         |
\*---------------------------------------------------------*/
enum class TextSource       { None, MarkCollection, MarkCollectionLabels };
enum class TextDuration     { AutoFit, MarkDuration, UserDefined };
enum class TextFade         { None, In, Out, InOut };
enum class TextDirection    { Left, Right, Up, Down, Rotate, None, Explode, Fall };
enum class TextMode         { Normal, Rotated };
enum class TextCycleMode    { Character, Word };
enum class GradientMode
{
    AcrossText, AcrossElement, VerticalAcrossText, VerticalAcrossElement,
    DiagonalAcrossText, DiagonalAcrossElement, BackwardDiagonalAcrossText, BackwardDiagonalAcrossElement
};

const QString kNewLine = QStringLiteral("\r\n");    /* Environment.NewLine */

struct TextClass
{
    QStringList Text;
    int         StartFrame     = 0;
    int         Frame          = 0;
    int         EndFrame       = 0;
    int         CharacterStart = 0;
};

struct DirectionClass
{
    double  XOffset = 0;
    double  YOffset = 0;
    double  Delta   = 0;
};

/* Convert.ToInt32(double): banker's rounding */
int ToInt32(double v)
{
    return (int)BankersRound(v);
}

/* C# integer modulo for indexing; Vixen would throw on a negative index */
int ModIndex(int i, int n)
{
    if(n <= 0) return 0;
    int r = i % n;
    return r < 0 ? 0 : r;
}

}

/*---------------------------------------------------------*\
| Text                                                      |
\*---------------------------------------------------------*/
class FxText : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        auto src = [](const PropertyBag& b) { return (TextSource)b.I("TextSource"); };
        auto dir = [](const PropertyBag& b) { return (TextDirection)b.I("Direction"); };

        /*-------------------------------------------------*\
        | Config                                            |
        \*-------------------------------------------------*/
        s.Enum("TextSource", "Text Trigger", "Config", 0, {"None", "Mark Collection", "Mark Collection - Labels"}).description =
            "Use standard Text with no external trigger, Marks to trigger when words are shown or Marks to trigger and use Mark Labels to display.";

        PropDesc& mc = s.MarkCollection("MarkCollectionId", "Mark Collection", "Config");
        mc.description = "Mark Collection that has the time position to display each word.";
        mc.visible = [src](const PropertyBag& b) { return src(b) != TextSource::None; };

        PropDesc& td = s.Enum("TextDuration", "Text Duration", "Config", 0, {"Auto Fit", "Mark duration", "User defined"});
        td.description = "Adjusts the way the text duration is used.";
        td.visible = [src](const PropertyBag& b) { return src(b) != TextSource::None; };

        PropDesc& tf = s.Enum("TextFade", "Text Fade", "Config", (int)TextFade::Out, {"None", "In", "Out", "In/Out"});
        tf.description = "Will fade the displayed text as per setting.";
        tf.visible = [src](const PropertyBag& b) { return src(b) != TextSource::None; };

        s.Enum("Direction", "Direction", "Config", (int)TextDirection::Left,
               {"Left", "Right", "Up", "Down", "Rotate", "None", "Explode", "Fall"}).description = "Controls the direction of the effect.";

        PropDesc& sp = s.Int("Speed", "Iterations", "Config", 1, 1, 20);
        sp.description = "Controls the number of times the pattern repeats over the timespan.";
        sp.visible = [src, dir](const PropertyBag& b)
        {
            return (src(b) == TextSource::None || !b.B("DirectionPerWord")) && dir(b) < TextDirection::Rotate;
        };

        PropDesc& tv = s.Int("TimeVisibleLength", "Time Visible Length (ms)", "Config", 750, 1, 10000);
        tv.description = "Shows each word for selected period of time up to the next word.";
        tv.visible = [src](const PropertyBag& b)
        {
            return src(b) != TextSource::None && (TextDuration)b.I("TextDuration") == TextDuration::UserDefined;
        };

        PropDesc& rt = s.Bool("RepeatText", "Repeat Text", "Config", false);
        rt.description = "When enabled will repeat the individual words if there are more Marks in the collection than the number of total words.";
        rt.visible = [src](const PropertyBag& b) { return src(b) == TextSource::MarkCollection; };

        PropDesc& dpw = s.Bool("DirectionPerWord", "Direction Per Word", "Config", false);
        dpw.description = "When enabled will move the text based on direction over the duration of each displayed word.";
        dpw.visible = [src, dir](const PropertyBag& b) { return src(b) != TextSource::None && dir(b) < TextDirection::Rotate; };

        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        PropDesc& yo = s.CurveP("YOffsetCurve", "Vertical Offset", "Movement", Curve({0.0, 100.0}, {50.0, 50.0}));
        yo.description = "Vertical Offset";
        yo.visible = [dir](const PropertyBag& b) { return dir(b) != TextDirection::Up && dir(b) != TextDirection::Down; };

        PropDesc& xo = s.CurveP("XOffsetCurve", "Horizontal Offset", "Movement", Curve({0.0, 100.0}, {50.0, 50.0}));
        xo.description = "Horizontal Offset";
        xo.visible = [dir](const PropertyBag& b) { return dir(b) != TextDirection::Left && dir(b) != TextDirection::Right; };

        PropDesc& an = s.CurveP("AngleCurve", "Angle", "Movement", Curve({0.0, 100.0}, {0.0, 100.0}));
        an.description = "Controls the rotation angle.";
        an.visible = [dir](const PropertyBag& b) { return dir(b) == TextDirection::Rotate; };

        PropDesc& ex = s.CurveP("ExplodePositionCurve", "Explode Position", "Movement", Curve({0.0, 100.0}, {50.0, 50.0}));
        ex.description = "Adjust the character position from centre point.";
        ex.visible = [dir](const PropertyBag& b) { return dir(b) == TextDirection::Explode; };

        PropDesc& fs = s.CurveP("FallSpeedCurve", "Fall Speed", "Movement", Curve({0.0, 100.0}, {10.0, 10.0}));
        fs.description = "Adjusts the speed of the falling characters.";
        fs.visible = [dir](const PropertyBag& b) { return dir(b) == TextDirection::Fall; };

        PropDesc& cs = s.Bool("CenterStop", "Centre Stop", "Movement", false);
        cs.description = "Moves the text into view and stops it in the centre.";
        cs.visible = [dir](const PropertyBag& b) { return dir(b) < TextDirection::Rotate; };

        PropDesc& es = s.Bool("EndStop", "End Stop", "Movement", false);
        es.description = "Moves the text into view and stops it at the end.";
        es.visible = [dir](const PropertyBag& b) { return dir(b) < TextDirection::Rotate; };

        /*-------------------------------------------------*\
        | Text                                              |
        \*-------------------------------------------------*/
        PropDesc& tl = s.Text("TextLines", "Text Line(s)", "Text", std::string(""));
        tl.description = "The text to be displayed.";
        tl.visible = [src](const PropertyBag& b) { return src(b) != TextSource::MarkCollectionLabels; };

        FontSpec f;
        f.family = "Arial";
        f.size   = 8.0;
        s.Font("Font", "Font", "Text", f).description = "The text font.";

        s.CurveP("FontScaleCurve", "Scale Font", "Text", Curve({0.0, 100.0}, {100.0, 100.0})).description = "Adjusts the Font size.";

        s.Bool("CenterText", "Centre Text", "Text", false).description = "Centre each line of text instead of left justified.";

        PropDesc& tm = s.Enum("TextMode", "Text Layout", "Text", 0, {"Normal", "Stacked"});
        tm.description = "Text Layout";
        tm.visible = [src](const PropertyBag& b) { return src(b) == TextSource::None; };

        /*-------------------------------------------------*\
        | Color                                             |
        \*-------------------------------------------------*/
        s.GradientList("Colors", "Text Colour Gradients", "Color", {ColorGradient(Colors::Red)}).description = "Controls the colour of the effect.";

        s.Bool("CycleColor", "Cycle Colour", "Color", false).description = "Cycle Colour";

        PropDesc& cm = s.Enum("CycleColorMode", "Cycle Mode", "Color", 0, {"Character", "Word"});
        cm.description = "Selects whether Cycle Colour advances per character or per word, including text displayed from marks.";
        cm.visible = [](const PropertyBag& b) { return b.B("CycleColor"); };

        s.Enum("GradientMode", "Gradient Mode", "Color", (int)GradientMode::AcrossElement,
               {"Across Text", "Across Element", "Vertical Across Text", "Vertical Across Element",
                "Diagonal Across Text", "Diagonal Across Element", "Reverse Diagonal Across Text", "Reverse Diagonal Across Element"})
            .description = "Controls how the gradient is applied to the effect.";

        s.Bool("UseBaseColor", "Use Base Colour", "Color", false).description = "Indicates if an underlying base colour should be used.";

        PropDesc& bc = s.ColorP("BaseColor", "Base Colour", "Color", Colors::Lime);
        bc.description = "Controls the base colour that will be used for the background of the effect.";
        bc.visible = [](const PropertyBag& b) { return b.B("UseBaseColor"); };

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve(Curve::Type::Flat100)).description =
            "Controls the brightness of the text in the effect.";

        PropDesc& bl = s.CurveP("BaseLevelCurve", "Base Colour Intensity", "Brightness", Curve(Curve::Type::Flat100));
        bl.description = "Controls the brightness of the base colour of the effect.";
        bl.visible = [](const PropertyBag& b) { return b.B("UseBaseColor"); };
    }

protected:
    void DoRender() override
    {
        /* PixelEffectBase reads these before SetupRender */
        UseBaseColor   = P->B("UseBaseColor");
        BaseColor      = P->C("BaseColor");
        BaseLevelCurve = P->Cv("BaseLevelCurve");
        PixelEffect::DoRender();
    }

    void SetupRender() override
    {
        source_       = (TextSource)P->I("TextSource");
        duration_     = (TextDuration)P->I("TextDuration");
        textFade_     = (TextFade)P->I("TextFade");
        direction_    = (TextDirection)P->I("Direction");
        speed_        = P->I("Speed");
        timeVisible_  = P->I("TimeVisibleLength");
        repeatText_   = P->B("RepeatText");
        dirPerWord_   = P->B("DirectionPerWord");
        centerStop_   = P->B("CenterStop");
        endStop_      = P->B("EndStop");
        centerText_   = P->B("CenterText");
        textMode_     = (TextMode)P->I("TextMode");
        cycleColor_   = P->B("CycleColor");
        cycleMode_    = (TextCycleMode)P->I("CycleColorMode");
        gradientMode_ = (GradientMode)P->I("GradientMode");
        fontSpec_     = P->F("Font");
        colors_       = P->GL("Colors");

        textLines_ = GdiFont::Lines(QString::fromStdString(P->S("TextLines")));

        textClass_.clear();
        dirClass_.clear();
        wordIteration_   = 0;
        characterNumber_ = 0;
        fade_            = 1;
        level_           = 1;
        text_            = PrepareTextLinesForRendering();

        if(source_ != TextSource::None) SetupMarks();

        if(Positioning == TargetPositioning::Locations)
        {
            /* Same visual size when switching between strings and locations */
            double sc = StringCount > 0 ? StringCount : 1;
            double newFontSize = ((sc - ((sc - fontSpec_.size) / 100) * 100)) * ((double)BufferHt / sc);
            fontPt_ = (int)newFontSize;
            return;
        }
        /* ScalingTools.GetScaleFactor(): 1 at the 96 DPI reference */
        fontPt_ = fontSpec_.size;
    }

    void CleanUpRender() override
    {
        text_.clear();
        textClass_.clear();
        dirClass_.clear();
        newFont_.reset();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        int bufferHt = BufferHt;
        int bufferWi = BufferWi;
        level_ = P->Cv("LevelCurve").GetValue(GetEffectTimeIntervalPosition(frame) * 100) / 100;

        GdiCanvas canvas(bufferWi, bufferHt);
        InitialRender(frame, canvas, bufferHt, bufferWi);
        if(text_.isEmpty() && !UseBaseColor) return;

        bool locations = Positioning == TargetPositioning::Locations;
        for(int x = 0; x < bufferWi; x++)
        {
            for(int y = 0; y < bufferHt; y++)
            {
                QRgb px = canvas.img.pixel(x, bufferHt - y - 1);
                if(px != 0)
                {
                    frameBuffer.SetPixel(x, y, Color((uint8_t)qAlpha(px), (uint8_t)qRed(px), (uint8_t)qGreen(px), (uint8_t)qBlue(px)));
                }
                else if(locations)
                {
                    /* CalculateLocationPixel: base colour or transparent */
                    frameBuffer.SetPixel(x, y, UseBaseColor ? BaseColor : Colors::Transparent);
                }
            }
        }
    }

private:
    /*-----------------------------------------------------*\
    | Settings                                              |
    \*-----------------------------------------------------*/
    TextSource      source_       = TextSource::None;
    TextDuration    duration_     = TextDuration::AutoFit;
    TextFade        textFade_     = TextFade::Out;
    TextDirection   direction_    = TextDirection::Left;
    int             speed_        = 1;
    int             timeVisible_  = 750;
    bool            repeatText_   = false;
    bool            dirPerWord_   = false;
    bool            centerStop_   = false;
    bool            endStop_      = false;
    bool            centerText_   = false;
    TextMode        textMode_     = TextMode::Normal;
    bool            cycleColor_   = false;
    TextCycleMode   cycleMode_    = TextCycleMode::Character;
    GradientMode    gradientMode_ = GradientMode::AcrossElement;
    FontSpec        fontSpec_;
    std::vector<ColorGradient> colors_;
    QStringList     textLines_;

    /*-----------------------------------------------------*\
    | Render state                                          |
    \*-----------------------------------------------------*/
    double          fontPt_          = 8;
    std::unique_ptr<GdiFont> newFont_;
    QStringList     text_;
    std::vector<TextClass>      textClass_;
    std::vector<DirectionClass> dirClass_;
    double          directionPosition_ = 0;
    double          fade_            = 1;
    double          level_           = 1;
    int             wordIteration_   = 0;
    double          explodePosition_ = 0;
    int             characterNumber_ = 0;
    double          fallSpeed_       = 0;
    int             maxTextSize_     = 0;

    /*-----------------------------------------------------*\
    | Helpers                                               |
    \*-----------------------------------------------------*/
    bool IsCharacterCycleEnabled() const { return cycleColor_ && cycleMode_ == TextCycleMode::Character; }
    bool IsWordCycleEnabled() const      { return cycleColor_ && cycleMode_ == TextCycleMode::Word; }
    bool IsMarkWordCycleEnabled() const  { return source_ != TextSource::None && IsWordCycleEnabled(); }
    bool HasColors() const               { return !colors_.empty(); }

    const ColorGradient& ColorAt(int i) const { return colors_[ModIndex(i, (int)colors_.size())]; }

    static QString PrepareTextRowForRendering(const QString& row)
    {
        return row.trimmed().isEmpty() ? QStringLiteral(" ") : row;
    }

    QStringList PrepareTextLinesForRendering() const
    {
        QStringList out;
        if(source_ == TextSource::None && textMode_ == TextMode::Normal)
        {
            for(const QString& r : textLines_) out.append(PrepareTextRowForRendering(r));
            return out;
        }
        if(textMode_ == TextMode::Normal || source_ == TextSource::MarkCollection)
        {
            for(const QString& r : textLines_)
            {
                if(!r.isEmpty()) out.append(r);
            }
            return out;
        }
        return SplitTextIntoCharacters(textLines_);
    }

    static QStringList SplitTextIntoCharacters(const QStringList& textLines)
    {
        QStringList split;
        for(const QString& line : textLines)
        {
            for(QChar c : line) split.append(QString(c));
            split.append(kNewLine);
        }
        if(!split.isEmpty()) split.removeLast();
        return split;
    }

    static QStringList SplitTextIntoSpacePreservingWordRuns(const QString& text)
    {
        QStringList runs;
        if(text.isEmpty()) return runs;
        int  runStart = 0;
        bool currentRunIsSpace = text[0] == QChar(' ');
        for(int i = 1; i < text.size(); i++)
        {
            bool isSpace = text[i] == QChar(' ');
            if(isSpace == currentRunIsSpace) continue;
            runs.append(text.mid(runStart, i - runStart));
            runStart = i;
            currentRunIsSpace = isSpace;
        }
        runs.append(text.mid(runStart));
        return runs;
    }

    int CalculateXOffset(double intervalPos) const
    {
        return (int)ScaleCurveToValue(P->Cv("XOffsetCurve").GetValue(intervalPos), 100, -100);
    }

    int CalculateYOffset(double intervalPos) const
    {
        return (int)ScaleCurveToValue(P->Cv("YOffsetCurve").GetValue(intervalPos), -100, 100);
    }

    int CalculateAngle(double intervalPos) const
    {
        return (int)ScaleCurveToValue(P->Cv("AngleCurve").GetValue(intervalPos), 360, 0);
    }

    float CalculateFontScale(double intervalPos) const
    {
        return (float)ScaleCurveToValue(P->Cv("FontScaleCurve").GetValue(intervalPos), 100, 1);
    }

    double CalculateFallSpeedScale(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("FallSpeedCurve").GetValue(intervalPos), 20, 0);
    }

    float CalculateExplodeSpeed(double intervalPos) const
    {
        int bufferLength = (int)std::sqrt(std::pow(BufferWi, 2) + std::pow(BufferHt, 2));
        return (float)ScaleCurveToValue(P->Cv("ExplodePositionCurve").GetValue(intervalPos), bufferLength, -bufferLength);
    }

    void CreateDirectionClass()
    {
        DirectionClass d;
        int angle = Rand.Next(0, 360);
        /* Vixen passes the whole-degree value straight to Math.Cos/Sin */
        d.XOffset = std::cos((double)angle);
        d.YOffset = std::sin((double)angle);
        d.Delta   = 0;
        dirClass_.push_back(d);
    }

    DirectionClass& DirectionAt(int index)
    {
        /* Vixen would throw past the end; grow instead */
        while((int)dirClass_.size() <= index) CreateDirectionClass();
        return dirClass_[std::max(index, 0)];
    }

    ColorGradient GetNewGolorGradient(const ColorGradient& src) const
    {
        ColorGradient cg(src);
        std::vector<ColorPoint> pts = cg.ColorsList();
        for(ColorPoint& p : pts)
        {
            HSV hsv = HSV::FromRGB(p.color);
            if(textFade_ != TextFade::None) hsv.V *= fade_;
            hsv.V *= level_;
            if(!std::isfinite(hsv.V)) hsv.V = 0;
            p.color = hsv.ToRGB();
        }
        cg.SetColors(pts);
        return cg;
    }

    ColorGradient AdjustedGradient(const ColorGradient& cg) const
    {
        if(level_ < 1 || textFade_ != TextFade::None) return GetNewGolorGradient(cg);
        return cg;
    }

    /*-----------------------------------------------------*\
    | Marks                                                 |
    \*-----------------------------------------------------*/
    void SetupMarks()
    {
        bool haveMarks = false;
        std::vector<Mark> marks;
        const MarkCollection* mc = Ctx ? Ctx->FindMarks(P->S("MarkCollectionId")) : nullptr;
        /* IMarkCollectionSelection.AllowsFirstCollectionFallback */
        if(!mc && Ctx && P->S("MarkCollectionId").empty() && !Ctx->marks.empty()) mc = &Ctx->marks.front();
        if(mc)
        {
            haveMarks = true;
            std::vector<Mark> sorted = mc->marks;
            std::stable_sort(sorted.begin(), sorted.end(), [](const Mark& a, const Mark& b) { return a.startMs < b.startMs; });
            double start = Ctx->startMs;
            double end   = Ctx->startMs + TimeSpanMs;
            for(const Mark& m : sorted)
            {
                if(m.startMs + m.durationMs < start) continue;
                if(m.startMs > end) break;
                marks.push_back(m);
            }
        }

        const int ft = FrameTime;

        if((!text_.isEmpty() || source_ == TextSource::MarkCollectionLabels) && haveMarks)
        {
            int i = 0;
            int currentMark = 0;
            for(const Mark& mark : marks)
            {
                TextClass t;
                if(source_ == TextSource::MarkCollectionLabels)
                {
                    t.Text.append(QString::fromStdString(mark.text));
                }
                else
                {
                    for(const QString& t1 : text_)
                    {
                        QStringList parts = t1.split(QChar(' '));
                        if(parts.size() > i) t.Text.append(parts[i]);
                    }
                }

                double markTime = mark.startMs - Ctx->startMs;
                t.Frame    = (int)markTime / ft;
                t.EndFrame = (int)(mark.startMs + mark.durationMs - Ctx->startMs) / ft;

                if(textClass_.empty())
                {
                    t.StartFrame     = 0;
                    t.CharacterStart = 0;
                }
                else
                {
                    TextClass& last = textClass_.back();
                    t.StartFrame     = ((t.Frame - last.Frame) / 2) + last.Frame;
                    t.CharacterStart = last.CharacterStart + (last.Text.isEmpty() ? 0 : (int)last.Text[0].size());
                    if(duration_ != TextDuration::MarkDuration)
                    {
                        last.EndFrame = t.StartFrame;
                    }
                }

                if((int)marks.size() == currentMark + 1 && duration_ != TextDuration::MarkDuration) t.EndFrame = GetNumberFrames();

                i++;
                if(t.Text.isEmpty() && repeatText_ && !textClass_.empty())
                {
                    t.Text = textClass_[0].Text;
                    i = 1;
                }
                textClass_.push_back(t);
                currentMark++;
            }
        }

        /* Adjusts start and end frames for each mark depending on fade settings. */
        int count = (int)textClass_.size();
        for(int i = 0; i < count; i++)
        {
            TextClass& text = textClass_[i];
            if(text.Text.isEmpty()) text.Text.append(QStringLiteral(" "));
            else if(text.Text[0].isEmpty()) text.Text[0] = QStringLiteral(" ");

            switch(textFade_)
            {
                case TextFade::In:
                    switch(duration_)
                    {
                        case TextDuration::AutoFit:
                            if(i != 0) text.StartFrame = textClass_[i - 1].Frame;
                            text.EndFrame = text.Frame;
                            break;
                        case TextDuration::MarkDuration:
                            text.StartFrame = text.Frame;
                            break;
                        case TextDuration::UserDefined:
                        {
                            int minFrameOffset = i != 0 ? text.Frame - textClass_[i - 1].Frame : text.Frame;
                            text.EndFrame   = text.Frame;
                            text.StartFrame = (int)(text.Frame - std::min((double)timeVisible_ / ft, (double)minFrameOffset));
                            break;
                        }
                    }
                    break;

                case TextFade::None:
                case TextFade::Out:
                    switch(duration_)
                    {
                        case TextDuration::AutoFit:
                            if(i != count - 1) text.EndFrame = textClass_[i + 1].Frame;
                            text.StartFrame = text.Frame;
                            break;
                        case TextDuration::MarkDuration:
                            text.StartFrame = text.Frame;
                            break;
                        case TextDuration::UserDefined:
                        {
                            int maxFrameOffset = i != count - 1 ? textClass_[i + 1].Frame - text.Frame : GetNumberFrames() - text.Frame;
                            text.StartFrame = text.Frame;
                            text.EndFrame   = (int)(text.Frame + std::min((double)timeVisible_ / ft, (double)maxFrameOffset));
                            break;
                        }
                    }
                    break;

                case TextFade::InOut:
                    switch(duration_)
                    {
                        case TextDuration::MarkDuration:
                            text.StartFrame = text.Frame;
                            break;
                        case TextDuration::UserDefined:
                        {
                            int maxFrameOffset = i != count - 1 ? textClass_[i + 1].Frame - text.Frame : GetNumberFrames() - text.Frame;
                            int minFrameOffset = i != 0 ? text.Frame - textClass_[i - 1].Frame : text.Frame;
                            text.EndFrame   = (int)(text.Frame + std::min((double)timeVisible_ / (ft * 2), (double)maxFrameOffset));
                            text.StartFrame = (int)(text.Frame - std::min((double)timeVisible_ / (ft * 2), (double)minFrameOffset));
                            break;
                        }
                        default:
                            break;
                    }
                    break;
            }
        }
    }

    void SetFadePositionLevel(int frame)
    {
        directionPosition_ = std::fmod(GetEffectTimeIntervalPosition(frame) * speed_, 1.0);
        fade_ = 1;
        if(source_ == TextSource::None) return;

        bool clearText = true;
        for(int i = 0; i < (int)textClass_.size(); i++)
        {
            const TextClass& text = textClass_[i];
            if(frame >= text.StartFrame && frame < text.EndFrame)
            {
                explodePosition_ = CalculateExplodeSpeed((double)(frame - text.StartFrame) / (text.EndFrame - text.StartFrame) * 100);
                wordIteration_ = i;

                if(source_ != TextSource::MarkCollection) characterNumber_ = text.CharacterStart;

                text_ = text.Text;
                switch(textFade_)
                {
                    case TextFade::In:
                        fade_ = duration_ != TextDuration::MarkDuration
                            ? (double)(frame - text.StartFrame) / (text.Frame - text.StartFrame)
                            : (double)(frame - text.Frame) / (text.EndFrame - text.Frame);
                        break;
                    case TextFade::Out:
                        fade_ = 1 - (double)(frame - text.Frame) / (text.EndFrame - text.Frame);
                        break;
                    case TextFade::InOut:
                        if(duration_ != TextDuration::MarkDuration)
                        {
                            fade_ = frame < text.Frame
                                ? (double)(frame - text.StartFrame) / (text.Frame - text.StartFrame)
                                : 1 - (double)(frame - text.Frame) / (text.EndFrame - text.Frame);
                        }
                        else
                        {
                            fade_ = frame < text.Frame + (text.EndFrame - text.Frame) / 2
                                ? (double)(frame - text.Frame) / (text.EndFrame - text.Frame)
                                : 1 - (double)(frame - text.Frame) / (text.EndFrame - text.Frame);
                        }
                        break;
                    case TextFade::None:
                        fade_ = 1;
                        break;
                }
                if(dirPerWord_) directionPosition_ = (double)(frame - text.StartFrame) / (text.EndFrame - text.StartFrame);
                clearText = false;
                break;
            }
        }
        if(clearText) text_.clear();
    }

    /*-----------------------------------------------------*\
    | Drawing                                               |
    \*-----------------------------------------------------*/
    void InitialRender(int frame, GdiCanvas& canvas, int bufferHt, int bufferWi)
    {
        double intervalPos       = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100;
        int    textAngle         = CalculateAngle(intervalPosFactor);
        explodePosition_ = CalculateExplodeSpeed(intervalPosFactor);
        fallSpeed_       = CalculateFallSpeedScale(intervalPosFactor);
        characterNumber_ = 0;

        /* Sets Fade level and text position offsets. */
        SetFadePositionLevel(frame);

        if(frame == 0)
        {
            if((direction_ != TextDirection::Rotate && IsCharacterCycleEnabled()) || direction_ > TextDirection::None)
            {
                dirClass_.clear();
                if(source_ != TextSource::None)
                {
                    for(const TextClass& text : textClass_)
                    {
                        for(const QString& txt : text.Text)
                        {
                            for(int i = 0; i <= txt.size(); i++) CreateDirectionClass();
                        }
                    }
                }
                else
                {
                    for(const QString& text : text_)
                    {
                        for(int i = 0; i < text.size() + 1; i++) CreateDirectionClass();
                    }
                }
            }
        }

        if(text_.isEmpty()) return;

        int   numberLines = text_.size();
        SizeF textsize;

        /* Adjust Font Size based on the Font scaling factor */
        double newFontSize = (float)(fontPt_ * (CalculateFontScale(intervalPosFactor) / 100));
        newFont_ = std::make_unique<GdiFont>(fontSpec_, newFontSize, &canvas.img);
        if(!newFont_->valid) return;    /* GDI+ refuses a font of size 0 */

        for(const QString& t : text_)
        {
            if(!t.isEmpty())
            {
                SizeF size = newFont_->Measure(t);
                if(size.Width > textsize.Width) textsize = size;
            }
        }

        maxTextSize_ = ToInt32(textsize.Width * .95);
        int maxht    = ToInt32(textsize.Height * numberLines);

        int xOffset = CalculateXOffset(intervalPosFactor);
        int yOffset = CalculateYOffset(intervalPosFactor);

        /* Rotate the text based off the angle setting */
        if(direction_ == TextDirection::Rotate)
        {
            double cx = bufferWi / 2.0 + xOffset;
            double cy = bufferHt / 2.0 + (yOffset / 2.0);
            canvas.xf.translate(cx, cy);
            canvas.xf.rotate(textAngle);
            canvas.xf.translate(-cx, -cy);
        }

        switch(direction_)
        {
            case TextDirection::Left:
            case TextDirection::Right:
                xOffset = 0;
                break;
            case TextDirection::Up:
            case TextDirection::Down:
                yOffset = 0;
                break;
            default:
                break;
        }

        int offsetLeft = (((bufferWi - maxTextSize_) / 2) * 2 + xOffset) / 2;
        int offsetTop  = (((bufferHt - maxht) / 2) * 2 + yOffset) / 2;
        Point point;

        switch(direction_)
        {
            case TextDirection::Left:
            {
                int leftX = bufferWi - (int)(directionPosition_ * (textsize.Width + bufferWi));
                if(centerStop_)   leftX = std::max(leftX, (bufferWi - (int)textsize.Width) / 2);
                else if(endStop_) leftX = std::max(leftX, bufferWi - (int)textsize.Width);
                point = {leftX, offsetTop};
                break;
            }
            case TextDirection::Right:
            {
                int rightX = -maxTextSize_ + (int)(directionPosition_ * (maxTextSize_ + bufferWi));
                if(centerStop_)   rightX = std::min(rightX, (bufferWi - (int)textsize.Width) / 2);
                else if(endStop_) rightX = std::min(rightX, 0);
                point = {rightX, offsetTop};
                break;
            }
            case TextDirection::Up:
            {
                int upY = bufferHt - (int)(((textsize.Height * numberLines) + bufferHt) * directionPosition_);
                if(centerStop_)   upY = std::max(upY, (bufferHt - (int)(textsize.Height * numberLines)) / 2);
                else if(endStop_) upY = std::max(upY, bufferHt - (int)textsize.Height);
                point = {offsetLeft, upY};
                break;
            }
            case TextDirection::Down:
            {
                int downY = -(int)(textsize.Height * numberLines) +
                            (int)(((textsize.Height * numberLines) + bufferHt) * directionPosition_);
                if(centerStop_)   downY = std::min(downY, (bufferHt - (int)(textsize.Height * numberLines)) / 2);
                else if(endStop_) downY = std::min(downY, 0);
                point = {offsetLeft, downY};
                break;
            }
            default:
                /* no movement - centred */
                point = {(bufferWi - maxTextSize_) / 2 + xOffset, offsetTop};
                break;
        }

        DrawText(text_, canvas, point);
    }

    void DrawText(const QStringList& textLines, GdiCanvas& g, Point p)
    {
        switch(gradientMode_)
        {
            case GradientMode::AcrossElement:                 DrawTextAcrossGradient(textLines, g, p, LgMode::Horizontal);       break;
            case GradientMode::AcrossText:                    DrawTextWithGradient(textLines, g, p, LgMode::Horizontal);         break;
            case GradientMode::VerticalAcrossElement:         DrawTextAcrossGradient(textLines, g, p, LgMode::Vertical);         break;
            case GradientMode::VerticalAcrossText:            DrawTextWithGradient(textLines, g, p, LgMode::Vertical);           break;
            case GradientMode::DiagonalAcrossElement:         DrawTextAcrossGradient(textLines, g, p, LgMode::ForwardDiagonal);  break;
            case GradientMode::DiagonalAcrossText:            DrawTextWithGradient(textLines, g, p, LgMode::ForwardDiagonal);    break;
            case GradientMode::BackwardDiagonalAcrossElement: DrawTextAcrossGradient(textLines, g, p, LgMode::BackwardDiagonal); break;
            case GradientMode::BackwardDiagonalAcrossText:    DrawTextWithGradient(textLines, g, p, LgMode::BackwardDiagonal);   break;
        }
    }

    void DrawTextWithGradient(const QStringList& textLines, GdiCanvas& g, Point p, LgMode mode)
    {
        if(!HasColors()) return;

        int i = 0;
        for(const QString& text : textLines)
        {
            SizeF size   = newFont_->Measure(text);
            int   offset = maxTextSize_ - (int)size.Width;
            Point offsetPoint = {p.X + offset / 2, p.Y};
            int   brushPointX = p.X;
            if(centerText_ && textMode_ == TextMode::Rotated && source_ == TextSource::None)
            {
                brushPointX = p.X - offset / 2;
            }
            else if(centerText_)
            {
                brushPointX = offsetPoint.X;
            }

            ColorGradient cg = AdjustedGradient(IsMarkWordCycleEnabled() ? ColorAt(wordIteration_) : ColorAt(i));
            int brushW = (textMode_ == TextMode::Rotated && source_ == TextSource::None) ? maxTextSize_ : (int)size.Width;
            LgBrush brush(cg, brushPointX, p.Y, brushW, (int)size.Height, mode);

            DrawTextWithBrush(text, brush, g, centerText_ ? offsetPoint : p, mode, size);
            p.Y += (int)size.Height;
            if(textMode_ == TextMode::Normal || source_ == TextSource::MarkCollection)
            {
                i++;
            }
            else if(text == kNewLine)
            {
                i++;
            }
        }
    }

    void DrawTextAcrossGradient(const QStringList& textLines, GdiCanvas& g, Point p, LgMode mode)
    {
        if(!HasColors()) return;

        int i = 0;
        for(const QString& text : textLines)
        {
            SizeF size   = newFont_->Measure(text);
            int   offset = maxTextSize_ - (int)size.Width;
            Point offsetPoint = {p.X + offset / 2, p.Y};

            ColorGradient cg = AdjustedGradient(IsMarkWordCycleEnabled() ? ColorAt(wordIteration_) : ColorAt(i));
            LgBrush brush(cg, 0, 0, BufferWi, BufferHt, mode);
            DrawTextWithBrush(text, brush, g, centerText_ ? offsetPoint : p, mode, size);

            p.Y += (int)size.Height;
            if(textMode_ == TextMode::Normal || source_ == TextSource::MarkCollection)
            {
                i++;
            }
            else if(text == kNewLine)
            {
                i++;
            }
        }
    }

    void DrawTextWithBrush(const QString& text, const LgBrush& brushIn, GdiCanvas& g, Point p, LgMode mode, SizeF size)
    {
        (void)size;
        if(IsWordCycleEnabled() && direction_ <= TextDirection::None && HasColors())
        {
            DrawTextWithWordCycle(text, g, p, mode);
        }
        else if((direction_ != TextDirection::Rotate && IsCharacterCycleEnabled()) || direction_ > TextDirection::None)
        {
            /* Draw each character on its own */
            LgBrush brush = brushIn;
            QStringList result = text.split(QChar(' '));
            for(const QString& s : result)
            {
                QString word     = s + QStringLiteral(" ");
                SizeF   textSize = newFont_->Measure(word);
                double  lineH    = newFont_->line;

                for(int i = 0; i < word.size(); i++)
                {
                    /* Where MeasureCharacterRanges puts this character, less the leading padding */
                    QString ch    = word.mid(i, 1);
                    double  rectfX = p.X + newFont_->pad + newFont_->Advance(word.left(i));
                    double  rectfW = newFont_->Advance(ch);
                    int     rectX  = (int)(rectfX - newFont_->pad);
                    int     rw     = (int)((rectfW + 1) * 1.6);
                    int     rh     = (int)lineH + 1;
                    int     rx     = rectX;
                    int     ry     = p.Y;

                    switch(direction_)
                    {
                        case TextDirection::Explode:
                        {
                            DirectionClass& dc = DirectionAt(characterNumber_);
                            rx = (int)(rectX + dc.XOffset * explodePosition_);
                            ry = (int)(p.Y + dc.YOffset * explodePosition_);
                            break;
                        }
                        case TextDirection::Fall:
                        {
                            DirectionClass& dc = DirectionAt(characterNumber_);
                            dc.Delta += Rand.NextDouble() * fallSpeed_;
                            ry = (int)(p.Y + std::fmod(dc.Delta, (double)BufferHt));
                            break;
                        }
                        default:
                            break;
                    }

                    if(IsCharacterCycleEnabled() && HasColors())
                    {
                        /* Create a brush with cycling colour. */
                        ColorGradient cg = AdjustedGradient(ColorAt(characterNumber_));
                        brush = LgBrush(cg, rx, ry, rw, rh, mode);
                    }

                    QRectF clip(rx, ry, rw, rh);
                    newFont_->Draw(g, ch, brush, rx, ry, &clip);

                    characterNumber_++;
                }

                p.X += (int)textSize.Width;
            }
        }
        else
        {
            newFont_->Draw(g, text, brushIn, p.X, p.Y);
        }
    }

    void DrawTextWithWordCycle(const QString& text, GdiCanvas& g, Point p, LgMode mode)
    {
        if(source_ != TextSource::None)
        {
            SizeF textSize = newFont_->Measure(text);
            ColorGradient textGradient = AdjustedGradient(ColorAt(wordIteration_));
            LgBrush brush(textGradient, p.X, p.Y, std::max(1, (int)textSize.Width), std::max(1, (int)textSize.Height), mode);
            newFont_->Draw(g, text, brush, p.X, p.Y);
            return;
        }

        int wordIndex = 0;
        for(const QString& run : SplitTextIntoSpacePreservingWordRuns(text))
        {
            SizeF runSize = newFont_->Measure(run);
            if(run.trimmed().isEmpty())
            {
                p.X += (int)runSize.Width;
                continue;
            }

            ColorGradient cg = AdjustedGradient(ColorAt(wordIndex));
            LgBrush brush(cg, p.X, p.Y, std::max(1, (int)runSize.Width), std::max(1, (int)runSize.Height), mode);
            newFont_->Draw(g, run, brush, p.X, p.Y);

            p.X += (int)runSize.Width;
            wordIndex++;
        }
    }
};

SEQ_REGISTER_EFFECT(FxText, "Text", "Text", "Pixel Lighting", 255, 210, 120,
                    "Draws text across a pixel matrix: scrolling, rotating, exploding or falling, optionally word by word from marks.")

}
