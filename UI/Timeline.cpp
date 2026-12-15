#include "Timeline.h"
#include <QApplication>
#include <QColorDialog>
#include <QContextMenuEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include "EffectBase.h"
#include "Settings.h"
#include "Widgets.h"

namespace SeqUi
{

static const char* kEffectMime = "application/x-openrgb-seq-effect";

static QString FormatTime(double ms, bool withMs = true)
{
    if(ms < 0) ms = 0;
    int total = (int)(ms / 1000);
    int m = total / 60;
    int s = total % 60;
    int r = (int)std::fmod(ms, 1000.0);
    if(withMs) return QString("%1:%2.%3").arg(m).arg(s, 2, 10, QChar('0')).arg(r, 3, 10, QChar('0'));
    return QString("%1:%2").arg(m).arg(s, 2, 10, QChar('0'));
}

TimelineWidget::TimelineWidget(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAcceptDrops(true);
    setMinimumSize(400, 200);
    defaultLaneH = std::clamp(Seq::Settings::Get().ui.value("laneHeight", 24), 12, 300);

    hbar = new QScrollBar(Qt::Horizontal, this);
    vbar = new QScrollBar(Qt::Vertical, this);
    connect(hbar, &QScrollBar::valueChanged, this, [this](int v)
    {
        scrollMs = v;
        update();
    });
    connect(vbar, &QScrollBar::valueChanged, this, [this](int v)
    {
        scrollY = v;
        update();
    });
    autoScroll = new QTimer(this);
    autoScroll->setInterval(30);
    connect(autoScroll, &QTimer::timeout, this, [this]() { AutoScrollTick(); });
}

void TimelineWidget::ReplayDrag()
{
    if(drag == Drag::None) return;
    QMouseEvent me(QEvent::MouseMove, QPointF(lastDragPos), QPointF(mapToGlobal(lastDragPos)),
                   Qt::NoButton, Qt::LeftButton, lastDragMods);
    mouseMoveEvent(&me);
}

void TimelineWidget::AutoScrollTick()
{
    if(drag == Drag::None || drag == Drag::HeaderSplit || drag == Drag::RowResize)
    {
        autoScroll->stop();
        return;
    }
    QRect g = GridRect();
    auto speed = [](int over) { return std::min(60, 4 + over / 2); };
    int dy = 0, dx = 0;
    if(lastDragPos.y() > g.bottom()) dy = speed(lastDragPos.y() - g.bottom());
    else if(lastDragPos.y() < g.top() && drag != Drag::TimeSelect) dy = -speed(g.top() - lastDragPos.y());
    if(lastDragPos.x() > g.right()) dx = speed(lastDragPos.x() - g.right());
    else if(lastDragPos.x() < g.left() && lastDragPos.x() > headerW - 40) dx = -speed(g.left() - lastDragPos.x());
    if(dy == 0 && dx == 0)
    {
        autoScroll->stop();
        return;
    }
    int vy = vbar->value(), hx = hbar->value();
    if(dy) vbar->setValue(vy + dy);
    if(dx) hbar->setValue(hx + (int)std::ceil(dx / pxPerMs));
    if(vbar->value() != vy || hbar->value() != hx) ReplayDrag();
}

int TimelineWidget::SelectInTimeSelection()
{
    if(!seq || selEndMs <= selStartMs) return 0;
    std::set<std::string> sel;
    for(const Row& r : rows)
        for(const Lane& l : r.lanes)
            for(const auto& e : l.effects)
                if(e->startMs < selEndMs && e->EndMs() > selStartMs) sel.insert(e->id);
    selected = sel;
    emit SelectionChanged();
    update();
    return (int)sel.size();
}

/*---------------------------------------------------------*\
| Model                                                     |
\*---------------------------------------------------------*/
void TimelineWidget::SetSequence(Seq::SequencePtr s)
{
    seq = std::move(s);
    selected.clear();
    selectedMarks.clear();
    selectedMarker = -1;
    markerDrag = -1;
    thumbs.clear();
    if(seq) pxPerMs = std::clamp(seq->zoomPxPerSec / 1000.0, 0.001, 5.0);
    scrollMs = 0;
    cursorMs = 0;
    activeMarks = seq && !seq->markCollections.empty() ? seq->markCollections.front().id : std::string();
    RefreshRows();
}

void TimelineWidget::SetTree(Seq::TreePtr t)
{
    tree = std::move(t);
    RefreshRows();
}

void TimelineWidget::RefreshRows()
{
    BuildRows();
    LayoutRows();
    UpdateScrollBars();
    update();
}

void TimelineWidget::RefreshEffects()
{
    if(!seq)
    {
        update();
        return;
    }
    std::set<std::string> alive;
    for(const auto& e : seq->effects) alive.insert(e->id);
    for(auto it = selected.begin(); it != selected.end();)
    {
        if(!alive.count(*it)) it = selected.erase(it);
        else ++it;
    }
    for(auto it = thumbs.begin(); it != thumbs.end();)
    {
        bool found = false;
        for(const auto& e : seq->effects) if(e.get() == it->first) { found = true; break; }
        if(!found) it = thumbs.erase(it);
        else ++it;
    }
    LayoutRows();
    UpdateScrollBars();
    update();
}

void TimelineWidget::AddRowRecursive(const Seq::NodeId& id, int depth, std::set<Seq::NodeId>& onPath)
{
    if(!tree || onPath.count(id)) return;
    const Seq::ElementNode* n = tree->Find(id);
    if(!n) return;
    Row r;
    r.id = id;
    r.name = QString::fromStdString(n->name);
    r.depth = depth;
    r.hasChildren = !n->children.empty();
    auto it = seq ? seq->rows.find(id) : std::map<Seq::NodeId, Seq::RowState>::iterator();
    r.expanded = seq && it != seq->rows.end() && it->second.expanded;
    if(depth == 0 && seq && it == seq->rows.end()) r.expanded = true;
    rows.push_back(r);
    if(r.expanded && r.hasChildren)
    {
        onPath.insert(id);
        for(const Seq::NodeId& c : n->children) AddRowRecursive(c, depth + 1, onPath);
        onPath.erase(id);
    }
}

void TimelineWidget::SetAllExpanded(int mode)
{
    if(!seq || !tree) return;
    for(const auto& kv : tree->nodes)
    {
        const Seq::ElementNode& n = kv.second;
        if(n.children.empty()) continue;
        bool open = false;
        if(mode == 2) open = true;
        else if(mode == 1)
        {
            /* a node whose children are all LEDs is a strip or zone: leave it closed */
            open = false;
            for(const Seq::NodeId& c : n.children)
            {
                const Seq::ElementNode* cn = tree->Find(c);
                if(cn && !cn->isLeaf) { open = true; break; }
            }
        }
        seq->rows[n.id].expanded = open;
    }
    RefreshRows();
}

void TimelineWidget::BuildRows()
{
    rows.clear();
    rowIndex.clear();
    if(!tree) return;
    std::set<Seq::NodeId> onPath;
    for(const Seq::NodeId& r : tree->roots)
    {
        const Seq::ElementNode* n = tree->Find(r);
        if(n && r == Seq::ElementTree::GroupsId && n->children.empty()) continue;
        AddRowRecursive(r, 0, onPath);
    }
    /* effects whose target is gone */
    if(seq)
    {
        bool orphans = false;
        for(const auto& e : seq->effects) if(!tree->Find(e->target)) { orphans = true; break; }
        if(orphans)
        {
            Row r;
            r.id = OrphanRow;
            r.name = "Missing elements";
            rows.push_back(r);
        }
    }
    for(size_t i = 0; i < rows.size(); i++) rowIndex[rows[i].id].push_back((int)i);
}

void TimelineWidget::LayoutRows()
{
    for(Row& r : rows) r.lanes.clear();
    if(seq)
    {
        std::vector<Seq::EffectPtr> sorted = seq->effects;
        std::stable_sort(sorted.begin(), sorted.end(), [](const Seq::EffectPtr& a, const Seq::EffectPtr& b) { return a->startMs < b->startMs; });
        for(const auto& e : sorted)
        {
            const std::vector<int>* where;
            auto it = rowIndex.find(e->target);
            if(it != rowIndex.end()) where = &it->second;
            else
            {
                if(tree && tree->Find(e->target)) continue;     /* row collapsed: not shown */
                auto o = rowIndex.find(OrphanRow);
                if(o == rowIndex.end()) continue;
                where = &o->second;
            }
            for(int ri : *where)                                /* shown on every row of that element */
            {
                Row& r = rows[ri];
                bool placed = false;
                for(Lane& l : r.lanes)
                {
                    if(l.effects.empty() || l.effects.back()->EndMs() <= e->startMs + 0.5)
                    {
                        l.effects.push_back(e);
                        placed = true;
                        break;
                    }
                }
                if(!placed)
                {
                    Lane l;
                    l.effects.push_back(e);
                    r.lanes.push_back(l);
                }
            }
        }
    }
    int y = 0;
    for(Row& r : rows)
    {
        r.y = y;
        r.laneH = defaultLaneH;
        if(seq)
        {
            auto rs = seq->rows.find(r.id);
            if(rs != seq->rows.end() && rs->second.height > 0) r.laneH = rs->second.height;
        }
        r.height = r.laneH * std::max<int>(1, (int)r.lanes.size());
        y += r.height;
    }
    contentHeight = y;
}

/*---------------------------------------------------------*\
| Geometry                                                  |
\*---------------------------------------------------------*/
int TimelineWidget::WaveH() const
{
    return (engine && engine->player().Audio()) ? 96 : 0;
}

std::vector<const Seq::MarkCollection*> TimelineWidget::BarCollections() const
{
    std::vector<const Seq::MarkCollection*> out;
    if(!seq) return out;
    for(const auto& m : seq->markCollections)
    {
        if(m.visible && m.showMarkBar) out.push_back(&m);
    }
    return out;
}

int TimelineWidget::MarkBarsH() const
{
    return (int)BarCollections().size() * 18;
}

QRect TimelineWidget::HeaderRect() const
{
    int sb = vbar->sizeHint().width();
    int hb = hbar->sizeHint().height();
    return QRect(0, TopH(), headerW, height() - TopH() - hb);
    (void)sb;
}

QRect TimelineWidget::GridRect() const
{
    int sb = vbar->sizeHint().width();
    int hb = hbar->sizeHint().height();
    return QRect(headerW, TopH(), width() - headerW - sb, height() - TopH() - hb);
}

int TimelineWidget::MsToX(double ms) const
{
    return headerW + (int)std::lround((ms - scrollMs) * pxPerMs);
}

double TimelineWidget::XToMs(int x) const
{
    return scrollMs + (x - headerW) / pxPerMs;
}

int TimelineWidget::RowAtY(int y) const
{
    int cy = y - TopH() + scrollY;
    for(size_t i = 0; i < rows.size(); i++)
    {
        if(cy >= rows[i].y && cy < rows[i].y + rows[i].height) return (int)i;
    }
    return -1;
}

void TimelineWidget::resizeEvent(QResizeEvent*)
{
    int sb = vbar->sizeHint().width();
    int hb = hbar->sizeHint().height();
    hbar->setGeometry(headerW, height() - hb, width() - headerW - sb, hb);
    vbar->setGeometry(width() - sb, TopH(), sb, height() - TopH() - hb);
    UpdateScrollBars();
}

void TimelineWidget::UpdateScrollBars()
{
    double len = seq ? seq->lengthMs : 60000;
    QRect g = GridRect();
    double visibleMs = g.width() / pxPerMs;
    hbar->blockSignals(true);
    hbar->setRange(0, std::max(0, (int)(len - visibleMs + 1000)));
    hbar->setPageStep((int)visibleMs);
    hbar->setSingleStep(std::max(1, (int)(visibleMs / 20)));
    hbar->setValue((int)scrollMs);
    hbar->blockSignals(false);
    scrollMs = hbar->value();

    vbar->blockSignals(true);
    vbar->setRange(0, std::max(0, contentHeight - g.height()));
    vbar->setPageStep(g.height());
    vbar->setSingleStep(LaneH());
    vbar->setValue(scrollY);
    vbar->blockSignals(false);
    scrollY = vbar->value();

    int sb = vbar->sizeHint().width();
    int hb = hbar->sizeHint().height();
    vbar->setGeometry(width() - sb, TopH(), sb, height() - TopH() - hb);
}

void TimelineWidget::EnsureVisible(double ms)
{
    QRect g = GridRect();
    double visibleMs = g.width() / pxPerMs;
    if(ms < scrollMs || ms > scrollMs + visibleMs * 0.95)
    {
        scrollMs = std::max(0.0, ms - visibleMs * 0.1);
        UpdateScrollBars();
    }
}

void TimelineWidget::SetCursorMs(double ms, bool ensure)
{
    cursorMs = std::max(0.0, ms);
    if(ensure) EnsureVisible(cursorMs);
    update();
    emit CursorMoved(cursorMs);
}

void TimelineWidget::SetPlayheadMs(double ms, bool isPlaying)
{
    playheadMs = ms;
    playing = isPlaying;
    if(playing)
    {
        QRect g = GridRect();
        double visibleMs = g.width() / pxPerMs;
        if(ms > scrollMs + visibleMs * 0.9 || ms < scrollMs)
        {
            scrollMs = std::max(0.0, ms - visibleMs * 0.1);
            UpdateScrollBars();
        }
    }
    update();
}

void TimelineWidget::ZoomBy(double factor, double anchorMs)
{
    if(anchorMs < 0) anchorMs = cursorMs;
    int ax = MsToX(anchorMs);
    pxPerMs = std::clamp(pxPerMs * factor, 0.002, 5.0);
    scrollMs = std::max(0.0, anchorMs - (ax - headerW) / pxPerMs);
    if(seq) seq->zoomPxPerSec = pxPerMs * 1000.0;
    UpdateScrollBars();
    update();
    emit ZoomChanged();
}

void TimelineWidget::SetPxPerSec(double v)
{
    pxPerMs = std::clamp(v / 1000.0, 0.002, 5.0);
    if(seq) seq->zoomPxPerSec = pxPerMs * 1000.0;
    UpdateScrollBars();
    update();
}

void TimelineWidget::ZoomToFit()
{
    if(!seq) return;
    QRect g = GridRect();
    pxPerMs = std::clamp(g.width() / std::max(1000.0, seq->lengthMs), 0.002, 5.0);
    scrollMs = 0;
    seq->zoomPxPerSec = pxPerMs * 1000.0;
    UpdateScrollBars();
    update();
    emit ZoomChanged();
}

std::vector<Seq::NodeId> TimelineWidget::VisibleRows() const
{
    std::vector<Seq::NodeId> out;
    for(const Row& r : rows) if(r.id != OrphanRow) out.push_back(r.id);
    return out;
}

int TimelineWidget::RowEdgeAt(const QPoint& pos) const
{
    if(pos.x() >= headerW - 3 || pos.y() <= TopH()) return -1;
    for(size_t i = 0; i < rows.size(); i++)
    {
        int bottom = TopH() + rows[i].y - scrollY + rows[i].height;
        if(std::abs(pos.y() - bottom) <= 3) return (int)i;
    }
    return -1;
}

QRect TimelineWidget::EffectRect(const Seq::EffectPtr& e, int row, int lane) const
{
    const Row& r = rows[row];
    int x0 = MsToX(e->startMs);
    int x1 = MsToX(e->EndMs());
    int y = TopH() + r.y - scrollY + lane * r.laneH;
    return QRect(x0, y + 1, std::max(3, x1 - x0), r.laneH - 2);
}

int TimelineWidget::NearestRowOf(const Seq::NodeId& id, int nearRow) const
{
    auto it = rowIndex.find(id);
    if(it == rowIndex.end() || it->second.empty()) return -1;
    int best = it->second.front();
    for(int r : it->second) if(std::abs(r - nearRow) < std::abs(best - nearRow)) best = r;
    return best;
}

TimelineWidget::Hit TimelineWidget::HitTest(const QPoint& p) const
{
    Hit h;
    int ri = RowAtY(p.y());
    h.row = ri;
    if(ri < 0 || p.x() < headerW) return h;
    const Row& r = rows[ri];
    for(size_t li = 0; li < r.lanes.size(); li++)
    {
        for(const auto& e : r.lanes[li].effects)
        {
            QRect rc = EffectRect(e, ri, (int)li);
            if(rc.adjusted(-3, 0, 3, 0).contains(p))
            {
                h.effect = e;
                if(std::abs(p.x() - rc.left()) <= 4 && rc.width() > 10) h.edge = -1;
                else if(std::abs(p.x() - rc.right()) <= 4 && rc.width() > 10) h.edge = 1;
                return h;
            }
        }
    }
    return h;
}

bool TimelineWidget::HitMark(const QPoint& p, std::string& coll, int& idx, int& edge) const
{
    auto bars = BarCollections();
    int y0 = RulerH() + WaveH();
    for(size_t b = 0; b < bars.size(); b++)
    {
        QRect band(headerW, y0 + (int)b * 18, width() - headerW, 18);
        if(!band.contains(p)) continue;
        coll = bars[b]->id;
        for(int i = (int)bars[b]->marks.size() - 1; i >= 0; i--)
        {
            const Seq::Mark& m = bars[b]->marks[i];
            int x0 = MsToX(m.startMs);
            int x1 = MsToX(m.startMs + m.durationMs);
            if(p.x() >= x0 - 3 && p.x() <= std::max(x0 + 3, x1))
            {
                idx = i;
                edge = (m.durationMs > 0 && std::abs(p.x() - x1) <= 3) ? 1 : 0;
                return true;
            }
        }
        idx = -1;
        return true;
    }
    return false;
}

/*---------------------------------------------------------*\
| Selection                                                 |
\*---------------------------------------------------------*/
std::vector<Seq::EffectPtr> TimelineWidget::SelectedEffects() const
{
    std::vector<Seq::EffectPtr> out;
    if(!seq) return out;
    for(const auto& e : seq->effects) if(selected.count(e->id)) out.push_back(e);
    return out;
}

void TimelineWidget::SelectEffects(const std::set<std::string>& ids)
{
    selected = ids;
    update();
    emit SelectionChanged();
}

void TimelineWidget::SelectAll()
{
    if(!seq) return;
    selected.clear();
    for(const auto& e : seq->effects) selected.insert(e->id);
    update();
    emit SelectionChanged();
}

void TimelineWidget::ClearSelection()
{
    if(selected.empty()) return;
    selected.clear();
    update();
    emit SelectionChanged();
}

JsonMap TimelineWidget::SnapshotSelected() const
{
    JsonMap m;
    for(const auto& e : SelectedEffects()) m[e->id] = e->ToJson();
    return m;
}

nlohmann::json TimelineWidget::MarksJson(const Seq::Sequence& s)
{
    nlohmann::json a = nlohmann::json::array();
    for(const auto& m : s.markCollections) a.push_back(m.ToJson());
    return a;
}

/*---------------------------------------------------------*\
| Snapping                                                  |
\*---------------------------------------------------------*/
double TimelineWidget::Snap(double ms, const std::set<std::string>& exclude)
{
    snapLineMs = -1;
    if(!snapEnabled || !seq || (QApplication::keyboardModifiers() & Qt::AltModifier)) return ms;
    double best = ms;
    double bestPx = snapPixels + 1;
    auto consider = [&](double cand)
    {
        double px = std::fabs(cand - ms) * pxPerMs;
        if(px < bestPx)
        {
            bestPx = px;
            best = cand;
        }
    };
    for(const auto& mc : seq->markCollections)
    {
        if(!mc.visible) continue;
        for(const auto& m : mc.marks)
        {
            consider(m.startMs);
            if(m.durationMs > 0) consider(m.startMs + m.durationMs);
        }
    }
    for(const auto& e : seq->effects)
    {
        if(exclude.count(e->id)) continue;
        consider(e->startMs);
        consider(e->EndMs());
    }
    for(int i = 0; i < (int)seq->markers.size(); i++)
    {
        if(i != markerDrag) consider(seq->markers[i].ms);
    }
    if(seq->grid.Active() && seq->grid.snap)
    {
        /* nearest line of the finest level drawn */
        double win = (snapPixels + 1) / pxPerMs;
        ForGridLines(ms - win, ms + win, [&](double t, int, long long) { consider(t); });
    }
    consider(cursorMs);
    consider(0);
    if(bestPx <= snapPixels)
    {
        snapLineMs = best;
        return best;
    }
    return ms;
}

/*---------------------------------------------------------*\
| Painting                                                  |
\*---------------------------------------------------------*/
void TimelineWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(40, 40, 42));
    PaintGrid(p);
    PaintHeader(p);
    PaintRuler(p);
    PaintWave(p);
    PaintMarkBars(p);

    /* corner */
    QRect corner(0, 0, headerW, TopH());
    p.fillRect(corner, QColor(30, 30, 32));
    p.setPen(QColor(200, 200, 200));
    p.drawText(corner.adjusted(6, 2, -4, 0), Qt::AlignLeft | Qt::AlignTop,
               QString("%1  /  %2").arg(FormatTime(playing ? playheadMs : cursorMs)).arg(FormatTime(seq ? seq->lengthMs : 0, false)));
    if(!activeMarks.empty() && seq)
    {
        const Seq::MarkCollection* mc = seq->FindMarks(activeMarks);
        if(mc)
        {
            p.setPen(ToQ(mc->color));
            p.drawText(corner.adjusted(6, 0, -4, -2), Qt::AlignLeft | Qt::AlignBottom, QString("Tap (T): %1").arg(QString::fromStdString(mc->name)));
        }
    }
}

