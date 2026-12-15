#include "Widgets.h"
#include <QColorDialog>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include "CurveEditor.h"
#include "GradientEditor.h"

namespace SeqUi
{

void PaintChecker(QPainter& p, const QRect& r)
{
    p.save();
    p.setClipRect(r);
    const int s = 6;
    for(int y = r.top(); y < r.bottom(); y += s)
    {
        for(int x = r.left(); x < r.right(); x += s)
        {
            bool dark = (((x - r.left()) / s) + ((y - r.top()) / s)) % 2;
            p.fillRect(QRect(x, y, s, s), dark ? QColor(150, 150, 150) : QColor(210, 210, 210));
        }
    }
    p.restore();
}

void PaintCurve(QPainter& p, const QRect& r, const Seq::Curve& c, const QColor& line, bool grid)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(r, QColor(20, 20, 20));
    if(grid)
    {
        p.setPen(QColor(55, 55, 55));
        for(int i = 1; i < 4; i++)
        {
            int x = r.left() + r.width() * i / 4;
            int y = r.top() + r.height() * i / 4;
            p.drawLine(x, r.top(), x, r.bottom());
            p.drawLine(r.left(), y, r.right(), y);
        }
    }
    QPainterPath path;
    const auto& pts = c.Points();
    for(size_t i = 0; i < pts.size(); i++)
    {
        QPointF q(r.left() + pts[i].x / 100.0 * (r.width() - 1), r.bottom() - pts[i].y / 100.0 * (r.height() - 1));
        if(i == 0) path.moveTo(q);
        else path.lineTo(q);
    }
    p.setPen(QPen(line, 2));
    p.drawPath(path);
    p.restore();
}

void PaintGradient(QPainter& p, const QRect& r, const Seq::ColorGradient& g, bool checker)
{
    if(checker) PaintChecker(p, r);
    int w = std::max(1, r.width());
    for(int x = 0; x < w; x++)
    {
        Seq::Color c = g.GetColorAt(w > 1 ? (double)x / (w - 1) : 0.0);
        p.fillRect(QRect(r.left() + x, r.top(), 1, r.height()), QColor(c.r, c.g, c.b, checker ? c.a : 255));
    }
}

bool PickColor(QWidget* parent, Seq::Color& c, bool alpha)
{
    QColorDialog::ColorDialogOptions opts;
    if(alpha) opts |= QColorDialog::ShowAlphaChannel;
    QColor q = QColorDialog::getColor(ToQ(c, alpha), parent, "Select colour", opts);
    if(!q.isValid()) return false;
    Seq::Color out = FromQ(q);
    if(!alpha) out.a = 255;
    c = out;
    return true;
}

/*---------------------------------------------------------*\
| ColorButton                                               |
\*---------------------------------------------------------*/
ColorButton::ColorButton(QWidget* parent) : QPushButton(parent)
{
    setMinimumSize(48, 22);
    connect(this, &QPushButton::clicked, this, [this]()
    {
        Seq::Color c = color;
        if(PickColor(this, c))
        {
            SetColor(c);
            emit ColorChanged(color);
        }
    });
}

void ColorButton::SetColor(const Seq::Color& c)
{
    color = c;
    setToolTip(QString::fromStdString(c.ToHex()));
    update();
}

void ColorButton::paintEvent(QPaintEvent* e)
{
    QPushButton::paintEvent(e);
    QPainter p(this);
    QRect r = rect().adjusted(4, 4, -4, -4);
    p.fillRect(r, ToQ(color));
    p.setPen(QColor(0, 0, 0, 120));
    p.drawRect(r);
}

/*---------------------------------------------------------*\
| CurveButton                                               |
\*---------------------------------------------------------*/
CurveButton::CurveButton(QWidget* parent) : QPushButton(parent)
{
    setMinimumSize(90, 34);
    connect(this, &QPushButton::clicked, this, [this]()
    {
        Seq::Curve c = curve;
        if(CurveEditorDialog::Edit(this, c))
        {
            SetCurve(c);
            emit CurveChanged(curve);
        }
    });
}

void CurveButton::SetCurve(const Seq::Curve& c)
{
    curve = c;
    setToolTip(c.LibraryReferenceName.empty() ? QString("Click to edit the curve")
                                              : QString("Linked to library curve \"%1\"").arg(QString::fromStdString(c.LibraryReferenceName)));
    update();
}

void CurveButton::paintEvent(QPaintEvent* e)
{
    QPushButton::paintEvent(e);
    QPainter p(this);
    QRect r = rect().adjusted(4, 4, -4, -4);
    PaintCurve(p, r, curve, curve.LibraryReferenceName.empty() ? QColor(0, 160, 255) : QColor(255, 200, 0), false);
}

/*---------------------------------------------------------*\
| GradientButton                                            |
\*---------------------------------------------------------*/
GradientButton::GradientButton(QWidget* parent) : QPushButton(parent)
{
    setMinimumSize(90, 26);
    connect(this, &QPushButton::clicked, this, [this]()
    {
        Seq::ColorGradient g = gradient;
        if(GradientEditorDialog::Edit(this, g))
        {
            SetGradient(g);
            emit GradientChanged(gradient);
        }
    });
}

void GradientButton::SetGradient(const Seq::ColorGradient& g)
{
    gradient = g;
    setToolTip(g.LibraryReferenceName.empty() ? QString("Click to edit the gradient")
                                              : QString("Linked to library gradient \"%1\"").arg(QString::fromStdString(g.LibraryReferenceName)));
    update();
}

void GradientButton::paintEvent(QPaintEvent* e)
{
    QPushButton::paintEvent(e);
    QPainter p(this);
    QRect r = rect().adjusted(4, 4, -4, -4);
    PaintGradient(p, r, gradient, true);
    if(!gradient.LibraryReferenceName.empty())
    {
        p.setPen(QColor(255, 200, 0));
        p.drawRect(r.adjusted(0, 0, -1, -1));
    }
}

}
