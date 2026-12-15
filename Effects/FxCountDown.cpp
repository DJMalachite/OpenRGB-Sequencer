/*---------------------------------------------------------*\
| FxCountDown.cpp                                           |
|                                                           |
|   Port of the Vixen 3 Count Down effect                   |
|   (VixenModules.Effect.CountDown). The count value is     |
|   drawn into an off-screen image exactly as Vixen draws   |
|   it with GDI+ (single bit per pixel, linear gradient     |
|   brushes), optionally with a film spinner, and the image |
|   is copied into the pixel buffer.                        |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <memory>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QPen>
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
| GDI+ shape primitives (aliased, SmoothingMode.None):      |
| shapes are rasterised in the current world transform and  |
| coloured from the brush in world space.                   |
\*---------------------------------------------------------*/
void PaintShape(GdiCanvas& c, const LgBrush& brush, const std::function<void(QPainter&)>& draw)
{
    c.Paint(draw, brush, c.img.rect());
}

QPen OnePixelPen()
{
    QPen pen(QColor(255, 255, 255, 255));
    pen.setWidthF(1.0);
    pen.setCapStyle(Qt::FlatCap);
    pen.setJoinStyle(Qt::MiterJoin);
    return pen;
}

/* Graphics.DrawLine(pen, x1, y1, x2, y2) */
void DrawLine(GdiCanvas& c, const LgBrush& brush, int x1, int y1, int x2, int y2)
{
    PaintShape(c, brush, [&](QPainter& p)
    {
        p.setPen(OnePixelPen());
        p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(x1, y1), QPointF(x2, y2));
    });
}

/* Graphics.DrawEllipse(pen, rect) */
void DrawEllipse(GdiCanvas& c, const LgBrush& brush, int x, int y, int w, int h)
{
    PaintShape(c, brush, [&](QPainter& p)
    {
        p.setPen(OnePixelPen());
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QRectF(x, y, w, h).normalized());
    });
}

/* Graphics.FillPie(brush, rect, startAngle, sweepAngle): GDI+ angles run   */
/* clockwise on screen, Qt angles anticlockwise in 1/16 degree.             */
void FillPie(GdiCanvas& c, const LgBrush& brush, int x, int y, int w, int h, int startAngle, int sweepAngle)
{
    if(w <= 0 || h <= 0 || sweepAngle == 0) return;
    PaintShape(c, brush, [&](QPainter& p)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 255));
        if(std::abs(sweepAngle) >= 360)
        {
            p.drawEllipse(QRectF(x, y, w, h));
        }
        else
        {
            p.drawPie(QRectF(x, y, w, h), -startAngle * 16, -sweepAngle * 16);
        }
    });
}

/*---------------------------------------------------------*\
| Count Down enums                                          |
\*---------------------------------------------------------*/
enum class CountDownType        { Effect, CountDown, CountUp };
enum class SizeMode             { None, Shrink, Grow };
enum class TimeFormat           { Minutes, Seconds };
enum class CountDownFade        { None, In, Out, InOut };
enum class CountDownDirection   { Left, Right, Up, Down, Rotate, None, Random };
enum class SpinnerGradientMode  { Horizontal, Vertical, Diagonal, ReverseDiagonal };
enum class GradientMode
{
    AcrossText, AcrossElement, VerticalAcrossText, VerticalAcrossElement,
    DiagonalAcrossText, DiagonalAcrossElement, BackwardDiagonalAcrossText, BackwardDiagonalAcrossElement
};

/* Convert.ToInt32(double): banker's rounding */
int ToInt32(double v)
{
    return (int)BankersRound(v);
}

/* C# % for list indexing; Vixen would throw on a negative index */
int ModIndex(int i, int n)
{
    if(n <= 0) return 0;
    int r = i % n;
    return r < 0 ? 0 : r;
}

/* Convert.ToInt16(string) after the setter has forced it numeric */
int ParseCountDownTime(const std::string& s)
{
    QString q = QString::fromStdString(s).trimmed();
    bool ok = false;
    int v = q.toInt(&ok);
    if(!ok) return 0;
    return std::max(-32768, std::min(32767, v));
}

