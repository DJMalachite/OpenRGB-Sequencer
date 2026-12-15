/*---------------------------------------------------------*\
| Widgets.h                                                 |
|                                                           |
|   Small reusable editor widgets: colour, curve and        |
|   gradient swatch buttons plus painting helpers.          |
\*---------------------------------------------------------*/

#pragma once

#include <QColor>
#include <QPushButton>
#include <QWidget>
#include "ColorGradient.h"
#include "Curve.h"
#include "SeqColor.h"

namespace SeqUi
{

inline QColor ToQ(const Seq::Color& c, bool withAlpha = false)
{
    return QColor(c.r, c.g, c.b, withAlpha ? c.a : 255);
}

inline Seq::Color FromQ(const QColor& q)
{
    return Seq::Color((uint8_t)q.alpha(), (uint8_t)q.red(), (uint8_t)q.green(), (uint8_t)q.blue());
}

void PaintCurve(QPainter& p, const QRect& r, const Seq::Curve& c, const QColor& line, bool grid);
void PaintGradient(QPainter& p, const QRect& r, const Seq::ColorGradient& g, bool checker);
void PaintChecker(QPainter& p, const QRect& r);

/* Pick a colour (with optional alpha) */
bool PickColor(QWidget* parent, Seq::Color& c, bool alpha = false);

class ColorButton : public QPushButton
{
    Q_OBJECT
public:
    explicit ColorButton(QWidget* parent = nullptr);
    void            SetColor(const Seq::Color& c);
    Seq::Color      GetColor() const { return color; }
signals:
    void            ColorChanged(Seq::Color c);
protected:
    void            paintEvent(QPaintEvent*) override;
private:
    Seq::Color      color = Seq::Colors::White;
};

class CurveButton : public QPushButton
{
    Q_OBJECT
public:
    explicit CurveButton(QWidget* parent = nullptr);
    void            SetCurve(const Seq::Curve& c);
    const Seq::Curve& GetCurve() const { return curve; }
signals:
    void            CurveChanged(Seq::Curve c);
protected:
    void            paintEvent(QPaintEvent*) override;
private:
    Seq::Curve      curve;
};

class GradientButton : public QPushButton
{
    Q_OBJECT
public:
    explicit GradientButton(QWidget* parent = nullptr);
    void            SetGradient(const Seq::ColorGradient& g);
    const Seq::ColorGradient& GetGradient() const { return gradient; }
signals:
    void            GradientChanged(Seq::ColorGradient g);
protected:
    void            paintEvent(QPaintEvent*) override;
private:
    Seq::ColorGradient gradient;
};

}