void TimelineWidget::PaintRuler(QPainter& p)
{
    QRect r(headerW, 0, width() - headerW, RulerH());
    p.fillRect(r, QColor(28, 28, 30));
    p.save();
    p.setClipRect(r);

    /* selection range */
    if(selEndMs > selStartMs)
    {
        p.fillRect(QRect(MsToX(selStartMs), 0, MsToX(selEndMs) - MsToX(selStartMs), RulerH()), QColor(70, 110, 180, 120));
    }

    static const double steps[] = {10, 20, 50, 100, 200, 250, 500, 1000, 2000, 5000, 10000, 15000, 30000, 60000, 120000, 300000};
    double major = 1000;
    for(double s : steps)
    {
        if(s * pxPerMs >= 80) { major = s; break; }
        major = s;
    }
    double minor = major / 5;
    double start = std::floor(scrollMs / minor) * minor;
    double end = XToMs(width());
    QFont f = p.font();
    f.setPointSize(7);
    p.setFont(f);
    for(double t = start; t <= end; t += minor)
    {
        int x = MsToX(t);
        bool isMajor = std::fmod(std::round(t), major) < 0.5;
        p.setPen(QColor(150, 150, 150));
        p.drawLine(x, RulerH() - (isMajor ? 10 : 4), x, RulerH());
        if(isMajor)
        {
            p.setPen(QColor(210, 210, 210));
            p.drawText(x + 2, 11, FormatTime(t, major < 1000));
        }
    }
    /* reference markers: a flag with its name */
    if(seq)
    {
        QFontMetrics fm(p.font());
        for(int i = 0; i < (int)seq->markers.size(); i++)
        {
            const Seq::Marker& m = seq->markers[i];
            int x = MsToX(m.ms);
            if(x < headerW - 200 || x > width() + 4) continue;
            QColor c = ToQ(m.color);
            QString label = QString::fromStdString(m.name);
            int w = std::max(10, fm.horizontalAdvance(label) + 8);
            QRect flag(x, 1, w, 13);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRect(flag);
            p.setPen(QPen(c, i == selectedMarker ? 2 : 1));
            p.drawLine(x, 0, x, RulerH());
            if(i == selectedMarker)
            {
                p.setPen(QPen(Qt::white, 1));
                p.setBrush(Qt::NoBrush);
                p.drawRect(flag.adjusted(0, 0, -1, -1));
            }
            p.setPen(c.lightness() > 140 ? QColor(20, 20, 20) : QColor(240, 240, 240));
            p.drawText(flag.adjusted(4, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, label);
        }
    }

    /* cursor */
    int cx = MsToX(cursorMs);
    QPolygon tri;
    tri << QPoint(cx - 5, RulerH() - 8) << QPoint(cx + 5, RulerH() - 8) << QPoint(cx, RulerH());
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(80, 200, 255));
    p.drawPolygon(tri);
    p.restore();
}