/* TimeSpan.FromSeconds(t).ToString(@"m\:ss") / (@"h\:mm\:ss") */
QString ConvertMinutesToString(long long countTime)
{
    long long secs  = countTime % 60;
    long long mins  = (countTime / 60) % 60;
    long long hours = (countTime / 3600) % 24;
    if(countTime < 3600)
    {
        return QString("%1:%2").arg(mins).arg(secs, 2, 10, QChar('0'));
    }
    return QString("%1:%2:%3").arg(hours).arg(mins, 2, 10, QChar('0')).arg(secs, 2, 10, QChar('0'));
}

}

/*---------------------------------------------------------*\
| Count Down                                                |
\*---------------------------------------------------------*/
class FxCountDown : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        auto dir = [](const PropertyBag& b) { return (CountDownDirection)b.I("Direction"); };

        /*-------------------------------------------------*\
        | Config                                            |
        \*-------------------------------------------------*/
        s.Enum("CountDownType", "Count Type", "Config", (int)CountDownType::Effect,
               {"To end of effect", "Down from time", "Up from time"}).description =
            "Sets the type as count down the time to the end of the effect, or count up/down from user specified start time.";

        s.Enum("TimeFormat", "Time Format", "Config", (int)TimeFormat::Seconds, {"Minutes", "Seconds"}).description =
            "Displays the count down in Minutes (over 60sec) or second.";

        s.Enum("CountDownFade", "Fade", "Config", (int)CountDownFade::InOut, {"None", "In", "Out", "In/Out"}).description =
            "Will fade each displayed count down time.";

        s.Enum("SizeMode", "Size Mode", "Config", (int)SizeMode::None, {"None", "Shrink", "Grow"}).description =
            "Vary the size of the Count down value.";

        PropDesc& ct = s.String("CountDownTime", "Start Time", "Config", std::string("10"));
        ct.description = "Sets the starting time in seconds for the count to begin.";
        ct.visible = [](const PropertyBag& b) { return (CountDownType)b.I("CountDownType") != CountDownType::Effect; };

        FontSpec f;
        f.family = "Arial";
        f.size   = 20.0;
        s.Font("Font", "Font", "Config", f).description = "The text font.";

        PropDesc& fsc = s.CurveP("FontScaleCurve", "Scale Font", "Config", Curve({0.0, 100.0}, {100.0, 100.0}));
        fsc.description = "Adjusts the Font size.";
        fsc.visible = [](const PropertyBag& b) { return (SizeMode)b.I("SizeMode") == SizeMode::None; };

        s.Bool("Spinner", "Film Spinner", "Config", false).description = "Adds a film spinner around the number.";

        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        s.Enum("Direction", "Direction", "Movement", (int)CountDownDirection::None,
               {"Left", "Right", "Up", "Down", "Rotate", "None", "Random"}).description = "Controls the direction of the effect.";

        PropDesc& yo = s.CurveP("YOffsetCurve", "Vertical Offset", "Movement", Curve({0.0, 100.0}, {50.0, 50.0}));
        yo.description = "Vertical Offset";
        yo.visible = [dir](const PropertyBag& b) { return dir(b) != CountDownDirection::Up && dir(b) != CountDownDirection::Down; };

        PropDesc& xo = s.CurveP("XOffsetCurve", "Horizontal Offset", "Movement", Curve({0.0, 100.0}, {50.0, 50.0}));
        xo.description = "Horizontal Offset";
        xo.visible = [dir](const PropertyBag& b) { return dir(b) != CountDownDirection::Left && dir(b) != CountDownDirection::Right; };

        PropDesc& an = s.CurveP("AngleCurve", "Angle", "Movement", Curve({0.0, 100.0}, {0.0, 100.0}));
        an.description = "Controls the rotation angle.";
        an.visible = [dir](const PropertyBag& b) { return dir(b) == CountDownDirection::Rotate; };

        auto moving = [dir](const PropertyBag& b)
        {
            return dir(b) != CountDownDirection::None && dir(b) != CountDownDirection::Rotate;
        };

        PropDesc& cs = s.Bool("CenterStop", "Centre Stop", "Movement", false);
        cs.description = "Moves the text into view and stops it in the centre.";
        cs.visible = moving;

        PropDesc& pi = s.Bool("PerIteration", "Movement per number", "Movement", false);
        pi.description = "Enabled will adjust movement per number where as disabled adjusts movement over effect length.";
        pi.visible = moving;

        PropDesc& sp = s.Int("Speed", "Iterations", "Movement", 1, 1, 20);
        sp.description = "Controls the number of times the pattern repeats over the timespan.";
        sp.visible = moving;

        /*-------------------------------------------------*\
        | Color                                             |
        \*-------------------------------------------------*/
        s.GradientList("GradientColors", "Text Colour Gradients", "Color", {ColorGradient(Colors::Red)}).description =
            "Controls the colour of the effect.";

        s.Enum("GradientMode", "Gradient Mode", "Color", (int)GradientMode::AcrossElement,
               {"Across Text", "Across Element", "Vertical Across Text", "Vertical Across Element",
                "Diagonal Across Text", "Diagonal Across Element", "Reverse Diagonal Across Text", "Reverse Diagonal Across Element"})
            .description = "Controls how the gradient is applied to the effect.";

        /* Color.LightSalmon */
        PropDesc& spc = s.GradientList("SpinnerColors", "Film Spinner Gradients", "Color", {ColorGradient(Color(255, 255, 160, 122))});
        spc.description = "Controls the swipe colour of the film spinner.";
        spc.visible = [](const PropertyBag& b) { return b.B("Spinner"); };

        PropDesc& sgm = s.Enum("SpinnerGradientMode", "Film Spinner Gradient Mode", "Color", (int)SpinnerGradientMode::Horizontal,
                               {"Horizontal", "Vertical", "Diagonal", "Reverse Diagonal"});
        sgm.description = "Controls how the gradient is applied to the swipe colour of the film spinner.";
        sgm.visible = [](const PropertyBag& b) { return b.B("Spinner"); };

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve(Curve::Type::Flat100)).description =
            "Controls the brightness of the text in the effect.";
    }

