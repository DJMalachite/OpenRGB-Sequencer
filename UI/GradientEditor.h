/*---------------------------------------------------------*\
| GradientEditor.h                                          |
|                                                           |
|   Vixen-style gradient editor: colour stops under the     |
|   bar, alpha stops above it, focus (mid-point) diamonds   |
|   between stops, and the shared gradient library.         |
\*---------------------------------------------------------*/

#pragma once

#include <QDialog>
#include <QWidget>
#include "ColorGradient.h"

class QComboBox;
class QDoubleSpinBox;
class QLabel;

namespace SeqUi
{

class ColorButton;

class GradientCanvas : public QWidget
{
    Q_OBJECT
public:
    explicit GradientCanvas(QWidget* parent = nullptr);
    void            SetGradient(const Seq::ColorGradient& g);
    Seq::ColorGradient GetGradient() const { return grad; }

    enum class Kind { None, Color, Alpha, ColorFocus, AlphaFocus };
    Kind            selKind = Kind::None;
    int             selIndex = -1;

    void            UpdateSelected(double pos, double focus, const Seq::Color* c, const double* alpha);
    void            DeleteSelected();

signals:
    void            Changed();
    void            SelectionChanged();
protected:
    void            paintEvent(QPaintEvent*) override;
    void            mousePressEvent(QMouseEvent*) override;
    void            mouseMoveEvent(QMouseEvent*) override;
    void            mouseReleaseEvent(QMouseEvent*) override;
    void            mouseDoubleClickEvent(QMouseEvent*) override;
    void            keyPressEvent(QKeyEvent*) override;
private:
    Seq::ColorGradient grad;
    bool            dragging = false;
    QRect           barRect() const;
    double          posFromX(int x) const;
    int             xFromPos(double p) const;
    void            hitTest(const QPoint& p, Kind& kind, int& index) const;
    std::vector<int> sortedColorOrder() const;
    std::vector<int> sortedAlphaOrder() const;
};

class GradientEditorDialog : public QDialog
{
    Q_OBJECT
public:
    explicit GradientEditorDialog(const Seq::ColorGradient& g, QWidget* parent = nullptr);
    Seq::ColorGradient Result() const;

    static bool     Edit(QWidget* parent, Seq::ColorGradient& g);

private:
    GradientCanvas* canvas;
    QComboBox*      library;
    QDoubleSpinBox* posSpin;
    QDoubleSpinBox* focusSpin;
    QDoubleSpinBox* alphaSpin;
    ColorButton*    colorBtn;
    QLabel*         linkLabel;
    std::string     linkedName;
    bool            updating = false;
    void            RefreshLibrary();
    void            SyncControls();
    void            UpdateLinkLabel();
    void            Unlink();
};

}
