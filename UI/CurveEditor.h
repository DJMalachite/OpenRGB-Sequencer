/*---------------------------------------------------------*\
| CurveEditor.h                                             |
|                                                           |
|   Vixen-style curve editor: drag points, double-click to  |
|   add, right-click to delete, presets, function           |
|   generator and the shared curve library.                 |
\*---------------------------------------------------------*/

#pragma once

#include <QDialog>
#include <QWidget>
#include "Curve.h"

class QComboBox;
class QLabel;

namespace SeqUi
{

class CurveCanvas : public QWidget
{
    Q_OBJECT
public:
    explicit CurveCanvas(QWidget* parent = nullptr);
    void            SetCurve(const Seq::Curve& c);
    Seq::Curve      GetCurve() const { return curve; }
signals:
    void            Changed();
    void            Hover(double x, double y);
protected:
    void            paintEvent(QPaintEvent*) override;
    void            mousePressEvent(QMouseEvent*) override;
    void            mouseMoveEvent(QMouseEvent*) override;
    void            mouseReleaseEvent(QMouseEvent*) override;
    void            mouseDoubleClickEvent(QMouseEvent*) override;
private:
    Seq::Curve      curve;
    int             dragIndex = -1;
    QRect           plotRect() const;
    QPointF         toScreen(double x, double y) const;
    void            toCurve(const QPoint& p, double& x, double& y) const;
    int             hitTest(const QPoint& p) const;
};

class CurveEditorDialog : public QDialog
{
    Q_OBJECT
public:
    explicit CurveEditorDialog(const Seq::Curve& c, QWidget* parent = nullptr);
    Seq::Curve      Result() const;

    static bool     Edit(QWidget* parent, Seq::Curve& c);

private:
    CurveCanvas*    canvas;
    QComboBox*      library;
    QLabel*         status;
    QLabel*         linkLabel;
    std::string     linkedName;
    void            RefreshLibrary();
    void            UpdateLinkLabel();
    void            Generate();
};

}