void TimelineWidget::PaintWave(QPainter& p)
{
    int h = WaveH();
    if(h == 0) return;
    QRect r(headerW, RulerH(), width() - headerW, h);
    p.fillRect(r, QColor(18, 22, 26));
    p.fillRect(QRect(0, RulerH(), headerW, h), QColor(30, 30, 32));
    p.setPen(QColor(180, 180, 180));
    p.drawText(QRect(6, RulerH(), headerW - 8, h), Qt::AlignVCenter | Qt::AlignLeft, "Audio");
    Seq::AudioPtr a = engine->player().Audio();
    if(!a || a->peakMax.empty()) return;
    p.save();
    p.setClipRect(r);
    PaintBeatLines(p, r, true);

    int mid = r.center().y();
    p.setPen(QColor(45, 60, 52));
    p.drawLine(r.left(), mid, r.right(), mid);

    /* scale to the loudest sample so quiet tracks fill the band */
    double half = h / 2.0 - 2;
    double gain = half / std::max(0.05f, a->peakAbs > 0 ? a->peakAbs : 1.0f);
    double blockMs = Seq::AudioData::PeakBlock * 1000.0 / a->sampleRate;
    double sampleMs = 1000.0 / a->sampleRate;
    bool fine = !a->mono.empty() && (1.0 / pxPerMs) < blockMs * 2;     /* under two blocks per pixel */
    const QColor peakCol(50, 140, 95), rmsCol(110, 230, 160);
    for(int x = r.left(); x < r.right(); x++)
    {
        double t0 = XToMs(x), t1 = XToMs(x + 1);
        if(t1 < 0) continue;
        float mn = 0, mx = 0, rms = 0;
        if(fine)
        {
            size_t s0 = (size_t)std::max(0.0, t0 / sampleMs);
            size_t s1 = (size_t)std::max(0.0, t1 / sampleMs);
            if(s0 >= a->mono.size()) break;
            s1 = std::min(std::max(s1, s0 + 1), a->mono.size());
            double sq = 0;
            mn = mx = a->mono[s0];
            for(size_t s = s0; s < s1; s++)
            {
                float v = a->mono[s];
                mn = std::min(mn, v);
                mx = std::max(mx, v);
                sq += (double)v * v;
            }
            rms = (float)std::sqrt(sq / (double)(s1 - s0));
        }
        else
        {
            size_t b0 = (size_t)std::max(0.0, t0 / blockMs);
            size_t b1 = (size_t)std::max(0.0, t1 / blockMs);
            if(b0 >= a->peakMax.size()) break;
            b1 = std::min(std::max(b1, b0 + 1), a->peakMax.size());
            double sq = 0;
            for(size_t b = b0; b < b1; b++)
            {
                mn = std::min(mn, a->peakMin[b]);
                mx = std::max(mx, a->peakMax[b]);
                if(b < a->peakRms.size()) sq += (double)a->peakRms[b] * a->peakRms[b];
            }
            rms = (float)std::sqrt(sq / (double)(b1 - b0));
        }
        int yTop = mid - (int)std::lround(mx * gain);
        int yBot = mid - (int)std::lround(mn * gain);
        p.setPen(peakCol);
        p.drawLine(x, yTop, x, std::max(yTop, yBot));
        int rh = (int)std::lround(std::min((double)rms, (double)std::max(std::fabs(mn), std::fabs(mx))) * gain);
        if(rh > 0)
        {
            p.setPen(rmsCol);
            p.drawLine(x, mid - rh, x, mid + rh);
        }
    }
    p.restore();
}

void TimelineWidget::ForGridLines(double t0, double t1, const std::function<void(double, int, long long)>& fn) const
{
    if(!seq || !seq->grid.Active()) return;
    const Seq::TempoGrid& g = seq->grid;
    const long long perBeat = std::max(1, g.subdivisions);
    const long long perBar  = perBeat * std::max(1, g.beatsPerBar);
    const double subMs = g.BeatMs() / perBeat;
    const double minPx = 5;
    long long stride = 1;
    if(subMs * pxPerMs < minPx) stride = perBeat;
    if(subMs * stride * pxPerMs < minPx) stride = perBar;
    while(subMs * stride * pxPerMs < minPx) stride *= 2;            /* every few bars */
    long long k0 = (long long)std::floor((t0 - g.offsetMs) / subMs);
    long long k1 = (long long)std::ceil((t1 - g.offsetMs) / subMs);
    k0 -= ((k0 % stride) + stride) % stride;
    for(long long k = k0; k <= k1; k += stride)
    {
        double ms = g.offsetMs + k * subMs;
        if(ms < 0) continue;
        long long inBar = ((k % perBar) + perBar) % perBar;
        int level = inBar == 0 ? 0 : (k % perBeat == 0 ? 1 : 2);
        long long bar = (k - inBar) / perBar;
        fn(ms, level, bar);
    }
}

void TimelineWidget::PaintBeatLines(QPainter& p, const QRect& r, bool labels)
{
    if(!seq || !seq->grid.Active()) return;
    QFont f = p.font();
    f.setPointSize(7);
    p.setFont(f);
    double barPx = seq->grid.BeatMs() * std::max(1, seq->grid.beatsPerBar) * pxPerMs;
    ForGridLines(XToMs(r.left()), XToMs(r.right()), [&](double ms, int level, long long bar)
    {
        int x = MsToX(ms);
        static const QColor cols[3] = { QColor(255, 200, 90, 120), QColor(255, 255, 255, 55), QColor(255, 255, 255, 22) };
        p.setPen(cols[level]);
        p.drawLine(x, r.top(), x, r.bottom());
        if(labels && level == 0 && barPx >= 28)
        {
            p.setPen(QColor(255, 200, 90, 170));
            p.drawText(x + 3, r.top() + 10, QString::number(bar + 1));
        }
    });
}

