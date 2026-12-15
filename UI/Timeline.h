/*---------------------------------------------------------*\
| Timeline.h                                                |
|                                                           |
|   The sequence editor grid: element rows on the left,     |
|   time ruler, audio waveform and mark bars on top, and    |
|   effects drawn as blocks with a rendered thumbnail.      |
\*---------------------------------------------------------*/

#pragma once

#include <QImage>
#include <QWidget>
#include <functional>
#include <QTimer>
#include <map>
#include <set>
#include "Engine.h"
#include "Sequence.h"

class QScrollBar;
class QMenu;

namespace SeqUi
{

using JsonMap = std::map<std::string, nlohmann::json>;   /* effect id -> json (null = absent) */

class TimelineWidget : public QWidget
{
    Q_OBJECT
public:
    explicit TimelineWidget(QWidget* parent = nullptr);

    void    SetEngine(Seq::Engine* e) { engine = e; }
    void    SetSequence(Seq::SequencePtr seq);
    void    SetTree(Seq::TreePtr tree);
    void    RefreshRows();
    /* mode 0 collapse all, 1 expand groups (not down to single LEDs), 2 expand everything */
    void    SetAllExpanded(int mode);
    void    RefreshEffects();               /* effects list changed */

    double  CursorMs() const { return cursorMs; }
    void    SetCursorMs(double ms, bool ensureVisible = true);
    void    SetPlayheadMs(double ms, bool playing);

    std::vector<Seq::EffectPtr> SelectedEffects() const;
    void    SelectEffects(const std::set<std::string>& ids);
    void    SelectAll();
    void    ClearSelection();
    Seq::NodeId SelectedRow() const { return selectedRow; }
    std::vector<Seq::NodeId> VisibleRows() const;      /* rows top to bottom, without "Missing elements" */
    std::pair<double,double> TimeSelection() const { return {selStartMs, selEndMs}; }

    void    ZoomBy(double factor, double anchorMs = -1);
    void    ZoomToFit();
    double  PxPerSec() const { return pxPerMs * 1000.0; }
    void    SetPxPerSec(double v);

    bool    snapEnabled = true;
    int     snapPixels  = 8;
    bool    drawMode    = false;
    std::string armedType;                  /* palette selection for draw/double-click */
    std::string activeMarks;                /* collection for tapping and mark editing */
    bool    showThumbnails = true;
    double  defaultEffectMs = 2000;

    /*-----------------------------------------------------*\
    | Owner hooks (edits go through the owner's undo stack) |
    \*-----------------------------------------------------*/
    std::function<void(const QString& label, const JsonMap& before)>  onEffectsEdited;
    std::function<void(const QString& label, const nlohmann::json& marksBefore)> onMarksEdited;
    std::function<void(const QString& label, const nlohmann::json& markersBefore)> onMarkersEdited;
    std::function<Seq::EffectPtr(const std::string& type, const Seq::NodeId& row, double startMs, double durMs)> onCreateEffect;
    std::function<void(QMenu& menu, bool onEffect)> onContextMenu;
    std::function<void(const Seq::EffectPtr&)> onEffectActivated;  /* double-click */

    static nlohmann::json MarksJson(const Seq::Sequence& s);

    void    TapMark();
    void    DeleteSelectedMarks();
    bool    HasSelectedMarks() const { return !selectedMarks.empty(); }

signals:
    void    SelectionChanged();
    void    CursorMoved(double ms);
    void    RowSelected(QString id);
    void    ZoomChanged();

protected:
    void    paintEvent(QPaintEvent*) override;
    void    resizeEvent(QResizeEvent*) override;
    void    mousePressEvent(QMouseEvent*) override;
    void    mouseMoveEvent(QMouseEvent*) override;
    void    mouseReleaseEvent(QMouseEvent*) override;
    void    mouseDoubleClickEvent(QMouseEvent*) override;
    void    wheelEvent(QWheelEvent*) override;
    void    keyPressEvent(QKeyEvent*) override;
    void    contextMenuEvent(QContextMenuEvent*) override;
    void    dragEnterEvent(QDragEnterEvent*) override;
    void    dragMoveEvent(QDragMoveEvent*) override;
    void    dropEvent(QDropEvent*) override;

private:
    Seq::Engine*        engine = nullptr;
    Seq::SequencePtr    seq;
    Seq::TreePtr        tree;

    /* rows */
    struct Lane
    {
        std::vector<Seq::EffectPtr> effects;
    };
    struct Row
    {
        Seq::NodeId id;
        QString     name;
        int         depth = 0;
        bool        hasChildren = false;
        bool        expanded = false;
        int         y = 0;          /* content coordinates */
        int         height = 0;
        int         laneH = 24;     /* height of each lane in this row */
        std::vector<Lane> lanes;
    };
    std::vector<Row>    rows;
    /* an element can appear on several rows (an LED under its device and in a group): */
    /* every row it appears on, top to bottom                                          */
    std::map<Seq::NodeId, std::vector<int>> rowIndex;
    int     NearestRowOf(const Seq::NodeId& id, int nearRow) const;
    int                 contentHeight = 0;
    static constexpr const char* OrphanRow = "__orphans__";