protected:
    void DoRender() override
    {
        /* Count Down has no base colour */
        UseBaseColor = false;
        PixelEffect::DoRender();
    }

    void SetupRender() override
    {
        type_         = (CountDownType)P->I("CountDownType");
        timeFormat_   = (TimeFormat)P->I("TimeFormat");
        fadeMode_     = (CountDownFade)P->I("CountDownFade");
        sizeMode_     = (SizeMode)P->I("SizeMode");
        countDownTime_ = ParseCountDownTime(P->S("CountDownTime"));
        fontSpec_     = P->F("Font");
        spinner_      = P->B("Spinner");
        directionProp_ = (CountDownDirection)P->I("Direction");
        speed_        = P->I("Speed");
        centerStop_   = P->B("CenterStop");
        perIteration_ = P->B("PerIteration");
        gradientColors_ = P->GL("GradientColors");
        gradientMode_ = (GradientMode)P->I("GradientMode");
        spinnerColors_ = P->GL("SpinnerColors");
        spinnerMode_  = (SpinnerGradientMode)P->I("SpinnerGradientMode");

        fps_ = 1000.0 / FrameTime;
        countDownNumberIteration_ = -1;
        direction_  = directionProp_;
        sizeAdjust_ = 0;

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
        newFont_.reset();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        int bufferHt = BufferHt;
        int bufferWi = BufferWi;
        bool locations = Positioning == TargetPositioning::Locations;
        double level = P->Cv("LevelCurve").GetValue(GetEffectTimeIntervalPosition(frame) * 100) / 100;

        /* RenderEffectByLocation sets the level before drawing, RenderEffect after */
        if(locations) level_ = level;

        GdiCanvas canvas(bufferWi, bufferHt);
        InitialRender(frame, canvas, bufferHt, bufferWi);

        if(!locations) level_ = level;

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
                    frameBuffer.SetPixel(x, y, Colors::Transparent);
                }
            }
        }
    }