void TimelineWidget::PaintMarkBars(QPainter& p)
{
    auto bars = BarCollections();
    int y0 = RulerH() + WaveH();
    QFont f = p.font();
    f.setPointSize(7);
    p.setFont(f);
    for(size_t b = 0; b < bars.size(); b++)
    {
        const Seq::MarkCollection* mc = bars[b];
        QRect band(headerW, y0 + (int)b * 18, width() - headerW, 18);
        p.fillRect(band, QColor(24, 24, 26));
        QRect lab(0, band.top(), headerW, 18);
        p.fillRect(lab, mc->id == activeMarks ? QColor(55, 55, 70) : QColor(30, 30, 32));
        p.setPen(ToQ(mc->color));
        p.drawText(lab.adjusted(6, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QString::fromStdString(mc->name) + (mc->locked ? " (locked)" : ""));
        p.save();
        p.setClipRect(band);
        for(size_t i = 0; i < mc->marks.size(); i++)
        {
            const Seq::Mark& m = mc->marks[i];
            int x0 = MsToX(m.startMs);
            int x1 = MsToX(m.startMs + m.durationMs);
            if(x1 < band.left() && x0 < band.left()) continue;
            if(x0 > band.right()) break;
            bool sel = selectedMarks.count({mc->id, (int)i}) != 0;
            QColor c = ToQ(mc->color);
            if(m.durationMs > 0)
            {
                QRect mr(x0, band.top() + 2, std::max(2, x1 - x0), 14);
                p.fillRect(mr, QColor(c.red(), c.green(), c.blue(), sel ? 200 : 110));
                p.setPen(sel ? Qt::white : c);
                p.drawRect(mr.adjusted(0, 0, -1, -1));
                if(!m.text.empty())
                {
                    p.setPen(Qt::black);
                    p.drawText(mr.adjusted(2, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, QString::fromStdString(m.text));
                }
            }
            else
            {
                p.setPen(QPen(sel ? Qt::white : c, 2));
                p.drawLine(x0, band.top() + 2, x0, band.bottom() - 2);
                if(!m.text.empty())
                {
                    p.setPen(c);
                    p.drawText(x0 + 3, band.bottom() - 4, QString::fromStdString(m.text));
                }
            }
        }
        p.restore();
    }
}

void TimelineWidget::PaintHeader(QPainter& p)
{
    QRect hr = HeaderRect();
    p.save();
    p.setClipRect(hr);
    p.fillRect(hr, QColor(34, 34, 36));
    for(size_t i = 0; i < rows.size(); i++)
    {
        const Row& r = rows[i];
        int y = TopH() + r.y - scrollY;
        if(y + r.height < hr.top() || y > hr.bottom()) continue;
        QRect rr(0, y, headerW, r.height);
        if(r.id == selectedRow) p.fillRect(rr, QColor(60, 80, 110));
        p.setPen(QColor(55, 55, 58));
        p.drawLine(0, y + r.height - 1, headerW, y + r.height - 1);
        int x = 4 + r.depth * 14;
        if(r.hasChildren)
        {
            p.setPen(QColor(190, 190, 190));
            p.setBrush(QColor(190, 190, 190));
            QPolygon tri;
            int cy = y + std::min(r.laneH, 24) / 2;
            if(r.expanded) tri << QPoint(x, cy - 3) << QPoint(x + 8, cy - 3) << QPoint(x + 4, cy + 3);
            else tri << QPoint(x + 2, cy - 4) << QPoint(x + 2, cy + 4) << QPoint(x + 8, cy);
            p.drawPolygon(tri);
        }
        p.setPen(r.id == OrphanRow ? QColor(255, 120, 120) : QColor(225, 225, 225));
        p.drawText(QRect(x + 12, y, headerW - x - 14, std::min(r.laneH, 24)), Qt::AlignVCenter | Qt::AlignLeft,
                   p.fontMetrics().elidedText(r.name, Qt::ElideRight, headerW - x - 16));
    }
    p.setPen(QColor(70, 70, 75));
    p.drawLine(headerW - 1, hr.top(), headerW - 1, hr.bottom());
    p.restore();
}

void TimelineWidget::PaintGrid(QPainter& p)
{
    QRect g = GridRect();
    p.save();
    p.setClipRect(g);
    p.fillRect(g, QColor(44, 44, 47));

    /* rows */
    for(size_t i = 0; i < rows.size(); i++)
    {
        const Row& r = rows[i];
        int y = TopH() + r.y - scrollY;
        if(y + r.height < g.top() || y > g.bottom()) continue;
        if(i % 2) p.fillRect(QRect(g.left(), y, g.width(), r.height), QColor(48, 48, 51));
        if(r.id == selectedRow) p.fillRect(QRect(g.left(), y, g.width(), r.height), QColor(55, 65, 85));
        p.setPen(QColor(58, 58, 62));
        p.drawLine(g.left(), y + r.height - 1, g.right(), y + r.height - 1);
    }

    /* sequence end */
    if(seq)
    {
        int ex = MsToX(seq->lengthMs);
        if(ex < g.right()) p.fillRect(QRect(ex, g.top(), g.right() - ex + 1, g.height()), QColor(25, 25, 27));
    }

    /* time selection */
    if(selEndMs > selStartMs)
    {
        p.fillRect(QRect(MsToX(selStartMs), g.top(), MsToX(selEndMs) - MsToX(selStartMs), g.height()), QColor(70, 110, 180, 40));
    }

    /* beat grid */
    PaintBeatLines(p, g, false);

    /* mark grid lines */
    if(seq)
    {
        for(const auto& mc : seq->markCollections)
        {
            if(!mc.visible || !mc.showGrid) continue;
            QColor c = ToQ(mc.color);
            c.setAlpha(110);
            p.setPen(QPen(c, mc.lineWidth));
            for(const auto& m : mc.marks)
            {
                int x = MsToX(m.startMs);
                if(x < g.left()) continue;
                if(x > g.right()) break;
                p.drawLine(x, g.top(), x, g.bottom());
            }
        }
    }

    /* effects */
    for(size_t ri = 0; ri < rows.size(); ri++)
    {
        const Row& r = rows[ri];
        int y = TopH() + r.y - scrollY;
        if(y + r.height < g.top() || y > g.bottom()) continue;
        for(size_t li = 0; li < r.lanes.size(); li++)
        {
            for(const auto& e : r.lanes[li].effects)
            {
                QRect rc = EffectRect(e, (int)ri, (int)li);
                if(rc.right() < g.left() || rc.left() > g.right()) continue;
                PaintEffect(p, e, rc);
            }
        }
    }

    /* draw preview */
    if(drag == Drag::Draw && !drawRect.isNull())
    {
        p.setPen(QPen(QColor(255, 255, 255), 1, Qt::DashLine));
        p.setBrush(QColor(255, 255, 255, 40));
        p.drawRect(drawRect);
    }

    /* rubber band */
    if(drag == Drag::Rubber)
    {
        p.setPen(QPen(QColor(120, 180, 255), 1, Qt::DashLine));
        p.setBrush(QColor(120, 180, 255, 40));
        p.drawRect(rubber.normalized());
    }

    /* snap line */
    if(snapLineMs >= 0 && (drag == Drag::Move || drag == Drag::ResizeL || drag == Drag::ResizeR || drag == Drag::Draw))
    {
        p.setPen(QPen(QColor(255, 255, 0), 1, Qt::DotLine));
        int x = MsToX(snapLineMs);
        p.drawLine(x, g.top(), x, g.bottom());
    }

    /* reference markers */
    for(int i = 0; i < (int)seq->markers.size(); i++)
    {
        QColor c = ToQ(seq->markers[i].color);
        c.setAlpha(i == selectedMarker ? 230 : 150);
        p.setPen(QPen(c, 1, Qt::DashLine));
        int mx = MsToX(seq->markers[i].ms);
        p.drawLine(mx, g.top(), mx, g.bottom());
    }

    /* cursor and playhead */
    p.setPen(QPen(QColor(80, 200, 255), 1));
    int cx = MsToX(cursorMs);
    p.drawLine(cx, g.top(), cx, g.bottom());
    if(playing && playheadMs >= 0)
    {
        p.setPen(QPen(QColor(255, 60, 60), 2));
        int px = MsToX(playheadMs);
        p.drawLine(px, 0, px, g.bottom());
    }
    p.restore();

    /* playhead across the top bars */
    if(playing && playheadMs >= 0)
    {
        p.save();
        p.setClipRect(QRect(headerW, 0, width() - headerW, TopH()));
        p.setPen(QPen(QColor(255, 60, 60), 2));
        int px = MsToX(playheadMs);
        p.drawLine(px, 0, px, TopH());
        p.restore();
    }
}

const QImage* TimelineWidget::Thumbnail(const Seq::EffectPtr& e, int w, int h) const
{
    Seq::FramesPtr fr;
    uint64_t rev;
    {
        std::lock_guard<std::mutex> lk(e->cacheMutex);
        fr = e->frames;
        rev = e->renderedRevision;
        if(e->renderedRevision != e->revision) rev = 0;
    }
    if(!fr || fr->frames == 0 || fr->leaves.empty() || rev == 0) return nullptr;
    w = std::clamp(w, 1, 2048);
    h = std::clamp(h, 1, 64);
    Thumb& t = thumbs[e.get()];
    if(t.rev == rev && t.w == w && t.h == h && !t.img.isNull()) return &t.img;
    int rowsN = std::min<int>(h, (int)fr->leaves.size());
    QImage img(w, rowsN, QImage::Format_RGB32);
    size_t cols = fr->leaves.size();
    for(int x = 0; x < w; x++)
    {
        int f = std::min(fr->frames - 1, (int)((double)x / w * fr->frames));
        for(int y = 0; y < rowsN; y++)
        {
            size_t c0 = (size_t)y * cols / rowsN;
            size_t c1 = std::max(c0 + 1, (size_t)(y + 1) * cols / rowsN);
            int r = 0, g = 0, b = 0;
            for(size_t c = c0; c < c1; c++)
            {
                const Seq::Color& px = fr->px[(size_t)f * cols + c];
                r = std::max<int>(r, px.r);
                g = std::max<int>(g, px.g);
                b = std::max<int>(b, px.b);
            }
            img.setPixel(x, y, qRgb(r, g, b));
        }
    }
    t.rev = rev;
    t.w = w;
    t.h = h;
    t.img = img;
    return &t.img;
}

void TimelineWidget::PaintEffect(QPainter& p, const Seq::EffectPtr& e, const QRect& r)
{
    const Seq::EffectTypeInfo* info = Seq::EffectRegistry::Find(e->typeId);
    QColor base = info ? ToQ(info->uiColor) : QColor(150, 150, 150);
    bool sel = selected.count(e->id) != 0;
    bool stale;
    {
        std::lock_guard<std::mutex> lk(e->cacheMutex);
        stale = e->renderedRevision != e->revision;
    }

    const QImage* thumb = (showThumbnails && !stale) ? Thumbnail(e, std::max(1, std::min(r.width(), 2048)), r.height()) : nullptr;
    if(thumb)
    {
        p.drawImage(r, *thumb);
    }
    else
    {
        p.fillRect(r, base.darker(stale ? 260 : 180));
    }
    p.setPen(QPen(sel ? QColor(255, 255, 255) : base, sel ? 2 : 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r.adjusted(0, 0, -1, -1));

    if(r.width() > 24)
    {
        QString name = info ? QString::fromStdString(info->name) : QString::fromStdString(e->typeId);
        if(e->reverse) name = QString::fromUtf8("\u25C0 ") + name;     /* plays backwards */
        if(e->invert)  name = QString::fromUtf8("\u21C4 ") + name;     /* mirrored */
        if(seq && seq->layers.size() > 1)
        {
            const Seq::Layer* l = seq->FindLayer(e->layerId);
            if(l && !l->isDefault) name += QString(" [%1]").arg(QString::fromStdString(l->name));
        }
        if(stale) name += " (rendering)";
        QRect tr = r.adjusted(4, 0, -2, 0);
        QFont f = p.font();
        f.setPointSize(8);
        p.setFont(f);
        p.setPen(QColor(0, 0, 0, 160));
        p.drawText(tr.translated(1, 1), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(name, Qt::ElideRight, tr.width()));
        p.setPen(QColor(255, 255, 255));
        p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(name, Qt::ElideRight, tr.width()));
    }
}

/*---------------------------------------------------------*\
| Mouse                                                     |
\*---------------------------------------------------------*/
void TimelineWidget::mousePressEvent(QMouseEvent* ev)
{
    setFocus();
    QPoint pos = ev->pos();
    pressPos = pos;
    pressMs = XToMs(pos.x());
    dragMoved = false;
    snapLineMs = -1;
    if(!seq) return;

    if(ev->button() == Qt::RightButton) return;   /* context menu handles it */

    /* header splitter */
    if(std::abs(pos.x() - headerW) <= 3 && pos.y() > TopH())
    {
        drag = Drag::HeaderSplit;
        return;
    }

    /* row bottom edge in the header: resize that row (Shift: every row) */
    int edgeRow = RowEdgeAt(pos);
    if(edgeRow >= 0)
    {
        drag = Drag::RowResize;
        resizeRow = edgeRow;
        resizeStartLaneH = rows[edgeRow].laneH;
        return;
    }

    /* ruler */
    if(pos.y() < RulerH() && pos.x() >= headerW)
    {
        int mk = HitMarker(pos);
        if(mk >= 0)
        {
            /* a marker never moves the cursor, unless Ctrl+click asks to play from it */
            selectedMarker = mk;
            if(ev->modifiers() & Qt::ControlModifier)
            {
                SetCursorMs(seq->markers[mk].ms, false);
            }
            else
            {
                drag = Drag::MarkerMove;
                markerDrag = mk;
                markersBefore = MarkersJson(*seq);
            }
            update();
            return;
        }
        selectedMarker = -1;
        if(ev->modifiers() & Qt::ShiftModifier)
        {
            drag = Drag::TimeSelect;
            selStartMs = selEndMs = std::max(0.0, pressMs);
        }
        else
        {
            drag = Drag::Cursor;
            SetCursorMs(std::max(0.0, pressMs), false);
        }
        update();
        return;
    }

    /* waveform: click places the cursor, drag selects a time range (Shift: scrub the cursor) */
    if(pos.y() >= RulerH() && pos.y() < RulerH() + WaveH() && pos.x() >= headerW)
    {
        pressMs = Snap(std::max(0.0, pressMs), {});
        SetCursorMs(pressMs, false);
        if(ev->modifiers() & Qt::ShiftModifier)
        {
            drag = Drag::Cursor;
        }
        else
        {
            drag = Drag::TimeSelect;
            selStartMs = selEndMs = pressMs;
        }
        update();
        return;
    }

    /* mark bars */
    std::string coll;
    int mi = -1, edge = 0;
    if(pos.y() < TopH() && HitMark(pos, coll, mi, edge))
    {
        activeMarks = coll;
        if(pos.x() < headerW)
        {
            update();
            return;
        }
        if(mi >= 0)
        {
            std::pair<std::string,int> key{coll, mi};
            if(ev->modifiers() & Qt::ControlModifier)
            {
                if(selectedMarks.count(key)) selectedMarks.erase(key);
                else selectedMarks.insert(key);
            }
            else if(!selectedMarks.count(key))
            {
                selectedMarks = {key};
            }
            const Seq::MarkCollection* mc = seq->FindMarks(coll);
            if(mc && !mc->locked)
            {
                drag = edge ? Drag::MarkResize : Drag::MarkMove;
                marksBefore = MarksJson(*seq);
                origMarks.clear();
                for(const auto& sm : selectedMarks)
                {
                    const Seq::MarkCollection* c = seq->FindMarks(sm.first);
                    if(c && sm.second < (int)c->marks.size()) origMarks.push_back({sm.first, c->marks[sm.second]});
                }
            }
        }
        else
        {
            selectedMarks.clear();
            SetCursorMs(std::max(0.0, pressMs), false);
        }
        update();
        return;
    }

    /* header rows */
    if(pos.x() < headerW)
    {
        int ri = RowAtY(pos.y());
        if(ri >= 0)
        {
            Row& r = rows[ri];
            int x = 4 + r.depth * 14;
            if(r.hasChildren && pos.x() >= x - 2 && pos.x() <= x + 12)
            {
                seq->rows[r.id].expanded = !r.expanded;
                RefreshRows();
            }
            selectedRow = r.id;
            emit RowSelected(QString::fromStdString(selectedRow));
            update();
        }
        return;
    }

    /* grid */
    Hit h = HitTest(pos);
    if(h.row >= 0)
    {
        selectedRow = rows[h.row].id;
        emit RowSelected(QString::fromStdString(selectedRow));
    }

    if(h.effect)
    {
        const std::string id = h.effect->id;
        if((ev->modifiers() & Qt::ControlModifier) && h.edge != 0 && selected.count(id) && selected.size() > 1)
        {
            /* stretch or squash the whole selected pattern: spacing and lengths together */
            pressEffect = id;
            drag = h.edge < 0 ? Drag::ScaleL : Drag::ScaleR;
            orig.clear();
            for(const auto& e : SelectedEffects()) orig[e->id] = {e->startMs, e->durationMs, e->target};
            dragBefore = SnapshotSelected();
            update();
            return;
        }
        if(ev->modifiers() & Qt::ControlModifier)
        {
            if(selected.count(id)) selected.erase(id);
            else selected.insert(id);
            emit SelectionChanged();
            update();
            return;
        }
        if(!selected.count(id))
        {
            if(!(ev->modifiers() & Qt::ShiftModifier)) selected.clear();
            selected.insert(id);
            emit SelectionChanged();
        }
        pressEffect = id;
        drag = h.edge < 0 ? Drag::ResizeL : (h.edge > 0 ? Drag::ResizeR : Drag::Move);
        orig.clear();
        for(const auto& e : SelectedEffects()) orig[e->id] = {e->startMs, e->durationMs, e->target};
        dragBefore = SnapshotSelected();
        update();
        return;
    }

    /* empty grid */
    if(drawMode && !armedType.empty() && h.row >= 0)
    {
        drag = Drag::Draw;
        drawRow = rows[h.row].id;
        drawRowIndex = h.row;
        drawRect = QRect();
        return;
    }
    if(!(ev->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)))
    {
        selected.clear();
        emit SelectionChanged();
    }
    selectedMarks.clear();
    drag = Drag::Rubber;
    rubber = QRect(pos, pos);
    rubberMs = XToMs(pos.x());
    rubberContentY = pos.y() - TopH() + scrollY;
    SetCursorMs(std::max(0.0, pressMs), false);
    update();
}

void TimelineWidget::mouseMoveEvent(QMouseEvent* ev)
{
    QPoint pos = ev->pos();
    if(drag == Drag::None)
    {
        Hit h = HitTest(pos);
        std::string coll;
        int mi = -1, edge = 0;
        if(std::abs(pos.x() - headerW) <= 3 && pos.y() > TopH()) setCursor(Qt::SplitHCursor);
        else if(RowEdgeAt(pos) >= 0) setCursor(Qt::SplitVCursor);
        else if(h.effect && h.edge != 0) setCursor(Qt::SizeHorCursor);
        else if(pos.y() < TopH() && HitMark(pos, coll, mi, edge) && mi >= 0) setCursor(edge ? Qt::SizeHorCursor : Qt::OpenHandCursor);
        else if(h.effect) setCursor(Qt::SizeAllCursor);
        else if(drawMode && !armedType.empty() && pos.x() > headerW && pos.y() > TopH()) setCursor(Qt::CrossCursor);
        else unsetCursor();
        if(h.effect)
        {
            const Seq::EffectTypeInfo* info = Seq::EffectRegistry::Find(h.effect->typeId);
            setToolTip(QString("%1\nStart %2  Duration %3")
                           .arg(info ? QString::fromStdString(info->name) : QString())
                           .arg(FormatTime(h.effect->startMs)).arg(FormatTime(h.effect->durationMs)));
        }
        else
        {
            setToolTip(QString());
        }
        return;
    }
    if(!seq) return;
    if((pos - pressPos).manhattanLength() > 2) dragMoved = true;
    lastDragPos = pos;
    lastDragMods = ev->modifiers();
    if(drag != Drag::HeaderSplit && drag != Drag::RowResize && !GridRect().contains(pos) && !autoScroll->isActive())
        autoScroll->start();
    double ms = XToMs(pos.x());

    switch(drag)
    {
        case Drag::RowResize:
        {
            if(resizeRow < 0 || resizeRow >= (int)rows.size()) break;
            int lanes = std::max<int>(1, (int)rows[resizeRow].lanes.size());
            int h = std::clamp(resizeStartLaneH + (pos.y() - pressPos.y()) / lanes, 12, 300);
            if(ev->modifiers() & Qt::ShiftModifier)
            {
                defaultLaneH = h;
                for(auto& kv : seq->rows) kv.second.height = 0;
            }
            else
            {
                seq->rows[rows[resizeRow].id].height = h;
            }
            LayoutRows();
            UpdateScrollBars();
            update();
            break;
        }

        case Drag::HeaderSplit:
            headerW = std::clamp(pos.x(), 120, width() / 2);
            resizeEvent(nullptr);
            update();
            break;

        case Drag::Cursor:
            SetCursorMs(std::max(0.0, ms), false);
            break;

        case Drag::MarkerMove:
            if(markerDrag >= 0 && markerDrag < (int)seq->markers.size())
            {
                seq->markers[markerDrag].ms = Snap(std::max(0.0, ms), {});
                QToolTip::showText(ev->globalPosition().toPoint(),
                                   QString("%1  %2").arg(QString::fromStdString(seq->markers[markerDrag].name))
                                                    .arg(FormatTime(seq->markers[markerDrag].ms)), this);
                update();
            }
            break;

        case Drag::TimeSelect:
            ms = Snap(ms, {});
            selStartMs = std::max(0.0, std::min(pressMs, ms));
            selEndMs = std::max(0.0, std::max(pressMs, ms));
            update();
            break;

        case Drag::Move:
        {
            if(!dragMoved) break;
            auto po = orig.find(pressEffect);
            if(po == orig.end()) break;
            double delta = ms - pressMs;
            std::set<std::string> excl;
            for(const auto& o : orig) excl.insert(o.first);
            double newStart = Snap(std::max(0.0, po->second.start + delta), excl);
            /* also snap the trailing edge when that is closer */
            double snapStart = newStart;
            double endCand = Snap(po->second.start + delta + po->second.dur, excl);
            if(snapLineMs >= 0 && std::fabs(endCand - (po->second.start + delta + po->second.dur)) > 0 &&
               std::fabs(snapStart - (po->second.start + delta)) == 0)
            {
                newStart = endCand - po->second.dur;
            }
            else
            {
                Snap(newStart, excl);
            }
            delta = newStart - po->second.start;
            double minStart = 1e18;
            for(const auto& o : orig) minStart = std::min(minStart, o.second.start);
            if(minStart + delta < 0) delta = -minStart;

            /* vertical: move by visible-row offset */
            int fromRow = RowAtY(pressPos.y());
            int toRow = RowAtY(pos.y());
            int rowDelta = (fromRow >= 0 && toRow >= 0 && !(ev->modifiers() & Qt::ShiftModifier)) ? toRow - fromRow : 0;

            for(const auto& e : SelectedEffects())
            {
                auto o = orig.find(e->id);
                if(o == orig.end()) continue;
                e->startMs = o->second.start + delta;
                Seq::NodeId target = o->second.target;
                if(rowDelta != 0)
                {
                    int from = NearestRowOf(o->second.target, fromRow);
                    if(from >= 0)
                    {
                        int nr = std::clamp(from + rowDelta, 0, (int)rows.size() - 1);
                        if(rows[nr].id != OrphanRow) target = rows[nr].id;
                    }
                }
                e->target = target;
            }
            LayoutRows();
            update();
            break;
        }

        case Drag::ScaleL:
        case Drag::ScaleR:
        {
            if(!dragMoved) break;
            auto po = orig.find(pressEffect);
            if(po == orig.end()) break;
            std::set<std::string> excl;
            for(const auto& o : orig) excl.insert(o.first);
            double first = 1e18, last = 0;
            for(const auto& o : orig)
            {
                first = std::min(first, o.second.start);
                last = std::max(last, o.second.start + o.second.dur);
            }
            /* the far end of the pattern stays put; the grabbed edge follows the mouse */
            double anchor = drag == Drag::ScaleR ? first : last;
            double grabbed = drag == Drag::ScaleR ? po->second.start + po->second.dur : po->second.start;
            double edge = Snap(std::max(0.0, ms), excl);
            if(std::fabs(grabbed - anchor) < 1) break;
            double f = (edge - anchor) / (grabbed - anchor);
            f = std::clamp(f, 0.02, 50.0);
            double minDur = seq->frameMs;
            for(const auto& e : SelectedEffects())
            {
                auto o = orig.find(e->id);
                if(o == orig.end()) continue;
                e->startMs = std::max(0.0, anchor + (o->second.start - anchor) * f);
                e->durationMs = std::max(minDur, o->second.dur * f);
            }
            QToolTip::showText(mapToGlobal(pos + QPoint(14, 14)), QString("%1%  (%2 long)")
                                   .arg(f * 100, 0, 'f', 1).arg(FormatTime((last - first) * f)), this);
            LayoutRows();
            update();
            break;
        }

        case Drag::ResizeL:
        case Drag::ResizeR:
        {
            if(!dragMoved) break;
            auto po = orig.find(pressEffect);
            if(po == orig.end()) break;
            std::set<std::string> excl;
            for(const auto& o : orig) excl.insert(o.first);
            double minDur = seq->frameMs;
            if(drag == Drag::ResizeL)
            {
                double newStart = Snap(std::max(0.0, ms), excl);
                double delta = newStart - po->second.start;
                for(const auto& e : SelectedEffects())
                {
                    auto o = orig.find(e->id);
                    if(o == orig.end()) continue;
                    double ns = std::max(0.0, o->second.start + delta);
                    double end = o->second.start + o->second.dur;
                    if(end - ns < minDur) ns = end - minDur;
                    e->startMs = ns;
                    e->durationMs = end - ns;
                }
            }
            else
            {
                double newEnd = Snap(ms, excl);
                double delta = newEnd - (po->second.start + po->second.dur);
                for(const auto& e : SelectedEffects())
                {
                    auto o = orig.find(e->id);
                    if(o == orig.end()) continue;
                    e->durationMs = std::max(minDur, o->second.dur + delta);
                }
            }
            LayoutRows();
            update();
            break;
        }

        case Drag::Rubber:
        {
            rubber = QRect(QPoint(MsToX(rubberMs), TopH() + rubberContentY - scrollY), pos);
            QRect rn = rubber.normalized();
            std::set<std::string> sel;
            if(ev->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) sel = selected;
            for(size_t ri = 0; ri < rows.size(); ri++)
            {
                for(size_t li = 0; li < rows[ri].lanes.size(); li++)
                {
                    for(const auto& e : rows[ri].lanes[li].effects)
                    {
                        if(EffectRect(e, (int)ri, (int)li).intersects(rn)) sel.insert(e->id);
                    }
                }
            }
            if(sel != selected)
            {
                selected = sel;
                emit SelectionChanged();
            }
            update();
            break;
        }

        case Drag::Draw:
        {
            int ri = (drawRowIndex >= 0 && drawRowIndex < (int)rows.size() && rows[drawRowIndex].id == drawRow) ? drawRowIndex : NearestRowOf(drawRow, 0);
            if(ri < 0) break;
            double a = Snap(std::max(0.0, std::min(pressMs, ms)), {});
            double b = Snap(std::max(0.0, std::max(pressMs, ms)), {});
            int y = TopH() + rows[ri].y - scrollY;
            drawRect = QRect(MsToX(a), y + 1, std::max(2, MsToX(b) - MsToX(a)), rows[ri].laneH - 2);
            update();
            break;
        }

        case Drag::MarkMove:
        case Drag::MarkResize:
        {
            if(!dragMoved || origMarks.empty()) break;
            double delta = ms - pressMs;
            /* snap the first selected mark */
            double first = origMarks.front().second.startMs + (drag == Drag::MarkResize ? origMarks.front().second.durationMs : 0);
            double snapped = Snap(first + delta, {});
            delta = snapped - first;
            for(size_t k = 0; k < origMarks.size(); k++)
            {
                Seq::MarkCollection* mc = seq->FindMarks(origMarks[k].first);
                if(!mc) continue;
                /* find the mark again by index in the selection order */
                auto it = selectedMarks.begin();
                std::advance(it, std::min(k, selectedMarks.size() - 1));
                int idx = it->second;
                if(idx < 0 || idx >= (int)mc->marks.size()) continue;
                if(drag == Drag::MarkMove) mc->marks[idx].startMs = std::max(0.0, origMarks[k].second.startMs + delta);
                else mc->marks[idx].durationMs = std::max(0.0, origMarks[k].second.durationMs + delta);
            }
            update();
            break;
        }

        default:
            break;
    }
}

void TimelineWidget::mouseReleaseEvent(QMouseEvent* ev)
{
    autoScroll->stop();
    Drag d = drag;
    drag = Drag::None;
    snapLineMs = -1;
    if(!seq)
    {
        update();
        return;
    }

    if(d == Drag::RowResize)
    {
        Seq::Settings::Get().ui["laneHeight"] = defaultLaneH;
        Seq::Settings::Get().Save();
        seq->modified = true;           /* row heights are saved with the sequence */
        resizeRow = -1;
        update();
        return;
    }

    if(d == Drag::MarkerMove)
    {
        markerDrag = -1;
        QToolTip::hideText();
        SortMarkers();
        if(dragMoved && onMarkersEdited) onMarkersEdited("Move marker", markersBefore);
        update();
        return;
    }

    switch(d)
    {
        case Drag::Move:
        case Drag::ScaleL:
        case Drag::ScaleR:
        case Drag::ResizeL:
        case Drag::ResizeR:
            if(dragMoved && onEffectsEdited)
            {
                onEffectsEdited(d == Drag::Move ? "Move effects" : (d == Drag::ScaleL || d == Drag::ScaleR) ? "Scale timing" : "Resize effects", dragBefore);
            }
            else if(!dragMoved && !(ev->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)))
            {
                /* plain click on a selected effect selects just it */
                selected = {pressEffect};
                emit SelectionChanged();
            }
            break;

        case Drag::Draw:
            if(!drawRect.isNull() && onCreateEffect)
            {
                double a = XToMs(drawRect.left());
                double b = XToMs(drawRect.right());
                if(b - a < seq->frameMs) b = a + defaultEffectMs;
                Seq::EffectPtr e = onCreateEffect(armedType, drawRow, a, b - a);
                if(e) selected = {e->id};
                emit SelectionChanged();
            }
            drawRect = QRect();
            break;

        case Drag::MarkMove:
        case Drag::MarkResize:
            if(dragMoved)
            {
                for(auto& mc : seq->markCollections) mc.Sort();
                selectedMarks.clear();
                if(onMarksEdited) onMarksEdited("Edit marks", marksBefore);
            }
            break;

        case Drag::TimeSelect:
            if(selEndMs - selStartMs < 5)
            {
                selStartMs = selEndMs = 0;
            }
            break;

        default:
            break;
    }
    LayoutRows();
    UpdateScrollBars();
    update();
}