    /* view */
    double  pxPerMs = 0.1;
    double  scrollMs = 0;
    int     scrollY = 0;
    double  cursorMs = 0;
    double  playheadMs = -1;
    bool    playing = false;
    double  selStartMs = 0, selEndMs = 0;
    QScrollBar* hbar;
    QScrollBar* vbar;

    /* selection */
    std::set<std::string> selected;
    Seq::NodeId selectedRow;
    std::set<std::pair<std::string,int>> selectedMarks;   /* collection id, index */

    /* ruler reference markers */
    int             selectedMarker = -1;
    int             markerDrag     = -1;
    nlohmann::json  markersBefore;
    int     HitMarker(const QPoint& p) const;
    void    AddMarker(double ms);
    void    DeleteMarker(int i);
    void    RenameMarker(int i);
    void    RecolourMarker(int i);
    void    JumpToMarker(int dir);
    void    SortMarkers();
public:
    static nlohmann::json MarkersJson(const Seq::Sequence& s);
private:

    /* interaction */
    enum class Drag { None, Cursor, TimeSelect, Move, ResizeL, ResizeR, Rubber, Draw, MarkMove, MarkResize, HeaderSplit, RowResize, ScaleL, ScaleR, MarkerMove };
    Drag    drag = Drag::None;
    QPoint  pressPos;
    double  pressMs = 0;
    bool    dragMoved = false;
    std::string pressEffect;
    struct Orig { double start; double dur; Seq::NodeId target; };
    std::map<std::string, Orig> orig;
    JsonMap dragBefore;
    nlohmann::json marksBefore;
    std::vector<std::pair<std::string, Seq::Mark>> origMarks;
    QRect   rubber;
    double  rubberMs = 0;           /* rubber band anchor in content coordinates, */
    int     rubberContentY = 0;     /* so it stays put while the view scrolls     */
    QTimer* autoScroll = nullptr;   /* scrolls while a drag is held past an edge  */
    QPoint  lastDragPos;
    Qt::KeyboardModifiers lastDragMods;
    void    AutoScrollTick();
    void    ReplayDrag();           /* re-run the drag at the last mouse position after scrolling */
public:
    /* select every effect, on all rows, that overlaps the time selection */
    int     SelectInTimeSelection();
private:
    QRect   drawRect;
    Seq::NodeId drawRow;
    int     drawRowIndex = -1;
    double  snapLineMs = -1;
    int     headerW = 230;

    /* thumbnails */
    struct Thumb { uint64_t rev = 0; int w = 0; int h = 0; QImage img; };
    mutable std::map<const Seq::EffectInstance*, Thumb> thumbs;

    /* layout */
    int     RulerH() const { return 24; }
    int     WaveH() const;
    int     MarkBarsH() const;
    int     TopH() const { return RulerH() + WaveH() + MarkBarsH(); }
    QRect   GridRect() const;
    QRect   HeaderRect() const;
    int     MsToX(double ms) const;
    double  XToMs(int x) const;
    int     RowAtY(int y) const;            /* widget y -> row index */
    int     LaneH() const { return defaultLaneH; }
    int     defaultLaneH = 24;
    int     resizeRow = -1;     /* row whose height is being dragged */
    int     resizeStartLaneH = 24;
    int     RowEdgeAt(const QPoint& pos) const;     /* header: row whose bottom edge is under pos, or -1 */

    void    BuildRows();
    void    AddRowRecursive(const Seq::NodeId& id, int depth, std::set<Seq::NodeId>& onPath);
    void    LayoutRows();
    void    UpdateScrollBars();
    void    EnsureVisible(double ms);

    struct Hit
    {
        Seq::EffectPtr effect;
        int     row = -1;
        int     edge = 0;    /* -1 left, 1 right */
    };
    Hit     HitTest(const QPoint& p) const;
    QRect   EffectRect(const Seq::EffectPtr& e, int row, int lane) const;
    bool    HitMark(const QPoint& p, std::string& coll, int& idx, int& edge) const;
    std::vector<const Seq::MarkCollection*> BarCollections() const;

    double  Snap(double ms, const std::set<std::string>& exclude);
    JsonMap SnapshotSelected() const;

    void    PaintRuler(QPainter& p);
    void    PaintWave(QPainter& p);
    void    PaintBeatLines(QPainter& p, const QRect& r, bool labels);
    /* grid lines in [t0, t1]: level 0 bar, 1 beat, 2 sub-beat; levels closer than a few pixels are skipped */
    void    ForGridLines(double t0, double t1, const std::function<void(double, int, long long)>& fn) const;
    void    PaintMarkBars(QPainter& p);
    void    PaintHeader(QPainter& p);
    void    PaintGrid(QPainter& p);
    void    PaintEffect(QPainter& p, const Seq::EffectPtr& e, const QRect& r);
    const QImage* Thumbnail(const Seq::EffectPtr& e, int w, int h) const;
};

}