private:
    /*-----------------------------------------------------*\
    | Settings                                              |
    \*-----------------------------------------------------*/
    CountDownType       type_          = CountDownType::Effect;
    TimeFormat          timeFormat_    = TimeFormat::Seconds;
    CountDownFade       fadeMode_      = CountDownFade::InOut;
    SizeMode            sizeMode_      = SizeMode::None;
    int                 countDownTime_ = 10;
    FontSpec            fontSpec_;
    bool                spinner_       = false;
    CountDownDirection  directionProp_ = CountDownDirection::None;
    int                 speed_         = 1;
    bool                centerStop_    = false;
    bool                perIteration_  = false;
    std::vector<ColorGradient> gradientColors_;
    GradientMode        gradientMode_  = GradientMode::AcrossElement;
    std::vector<ColorGradient> spinnerColors_;
    SpinnerGradientMode spinnerMode_   = SpinnerGradientMode::Horizontal;

    /*-----------------------------------------------------*\
    | Render state. level_ and previousCountDownNumber_ are |
    | instance fields in Vixen that SetupRender does not    |
    | reset, so they persist from one render to the next.   |
    \*-----------------------------------------------------*/
    double              fontPt_        = 20;
    std::unique_ptr<GdiFont> newFont_;
    int                 maxTextSize_   = 0;
    QString             text_;
    double              directionPosition_ = 0;
    double              fade_          = 0;
    double              level_         = 0;
    int                 countDownNumberIteration_ = -1;
    int                 previousCountDownNumber_  = 0;
    CountDownDirection  direction_     = CountDownDirection::None;
    int                 sizeAdjust_    = 0;
    double              fps_           = 20;

    /*-----------------------------------------------------*\
    | Helpers                                               |
    \*-----------------------------------------------------*/
    int CalculateXOffset(double intervalPos) const
    {
        return (int)ScaleCurveToValue(P->Cv("XOffsetCurve").GetValue(intervalPos), BufferWi, -BufferWi);
    }

    int CalculateYOffset(double intervalPos, int maxht) const
    {
        return (int)ScaleCurveToValue(P->Cv("YOffsetCurve").GetValue(intervalPos), BufferHt + maxht / 2, -BufferHt - maxht / 2);
    }

    int CalculateAngle(double intervalPos) const
    {
        return (int)ScaleCurveToValue(P->Cv("AngleCurve").GetValue(intervalPos), 360, 0);
    }

    float CalculateFontScale(double intervalPos) const
    {
        return (float)ScaleCurveToValue(P->Cv("FontScaleCurve").GetValue(intervalPos), 100, 1);
    }

    ColorGradient GetNewGolorGradient(const std::vector<ColorGradient>& gradientColors) const
    {
        ColorGradient cg(gradientColors[ModIndex(countDownNumberIteration_, (int)gradientColors.size())]);
        std::vector<ColorPoint> pts = cg.ColorsList();
        for(ColorPoint& p : pts)
        {
            HSV hsv = HSV::FromRGB(p.color);
            if(fadeMode_ != CountDownFade::None) hsv.V *= fade_;
            hsv.V *= level_;
            if(!std::isfinite(hsv.V)) hsv.V = 0;
            p.color = hsv.ToRGB();
        }
        cg.SetColors(pts);
        return cg;
    }

    LgBrush CreateGradientBrushForRectangle(LgMode mode, const std::vector<ColorGradient>& gradientColors,
                                            int x, int y, int w, int h) const
    {
        ColorGradient cg = (level_ < 1 || fadeMode_ != CountDownFade::None)
            ? GetNewGolorGradient(gradientColors)
            : ColorGradient(gradientColors[ModIndex(countDownNumberIteration_, (int)gradientColors.size())]);
        return LgBrush(cg, x, y, w, h, mode);
    }

    LgBrush CreateCrossHashBrush(int x, int y, int w, int h) const
    {
        LgMode mode;
        switch(gradientMode_)
        {
            case GradientMode::AcrossElement:
            case GradientMode::AcrossText:
                mode = LgMode::Horizontal;
                break;
            case GradientMode::VerticalAcrossElement:
            case GradientMode::VerticalAcrossText:
                mode = LgMode::Vertical;
                break;
            case GradientMode::DiagonalAcrossElement:
            case GradientMode::DiagonalAcrossText:
                mode = LgMode::ForwardDiagonal;
                break;
            default:
                mode = LgMode::BackwardDiagonal;
                break;
        }
        return CreateGradientBrushForRectangle(mode, gradientColors_, x, y, w, h);
    }

    LgBrush CreateSpinnerSwipeBrush(int x, int y, int w, int h) const
    {
        LgMode mode;
        switch(spinnerMode_)
        {
            case SpinnerGradientMode::Horizontal: mode = LgMode::Horizontal;       break;
            case SpinnerGradientMode::Vertical:   mode = LgMode::Vertical;         break;
            case SpinnerGradientMode::Diagonal:   mode = LgMode::ForwardDiagonal;  break;
            default:                              mode = LgMode::BackwardDiagonal; break;
        }
        return CreateGradientBrushForRectangle(mode, spinnerColors_, x, y, w, h);
    }

    /*-----------------------------------------------------*\
    | Count value                                           |
    \*-----------------------------------------------------*/
    QString GetCountDownTime(int frame)
    {
        /* Adjusts countdown value depending on if countdown to end of effect or user defined. */
        int countDownNumber;
        switch(type_)
        {
            case CountDownType::CountDown:
                countDownNumber = (int)std::ceil((countDownTime_ * 1000 - (double)(frame * FrameTime)) / 1000);
                if(fadeMode_ == CountDownFade::In) countDownNumber -= 1;
                break;
            case CountDownType::CountUp:
                countDownNumber = (int)std::floor((countDownTime_ * 1000 + (double)(frame * FrameTime)) / 1000);
                if(fadeMode_ == CountDownFade::In) countDownNumber += 1;
                break;
            default:
                countDownNumber = (int)std::ceil(GetRemainingTime(frame) / 1000);
                break;
        }

        if(previousCountDownNumber_ != countDownNumber)
        {
            previousCountDownNumber_ = countDownNumber;
            countDownNumberIteration_++;
            if(directionProp_ == CountDownDirection::Random)
            {
                direction_ = (CountDownDirection)Rand.Next(0, 6);
            }
            sizeAdjust_ = 0;
        }

        if(countDownNumber > 60 && timeFormat_ == TimeFormat::Minutes)
        {
            return ConvertMinutesToString(countDownNumber);
        }
        return QString::number(countDownNumber);
    }

    void SetFadePositionLevel(int frame)
    {
        int totalFrames = GetNumberFrames();
        int startFrame  = 0;
        if(type_ == CountDownType::Effect)
        {
            startFrame = (int)((totalFrames / fps_ - std::floor(totalFrames / fps_)) * fps_);
        }

        if(perIteration_)
        {
            directionPosition_ = type_ != CountDownType::Effect
                ? std::fmod((double)1 / totalFrames * (TimeSpanMs / 1000.0) * frame, 1.0)
                : 1 / fps_ * std::fmod((double)(frame - startFrame - 1), fps_);
        }
        else
        {
            directionPosition_ = std::fmod(GetEffectTimeIntervalPosition(frame) * speed_, 1.0);
        }

        text_ = GetCountDownTime(frame);

        switch(fadeMode_)
        {
            case CountDownFade::In:
                fade_ = 1 / fps_ * std::fmod((double)(frame - startFrame), fps_);
                if(fade_ < 0) fade_ += 1;
                break;
            case CountDownFade::Out:
                fade_ = 1 - 1 / fps_ * std::fmod((double)(frame - startFrame - 1), fps_);
                if(fade_ > 1) fade_ -= 1;
                break;
            case CountDownFade::InOut:
                fade_ = std::fmod((double)(frame - startFrame), fps_);
                if(fade_ < 0) fade_ = -fade_;
                if(fade_ < 10)
                {
                    fade_ = 1 / fps_ * fade_;
                    if(fade_ < 0) fade_ += 1;
                }
                else
                {
                    fade_ = 1 - 1 / fps_ * fade_;
                    if(fade_ > 1) fade_ -= 1;
                }
                break;
            case CountDownFade::None:
                fade_ = 1;
                break;
        }
    }

    /*-----------------------------------------------------*\
    | Drawing                                               |
    \*-----------------------------------------------------*/
    void InitialRender(int frame, GdiCanvas& canvas, int bufferHt, int bufferWi)
    {
        double intervalPos       = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100;
        int    textAngle         = CalculateAngle(intervalPosFactor);

        SetFadePositionLevel(frame);
        SizeF textsize;

        /* Adjust Font Size based on the Size mode. */
        sizeAdjust_++;
        double newFontSize;
        switch(sizeMode_)
        {
            case SizeMode::Grow:
                newFontSize = (float)(fontPt_ / (float)fps_ * sizeAdjust_);
                break;
            case SizeMode::Shrink:
                newFontSize = (float)(fontPt_ / (float)fps_ * (21 - sizeAdjust_));
                break;
            default:
                newFontSize = (float)(fontPt_ * (CalculateFontScale(intervalPosFactor) / 100));
                break;
        }
        /* GDI+ refuses a font of size 0 or less: the text is then not drawn */
        newFont_ = std::make_unique<GdiFont>(fontSpec_, newFontSize, &canvas.img);

        if(newFont_->valid && !text_.isEmpty())
        {
            SizeF size = newFont_->Measure(text_);
            if(size.Width > textsize.Width) textsize = size;
        }

        maxTextSize_ = ToInt32(textsize.Width * .95);
        int maxht    = ToInt32(textsize.Height);

        int xOffset = CalculateXOffset(intervalPosFactor);
        int yOffset = CalculateYOffset(intervalPosFactor, maxht);

        switch(direction_)
        {
            case CountDownDirection::Left:
            case CountDownDirection::Right:
                xOffset = 0;
                break;
            case CountDownDirection::Up:
            case CountDownDirection::Down:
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
            case CountDownDirection::Left:
            {
                int leftX = bufferWi - (int)(directionPosition_ * (textsize.Width + bufferWi));
                point = {centerStop_ ? std::max(leftX, (bufferWi - (int)textsize.Width) / 2) : leftX, offsetTop};
                break;
            }
            case CountDownDirection::Right:
            {
                int rightX = -maxTextSize_ + (int)(directionPosition_ * (maxTextSize_ + bufferWi));
                point = {centerStop_ ? std::min(rightX, (bufferWi - (int)textsize.Width) / 2) : rightX, offsetTop};
                break;
            }
            case CountDownDirection::Up:
            {
                int upY = bufferHt - (int)((textsize.Height + bufferHt) * directionPosition_);
                point = {offsetLeft, centerStop_ ? std::max(upY, (bufferHt - (int)textsize.Height) / 2) : upY};
                break;
            }
            case CountDownDirection::Down:
            {
                int downY = -(int)textsize.Height + (int)((textsize.Height + bufferHt) * directionPosition_);
                point = {offsetLeft, centerStop_ ? std::min(downY, (bufferHt - (int)textsize.Height) / 2) : downY};
                break;
            }
            default:
                /* no movement - centred */
                point = {(bufferWi - maxTextSize_) / 2 + xOffset, offsetTop};
                break;
        }

        Point centerOfText = {point.X + (int)textsize.Width / 2, point.Y + (int)textsize.Height / 2};
        int movementXOffset = 0;
        int movementYOffset = 0;
        int filmSpinnerRadialLineAngleInDegrees = 0;
        if(spinner_)
        {
            movementXOffset = centerOfText.X - (bufferWi / 2);
            movementYOffset = centerOfText.Y - (bufferHt / 2);
            filmSpinnerRadialLineAngleInDegrees = GetFilmSpinnerRadialLineAngle(frame);
            /* The swipe is drawn before the rotation so its gradient fits the matrix */
            DrawFilmSpinnerSwipe(canvas, bufferWi, bufferHt, movementXOffset, movementYOffset, textAngle,
                                 filmSpinnerRadialLineAngleInDegrees);
        }

        /* Rotate the text based off the angle setting */
        if(direction_ == CountDownDirection::Rotate)
        {
            double cx = canvas.img.width() / 2.0 + xOffset;
            double cy = canvas.img.height() / 2.0 + (yOffset / 2.0);
            canvas.xf.translate(cx, cy);
            canvas.xf.rotate(textAngle);
            canvas.xf.translate(-cx, -cy);
        }

        if(spinner_)
        {
            int crossHashWidth = GetCrossHashWidth(bufferHt, bufferWi);
            int left = (bufferWi - crossHashWidth) / 2 + movementXOffset;
            int top  = (bufferHt - crossHashWidth) / 2 + movementYOffset;
            int spinnerRadialLineLength = (int)std::ceil(std::sqrt((double)bufferWi * bufferWi + (double)bufferHt * bufferHt));
            DrawFilmSpinner(canvas, left, top, crossHashWidth, spinnerRadialLineLength, filmSpinnerRadialLineAngleInDegrees);
        }

        if(newFont_->valid) DrawText(text_, canvas, point);
    }

    void DrawText(const QString& text, GdiCanvas& g, Point p)
    {
        if(gradientColors_.empty()) return;     /* Vixen would throw */
        switch(gradientMode_)
        {
            case GradientMode::AcrossElement:                 DrawTextAcrossGradient(text, g, p, LgMode::Horizontal);       break;
            case GradientMode::AcrossText:                    DrawTextWithGradient(text, g, p, LgMode::Horizontal);         break;
            case GradientMode::VerticalAcrossElement:         DrawTextAcrossGradient(text, g, p, LgMode::Vertical);         break;
            case GradientMode::VerticalAcrossText:            DrawTextWithGradient(text, g, p, LgMode::Vertical);           break;
            case GradientMode::DiagonalAcrossElement:         DrawTextAcrossGradient(text, g, p, LgMode::ForwardDiagonal);  break;
            case GradientMode::DiagonalAcrossText:            DrawTextWithGradient(text, g, p, LgMode::ForwardDiagonal);    break;
            case GradientMode::BackwardDiagonalAcrossElement: DrawTextAcrossGradient(text, g, p, LgMode::BackwardDiagonal); break;
            case GradientMode::BackwardDiagonalAcrossText:    DrawTextWithGradient(text, g, p, LgMode::BackwardDiagonal);   break;
        }
    }

    void DrawTextWithGradient(const QString& text, GdiCanvas& g, Point p, LgMode mode)
    {
        SizeF size   = newFont_->Measure(text);
        int   offset = maxTextSize_ - (int)size.Width;
        Point offsetPoint = {p.X + offset / 2, p.Y};
        LgBrush brush = CreateGradientBrushForRectangle(mode, gradientColors_, offsetPoint.X, p.Y, maxTextSize_, (int)size.Height);
        newFont_->Draw(g, text, brush, offsetPoint.X, offsetPoint.Y);
    }

    void DrawTextAcrossGradient(const QString& text, GdiCanvas& g, Point p, LgMode mode)
    {
        SizeF size   = newFont_->Measure(text);
        int   offset = maxTextSize_ - (int)size.Width;
        Point offsetPoint = {p.X + offset / 2, p.Y};
        LgBrush brush = CreateGradientBrushForRectangle(mode, gradientColors_, 0, 0, BufferWi, BufferHt);
        newFont_->Draw(g, text, brush, offsetPoint.X, offsetPoint.Y);
    }

    /*-----------------------------------------------------*\
    | Film spinner                                          |
    \*-----------------------------------------------------*/
    void DrawFilmSpinner(GdiCanvas& g, int left, int top, int width, int radialLineLength, int radialLineAngleInDegrees)
    {
        if(gradientColors_.empty()) return;     /* Vixen would throw */
        LgBrush brush = CreateCrossHashBrush(left - 1, top - 1, width + 2, width + 2);
        DrawFilmSpinnerCrossHash(g, brush, left, top, width);
        /* Adding 90 degrees to get 0 back to the X-axis */
        DrawFilmSpinnerRadialLine(g, brush, radialLineAngleInDegrees + 90,
                                  left + width / 2, top + width / 2, radialLineLength);
    }

    void DrawFilmSpinnerCrossHash(GdiCanvas& g, const LgBrush& brush, int left, int top, int width)
    {
        int right  = left + width;
        int bottom = top + width;
        /* Draw circle */
        DrawEllipse(g, brush, left, top, width, width);
        /* Draw vertical line */
        DrawLine(g, brush, left + width / 2, top, left + width / 2, bottom);
        /* Draw horizontal line */
        DrawLine(g, brush, left, top + width / 2, right, top + width / 2);
    }

    void DrawFilmSpinnerRadialLine(GdiCanvas& g, const LgBrush& brush, int angleInDegrees, int lineStartX, int lineStartY, int lineLength)
    {
        double angleInRadians = angleInDegrees * (PI / 180.0);
        double ptX = lineStartX + lineLength * std::cos(angleInRadians);
        double ptY = lineStartY - 1 * lineLength * std::sin(angleInRadians);
        DrawLine(g, brush, lineStartX, lineStartY, (int)ptX, (int)ptY);
    }

    void DrawFilmSpinnerSwipe(GdiCanvas& g, int bufferWi, int bufferHt, int movementXOffset, int movementYOffset,
                              int textRotationAngle, int radialLineAngleInDegrees)
    {
        if(spinnerColors_.empty()) return;      /* Vixen would throw */

        /* Calculate the length of the diagonal of the matrix */
        double swipeRadius = (int)std::sqrt((double)bufferWi * bufferWi + (double)bufferHt * bufferHt);
        int swipeRadiusInt = (int)std::ceil(swipeRadius);

        /* The swipe circle must cover the matrix even with the cross hash slightly off it */
        int maxCrossHashWidth = GetMaxCrossHashWidth(bufferHt, bufferWi);
        int swipeCircleSize = 2 * swipeRadiusInt + maxCrossHashWidth;

        /* Centre the swipe rectangle over the matrix */
        int negativeX = (int)std::ceil((bufferWi - swipeCircleSize) / 2.0);
        int negativeY = (int)std::ceil((bufferHt - swipeCircleSize) / 2.0);

        LgBrush swipeBrush = CreateSpinnerSwipeBrush(0, 0, bufferWi, BufferHt);

        int rotateAngle = 0;
        if(direction_ == CountDownDirection::Rotate) rotateAngle = textRotationAngle;

        /* Offset by -90 because zero needs to be along the Y axis */
        int startAngle = -90 + rotateAngle;
        int endAngle   = 360 - radialLineAngleInDegrees;
        FillPie(g, swipeBrush, negativeX + movementXOffset, negativeY + movementYOffset,
                swipeCircleSize, swipeCircleSize, startAngle, endAngle);
    }

    static int GetMaxCrossHashWidth(int bufferHt, int bufferWi)
    {
        /* 2 pixel margin at top and bottom of matrix */
        return std::min(bufferHt, bufferWi) - 4;
    }

    int GetCrossHashWidth(int bufferHt, int bufferWi) const
    {
        int maxCrossHashWidth = GetMaxCrossHashWidth(bufferHt, bufferWi);
        /* Attempt to create 20 pixels difference between minimum and maximum cross hash size */
        int minCrossHashWidth = maxCrossHashWidth - 20;
        if(minCrossHashWidth < 0) minCrossHashWidth = 1;

        switch(sizeMode_)
        {
            case SizeMode::Grow:   return minCrossHashWidth + sizeAdjust_;
            case SizeMode::Shrink: return maxCrossHashWidth - sizeAdjust_;
            default:               return maxCrossHashWidth;
        }
    }

    int GetFilmSpinnerRadialLineAngle(int frame) const
    {
        const int MillisecondsPerSecond = 1000;
        double timeRemainingInMilliSeconds = std::ceil(std::fmod(GetRemainingTime(frame), (double)MillisecondsPerSecond));
        /* (decimal)t / 1000 * 360 is exact in Vixen: ceil it with integer maths */
        long long n = (long long)timeRemainingInMilliSeconds * 360;
        long long q = n / MillisecondsPerSecond;
        if(n % MillisecondsPerSecond > 0) q++;
        return (int)q;
    }
};

SEQ_REGISTER_EFFECT(FxCountDown, "CountDown", "Count Down", "Pixel Lighting", 255, 160, 122,
                    "Counts down (or up) in seconds or minutes on a pixel matrix, with fades, movement and an optional film spinner.")

}