void TimelineWidget::mouseDoubleClickEvent(QMouseEvent* ev)
{
    if(!seq) return;
    QPoint pos = ev->pos();

    if(pos.y() < RulerH() && pos.x() >= headerW)
    {
        int mk = HitMarker(pos);
        drag = Drag::None;
        markerDrag = -1;
        if(mk >= 0) RenameMarker(mk);
        else AddMarker(Snap(std::max(0.0, XToMs(pos.x())), {}));
        return;
    }

    /* double-click a row edge: back to the default height */
    int edgeRow = RowEdgeAt(pos);
    if(edgeRow >= 0)
    {
        seq->rows[rows[edgeRow].id].height = 0;
        drag = Drag::None;
        LayoutRows();
        UpdateScrollBars();
        update();
        return;
    }

    std::string coll;
    int mi = -1, edge = 0;
    if(pos.y() < TopH() && HitMark(pos, coll, mi, edge) && pos.x() >= headerW)
    {
        Seq::MarkCollection* mc = seq->FindMarks(coll);
        if(!mc || mc->locked) return;
        nlohmann::json before = MarksJson(*seq);
        if(mi >= 0)
        {
            bool ok = false;
            QString t = QInputDialog::getText(this, "Mark text", "Text:", QLineEdit::Normal, QString::fromStdString(mc->marks[mi].text), &ok);
            if(!ok) return;
            mc->marks[mi].text = t.toStdString();
        }
        else
        {
            Seq::Mark m;
            m.startMs = std::max(0.0, XToMs(pos.x()));
            mc->marks.push_back(m);
            mc->Sort();
        }
        if(onMarksEdited) onMarksEdited("Edit marks", before);
        update();
        return;
    }

    if(pos.x() < headerW || pos.y() < TopH()) return;
    Hit h = HitTest(pos);
    if(h.effect)
    {
        if(onEffectActivated) onEffectActivated(h.effect);
        return;
    }
    if(h.row >= 0 && !armedType.empty() && onCreateEffect && rows[h.row].id != OrphanRow)
    {
        double start = Snap(std::max(0.0, XToMs(pos.x())), {});
        Seq::EffectPtr e = onCreateEffect(armedType, rows[h.row].id, start, defaultEffectMs);
        if(e)
        {
            selected = {e->id};
            emit SelectionChanged();
        }
    }
}

