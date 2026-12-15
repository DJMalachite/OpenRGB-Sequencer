/*---------------------------------------------------------*\
| Panels.h                                                  |
|                                                           |
|   Effect palette (drag effects onto the timeline) and the  |
|   live preview that draws every LED at its location.      |
\*---------------------------------------------------------*/

#pragma once

#include <QLineEdit>
#include <QTreeWidget>
#include <QWidget>
#include <functional>
#include <set>
#include "Engine.h"

namespace SeqUi
{

extern const char* EffectMime;

/*---------------------------------------------------------*\
| Palette                                                   |
\*---------------------------------------------------------*/
class PaletteTree : public QTreeWidget
{
    Q_OBJECT
public:
    explicit PaletteTree(QWidget* parent = nullptr);
protected:
    void    startDrag(Qt::DropActions actions) override;
};

class EffectPalette : public QWidget
{
    Q_OBJECT
public:
    explicit EffectPalette(QWidget* parent = nullptr);
    std::string SelectedType() const;

signals:
    void    Armed(QString typeId);          /* selection changed */
    void    Activated(QString typeId);      /* double-click: add at cursor */

private:
    QLineEdit*      filter;
    PaletteTree*    tree;
    void            Populate(const QString& text);
};

/*---------------------------------------------------------*\
| Preview                                                   |
\*---------------------------------------------------------*/
class PreviewWidget : public QWidget
{
    Q_OBJECT
public:
    explicit PreviewWidget(QWidget* parent = nullptr);

    void    SetEngine(Seq::Engine* e) { engine = e; }
    void    SetTree(Seq::TreePtr t);
    void    SetHighlight(const Seq::NodeId& id);    /* selected timeline row */
    void    Tick();                                  /* pull the latest frame */

    bool    layoutMode = false;                      /* drag devices/zones to arrange */
    bool    zoneMode   = false;                      /* in layout mode, drag zones rather than devices */
    int     ledSize    = 0;                          /* 0 = auto */

    /* device or zone key, and the move in LED grid units */
    std::function<void(const std::string& key, int dx, int dy)> onMoved;

protected:
    void    paintEvent(QPaintEvent*) override;
    void    mousePressEvent(QMouseEvent*) override;
    void    mouseMoveEvent(QMouseEvent*) override;
    void    mouseReleaseEvent(QMouseEvent*) override;
    void    wheelEvent(QWheelEvent*) override;

private:
    Seq::Engine*        engine = nullptr;
    Seq::TreePtr        tree;
    std::vector<Seq::Color> frame;
    std::set<int>       highlight;
    int                 minX = 0, minY = 0, maxX = 0, maxY = 0;
    double              zoom = 1.0;
    QPointF             pan;

    /* layout drag */
    std::string         dragKey;
    std::set<int>       dragLeaves;
    QPoint              dragStart;
    QPoint              dragDelta;          /* in grid units */
    int                 dragOrigX = 0, dragOrigY = 0;
    bool                panning = false;
    QPoint              panStart;
    QPointF             panOrig;

    void    Bounds();
    double  Scale() const;
    QPointF LedPos(int leaf) const;
    int     LeafAt(const QPoint& p) const;
};

}