void TimelineWidget::wheelEvent(QWheelEvent* ev)
{
    int dy = ev->angleDelta().y();
    int dx = ev->angleDelta().x();
    const bool ctrl = ev->modifiers() & Qt::ControlModifier, shift = ev->modifiers() & Qt::ShiftModifier;
    const bool alt = ev->modifiers() & Qt::AltModifier;    /* Qt turns Alt+wheel into a sideways delta */
    if(ctrl && !alt)
    {
        double anchor = XToMs((int)ev->position().x());
        ZoomBy(dy > 0 ? 1.25 : 0.8, anchor);
    }
    else if(alt)
    {
        /* vertical zoom: every row taller or shorter, the row under the mouse stays put */
        int d = dy != 0 ? dy : dx;
        if(d != 0 && seq)
        {
            double f = std::pow(1.15, d / 120.0);
            int my = (int)ev->position().y();
            double anchor = (double)(std::max(0, my - TopH()) + scrollY) / std::max(1, contentHeight);
            int oldH = defaultLaneH;
            defaultLaneH = std::clamp((int)std::lround(defaultLaneH * f), 12, 300);
            double applied = (double)defaultLaneH / oldH;
            if(defaultLaneH != oldH)
            {
                for(auto& kv : seq->rows)
                    if(kv.second.height > 0) kv.second.height = std::clamp((int)std::lround(kv.second.height * applied), 12, 300);
                LayoutRows();
                UpdateScrollBars();
                vbar->setValue((int)std::lround(anchor * contentHeight) - std::max(0, my - TopH()));
                Seq::Settings::Get().ui["laneHeight"] = defaultLaneH;
                update();
            }
        }
    }
    else if(shift || dx != 0)
    {
        int d = dx != 0 ? dx : dy;
        hbar->setValue(hbar->value() - (int)(d / 120.0 * hbar->singleStep() * 3));
    }
    else
    {
        vbar->setValue(vbar->value() - dy / 120 * LaneH() * 3);
    }
    if(drag != Drag::None) ReplayDrag();
    ev->accept();
}

/*---------------------------------------------------------*\
| Reference markers                                         |
\*---------------------------------------------------------*/
nlohmann::json TimelineWidget::MarkersJson(const Seq::Sequence& s)
{
    nlohmann::json a = nlohmann::json::array();
    for(const auto& m : s.markers) a.push_back({{"t", m.ms}, {"name", m.name}, {"color", m.color.ToHex()}});
    return a;
}

int TimelineWidget::HitMarker(const QPoint& pos) const
{
    if(!seq || pos.y() >= RulerH()) return -1;
    QFont f = font();
    f.setPointSize(7);
    QFontMetrics fm(f);
    /* topmost (last drawn) first */
    for(int i = (int)seq->markers.size() - 1; i >= 0; i--)
    {
        int x = MsToX(seq->markers[i].ms);
        int w = std::max(10, fm.horizontalAdvance(QString::fromStdString(seq->markers[i].name)) + 8);
        if(pos.y() <= 14 && pos.x() >= x - 2 && pos.x() <= x + w) return i;
        if(std::abs(pos.x() - x) <= 3) return i;
    }
    return -1;
}

void TimelineWidget::SortMarkers()
{
    if(!seq) return;
    const Seq::Marker* keep = selectedMarker >= 0 && selectedMarker < (int)seq->markers.size() ? &seq->markers[selectedMarker] : nullptr;
    Seq::Marker kept = keep ? *keep : Seq::Marker();
    std::stable_sort(seq->markers.begin(), seq->markers.end(), [](const Seq::Marker& a, const Seq::Marker& b) { return a.ms < b.ms; });
    if(keep)
    {
        for(int i = 0; i < (int)seq->markers.size(); i++)
        {
            const Seq::Marker& m = seq->markers[i];
            if(m.ms == kept.ms && m.name == kept.name) { selectedMarker = i; break; }
        }
    }
}

void TimelineWidget::AddMarker(double ms)
{
    if(!seq) return;
    nlohmann::json before = MarkersJson(*seq);
    /* next free number */
    int n = 1;
    for(const auto& m : seq->markers)
    {
        bool num = !m.name.empty() && std::all_of(m.name.begin(), m.name.end(), [](char c) { return c >= '0' && c <= '9'; });
        if(num && m.name.size() < 9) n = std::max(n, std::stoi(m.name) + 1);
    }
    Seq::Marker m;
    m.ms = std::max(0.0, ms);
    m.name = std::to_string(n);
    seq->markers.push_back(m);
    selectedMarker = (int)seq->markers.size() - 1;
    SortMarkers();
    if(onMarkersEdited) onMarkersEdited("Add marker", before);
    update();
}

void TimelineWidget::DeleteMarker(int i)
{
    if(!seq || i < 0 || i >= (int)seq->markers.size()) return;
    nlohmann::json before = MarkersJson(*seq);
    seq->markers.erase(seq->markers.begin() + i);
    selectedMarker = -1;
    if(onMarkersEdited) onMarkersEdited("Delete marker", before);
    update();
}

void TimelineWidget::RenameMarker(int i)
{
    if(!seq || i < 0 || i >= (int)seq->markers.size()) return;
    bool ok = false;
    QString t = QInputDialog::getText(this, "Marker", "Name:", QLineEdit::Normal, QString::fromStdString(seq->markers[i].name), &ok);
    if(!ok || i >= (int)seq->markers.size()) return;
    nlohmann::json before = MarkersJson(*seq);
    seq->markers[i].name = t.trimmed().toStdString();
    if(onMarkersEdited) onMarkersEdited("Rename marker", before);
    update();
}

void TimelineWidget::RecolourMarker(int i)
{
    if(!seq || i < 0 || i >= (int)seq->markers.size()) return;
    QColor c = QColorDialog::getColor(ToQ(seq->markers[i].color), this, "Marker colour");
    if(!c.isValid() || i >= (int)seq->markers.size()) return;
    nlohmann::json before = MarkersJson(*seq);
    seq->markers[i].color = Seq::Color::FromRgb(c.red(), c.green(), c.blue());
    if(onMarkersEdited) onMarkersEdited("Marker colour", before);
    update();
}

void TimelineWidget::JumpToMarker(int dir)
{
    if(!seq || seq->markers.empty()) return;
    const double eps = 0.5;
    int found = -1;
    if(dir > 0)
    {
        for(int i = 0; i < (int)seq->markers.size(); i++) if(seq->markers[i].ms > cursorMs + eps) { found = i; break; }
    }
    else
    {
        for(int i = (int)seq->markers.size() - 1; i >= 0; i--) if(seq->markers[i].ms < cursorMs - eps) { found = i; break; }
    }
    if(found < 0) return;
    selectedMarker = found;
    SetCursorMs(seq->markers[found].ms);
    update();
}

void TimelineWidget::TapMark()
{
    if(!seq || activeMarks.empty()) return;
    Seq::MarkCollection* mc = seq->FindMarks(activeMarks);
    if(!mc || mc->locked) return;
    nlohmann::json before = MarksJson(*seq);
    Seq::Mark m;
    m.startMs = playing ? playheadMs : cursorMs;
    mc->marks.push_back(m);
    mc->Sort();
    if(onMarksEdited) onMarksEdited("Tap mark", before);
    update();
}

void TimelineWidget::DeleteSelectedMarks()
{
    if(!seq || selectedMarks.empty()) return;
    nlohmann::json before = MarksJson(*seq);
    std::map<std::string, std::vector<int>> byColl;
    for(const auto& sm : selectedMarks) byColl[sm.first].push_back(sm.second);
    for(auto& kv : byColl)
    {
        Seq::MarkCollection* mc = seq->FindMarks(kv.first);
        if(!mc || mc->locked) continue;
        std::sort(kv.second.rbegin(), kv.second.rend());
        for(int i : kv.second) if(i >= 0 && i < (int)mc->marks.size()) mc->marks.erase(mc->marks.begin() + i);
    }
    selectedMarks.clear();
    if(onMarksEdited) onMarksEdited("Delete marks", before);
    update();
}

void TimelineWidget::keyPressEvent(QKeyEvent* ev)
{
    if(!seq)
    {
        QWidget::keyPressEvent(ev);
        return;
    }
    switch(ev->key())
    {
        case Qt::Key_T:
            TapMark();
            return;
        case Qt::Key_M:
        {
            /* while playing: at the play head; otherwise under the mouse (or at the cursor) */
            double t = cursorMs;
            QPoint mp = mapFromGlobal(QCursor::pos());
            if(playing) t = playheadMs;
            else if(rect().contains(mp) && mp.x() >= headerW) t = Snap(std::max(0.0, XToMs(mp.x())), {});
            AddMarker(t);
            return;
        }
        case Qt::Key_BracketLeft:
            JumpToMarker(-1);
            return;
        case Qt::Key_BracketRight:
            JumpToMarker(1);
            return;
        case Qt::Key_Delete:
            if(selectedMarker >= 0 && selectedMarker < (int)seq->markers.size())
            {
                DeleteMarker(selectedMarker);
                return;
            }
            if(!selectedMarks.empty())
            {
                DeleteSelectedMarks();
                return;
            }
            break;
        case Qt::Key_Left:
        case Qt::Key_Right:
        {
            double step = seq->frameMs * ((ev->modifiers() & Qt::ShiftModifier) ? 10 : 1);
            double d = ev->key() == Qt::Key_Left ? -step : step;
            if(!selected.empty() && (ev->modifiers() & Qt::ControlModifier))
            {
                JsonMap before = SnapshotSelected();
                for(const auto& e : SelectedEffects()) e->startMs = std::max(0.0, e->startMs + d);
                if(onEffectsEdited) onEffectsEdited("Nudge effects", before);
                LayoutRows();
            }
            else
            {
                SetCursorMs(std::max(0.0, cursorMs + d));
            }
            update();
            return;
        }
        case Qt::Key_Home:
            SetCursorMs(0);
            return;
        case Qt::Key_End:
            SetCursorMs(seq->lengthMs);
            return;
        case Qt::Key_Plus:
        case Qt::Key_Equal:
            ZoomBy(1.25);
            return;
        case Qt::Key_Minus:
            ZoomBy(0.8);
            return;
        case Qt::Key_Escape:
            ClearSelection();
            selectedMarks.clear();
            selectedMarker = -1;
            selStartMs = selEndMs = 0;
            update();
            return;
        default:
            break;
    }
    QWidget::keyPressEvent(ev);
}

void TimelineWidget::contextMenuEvent(QContextMenuEvent* ev)
{
    if(!seq) return;
    QPoint pos = ev->pos();
    QMenu menu(this);

    if(pos.y() < RulerH() && pos.x() >= headerW)
    {
        int mk = HitMarker(pos);
        if(mk >= 0)
        {
            selectedMarker = mk;
            update();
            menu.addAction("Play from here", this, [this, mk]() { if(mk < (int)seq->markers.size()) SetCursorMs(seq->markers[mk].ms); });
            menu.addAction("Rename...", this, [this, mk]() { RenameMarker(mk); });
            menu.addAction("Colour...", this, [this, mk]() { RecolourMarker(mk); });
            menu.addSeparator();
            menu.addAction("Delete marker", this, [this, mk]() { DeleteMarker(mk); });
        }
        else
        {
            double t = Snap(std::max(0.0, XToMs(pos.x())), {});
            menu.addAction("Add marker here", this, [this, t]() { AddMarker(t); });
            menu.addAction("Add marker at the cursor", this, [this]() { AddMarker(cursorMs); });
        }
        if(!seq->markers.empty())
        {
            menu.addSeparator();
            menu.addAction("Delete all markers", this, [this]()
            {
                nlohmann::json before = MarkersJson(*seq);
                seq->markers.clear();
                selectedMarker = -1;
                if(onMarkersEdited) onMarkersEdited("Delete all markers", before);
                update();
            });
        }
        menu.exec(ev->globalPos());
        update();
        return;
    }

    std::string coll;
    int mi = -1, edge = 0;
    if(pos.y() < TopH() && HitMark(pos, coll, mi, edge))
    {
        activeMarks = coll;
        if(mi >= 0)
        {
            std::pair<std::string,int> key{coll, mi};
            if(!selectedMarks.count(key)) selectedMarks = {key};
            menu.addAction("Delete marks", this, [this]() { DeleteSelectedMarks(); });
            menu.addAction("Edit text...", this, [this, coll, mi]()
            {
                Seq::MarkCollection* mc = seq->FindMarks(coll);
                if(!mc || mi >= (int)mc->marks.size()) return;
                bool ok = false;
                QString t = QInputDialog::getText(this, "Mark text", "Text:", QLineEdit::Normal, QString::fromStdString(mc->marks[mi].text), &ok);
                if(!ok) return;
                nlohmann::json before = MarksJson(*seq);
                mc->marks[mi].text = t.toStdString();
                if(onMarksEdited) onMarksEdited("Edit mark text", before);
                update();
            });
            menu.addAction("Set cursor here", this, [this, coll, mi]()
            {
                const Seq::MarkCollection* mc = seq->FindMarks(coll);
                if(mc && mi < (int)mc->marks.size()) SetCursorMs(mc->marks[mi].startMs);
            });
        }
        else
        {
            double t = std::max(0.0, XToMs(pos.x()));
            menu.addAction("Add mark here", this, [this, coll, t]()
            {
                Seq::MarkCollection* mc = seq->FindMarks(coll);
                if(!mc || mc->locked) return;
                nlohmann::json before = MarksJson(*seq);
                Seq::Mark m;
                m.startMs = t;
                mc->marks.push_back(m);
                mc->Sort();
                if(onMarksEdited) onMarksEdited("Add mark", before);
                update();
            });
        }
        menu.exec(ev->globalPos());
        update();
        return;
    }

    Hit h = HitTest(pos);
    if(h.row >= 0)
    {
        selectedRow = rows[h.row].id;
        emit RowSelected(QString::fromStdString(selectedRow));
    }
    if(h.effect && !selected.count(h.effect->id))
    {
        selected = {h.effect->id};
        emit SelectionChanged();
    }
    if(pos.x() >= headerW) SetCursorMs(std::max(0.0, XToMs(pos.x())), false);
    if(onContextMenu) onContextMenu(menu, (bool)h.effect);
    if(!menu.isEmpty()) menu.exec(ev->globalPos());
    update();
}

/*---------------------------------------------------------*\
| Drag and drop from the palette                            |
\*---------------------------------------------------------*/
void TimelineWidget::dragEnterEvent(QDragEnterEvent* ev)
{
    if(ev->mimeData()->hasFormat(kEffectMime)) ev->acceptProposedAction();
}

void TimelineWidget::dragMoveEvent(QDragMoveEvent* ev)
{
    QPoint pos = ev->position().toPoint();
    int ri = RowAtY(pos.y());
    if(ev->mimeData()->hasFormat(kEffectMime) && pos.x() >= headerW && ri >= 0 && rows[ri].id != OrphanRow)
    {
        ev->acceptProposedAction();
        drawRect = QRect(pos.x(), TopH() + rows[ri].y - scrollY + 1, (int)(defaultEffectMs * pxPerMs), rows[ri].laneH - 2);
        drag = Drag::None;
        update();
    }
    else
    {
        ev->ignore();
    }
}

void TimelineWidget::dropEvent(QDropEvent* ev)
{
    QPoint pos = ev->position().toPoint();
    int ri = RowAtY(pos.y());
    drawRect = QRect();
    if(ri < 0 || pos.x() < headerW || !onCreateEffect || rows[ri].id == OrphanRow) return;
    std::string type = QString::fromUtf8(ev->mimeData()->data(kEffectMime)).toStdString();
    double start = Snap(std::max(0.0, XToMs(pos.x())), {});
    Seq::EffectPtr e = onCreateEffect(type, rows[ri].id, start, defaultEffectMs);
    if(e)
    {
        selected = {e->id};
        selectedRow = rows[ri].id;
        emit SelectionChanged();
    }
    ev->acceptProposedAction();
    update();
}

}
