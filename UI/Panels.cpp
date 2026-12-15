#include "Panels.h"
#include <QDrag>
#include <QHeaderView>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <map>
#include "EffectBase.h"
#include "Widgets.h"

namespace SeqUi
{

const char* EffectMime = "application/x-openrgb-seq-effect";

/*---------------------------------------------------------*\
| Palette                                                   |
\*---------------------------------------------------------*/
PaletteTree::PaletteTree(QWidget* parent) : QTreeWidget(parent)
{
    setHeaderHidden(true);
    setDragEnabled(true);
    setDragDropMode(QAbstractItemView::DragOnly);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setRootIsDecorated(true);
    setIndentation(12);
}

void PaletteTree::startDrag(Qt::DropActions)
{
    QTreeWidgetItem* it = currentItem();
    if(!it) return;
    QString id = it->data(0, Qt::UserRole).toString();
    if(id.isEmpty()) return;
    auto* mime = new QMimeData;
    mime->setData(EffectMime, id.toUtf8());
    mime->setText(it->text(0));
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    QPixmap pm(110, 20);
    pm.fill(it->foreground(0).color().darker(200));
    QPainter p(&pm);
    p.setPen(Qt::white);
    p.drawText(pm.rect().adjusted(4, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, it->text(0));
    p.end();
    drag->setPixmap(pm);
    drag->exec(Qt::CopyAction);
}

EffectPalette::EffectPalette(QWidget* parent) : QWidget(parent)
{
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    filter = new QLineEdit(this);
    filter->setPlaceholderText("Filter effects...");
    filter->setClearButtonEnabled(true);
    tree = new PaletteTree(this);
    lay->addWidget(filter);
    lay->addWidget(tree, 1);
    connect(filter, &QLineEdit::textChanged, this, [this](const QString& t) { Populate(t); });
    connect(tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it, QTreeWidgetItem*)
    {
        emit Armed(it ? it->data(0, Qt::UserRole).toString() : QString());
    });
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int)
    {
        QString id = it->data(0, Qt::UserRole).toString();
        if(!id.isEmpty()) emit Activated(id);
    });
    Populate(QString());
}

void EffectPalette::Populate(const QString& text)
{
    QString keep = tree->currentItem() ? tree->currentItem()->data(0, Qt::UserRole).toString() : QString();
    tree->clear();
    std::map<std::string, QTreeWidgetItem*> groups;
    QTreeWidgetItem* toSelect = nullptr;
    for(const Seq::EffectTypeInfo& info : Seq::EffectRegistry::All())
    {
        QString name = QString::fromStdString(info.name);
        if(!text.isEmpty() && !name.contains(text, Qt::CaseInsensitive) &&
           !QString::fromStdString(info.group).contains(text, Qt::CaseInsensitive)) continue;
        QTreeWidgetItem*& g = groups[info.group];
        if(!g)
        {
            g = new QTreeWidgetItem(tree, QStringList(QString::fromStdString(info.group)));
            g->setFlags(Qt::ItemIsEnabled);
            QFont f = g->font(0);
            f.setBold(true);
            g->setFont(0, f);
            g->setExpanded(true);
        }
        auto* it = new QTreeWidgetItem(g, QStringList(name));
        it->setData(0, Qt::UserRole, QString::fromStdString(info.id));
        it->setToolTip(0, QString::fromStdString(info.description));
        it->setForeground(0, ToQ(info.uiColor).lighter(130));
        QPixmap sw(10, 10);
        sw.fill(ToQ(info.uiColor));
        it->setIcon(0, QIcon(sw));
        if(QString::fromStdString(info.id) == keep) toSelect = it;
    }
    if(toSelect) tree->setCurrentItem(toSelect);
}

std::string EffectPalette::SelectedType() const
{
    QTreeWidgetItem* it = tree->currentItem();
    return it ? it->data(0, Qt::UserRole).toString().toStdString() : std::string();
}

/*---------------------------------------------------------*\
| Preview                                                   |
\*---------------------------------------------------------*/
PreviewWidget::PreviewWidget(QWidget* parent) : QWidget(parent)
{
    setMinimumSize(200, 150);
    setMouseTracking(true);
}

void PreviewWidget::SetTree(Seq::TreePtr t)
{
    tree = std::move(t);
    highlight.clear();
    Bounds();
    update();
}

void PreviewWidget::SetHighlight(const Seq::NodeId& id)
{
    highlight.clear();
    if(tree && !id.empty())
    {
        for(int i : tree->LeafIndices(id)) highlight.insert(i);
    }
    update();
}

void PreviewWidget::Tick()
{
    if(!engine || !isVisible()) return;
    frame = engine->LastFrame();
    update();
}

void PreviewWidget::Bounds()
{
    minX = minY = 0;
    maxX = maxY = 1;
    if(!tree || tree->leaves.empty()) return;
    bool first = true;
    for(const Seq::NodeId& id : tree->leaves)
    {
        const Seq::ElementNode* n = tree->Find(id);
        if(!n) continue;
        if(first)
        {
            minX = maxX = n->locX;
            minY = maxY = n->locY;
            first = false;
        }
        minX = std::min(minX, n->locX);
        maxX = std::max(maxX, n->locX);
        minY = std::min(minY, n->locY);
        maxY = std::max(maxY, n->locY);
    }
}

double PreviewWidget::Scale() const
{
    double w = std::max(1, maxX - minX + 1);
    double h = std::max(1, maxY - minY + 1);
    double s = std::min((width() - 16) / w, (height() - 16) / h);
    return std::max(0.5, s) * zoom;
}

QPointF PreviewWidget::LedPos(int leaf) const
{
    const Seq::ElementNode* n = tree->Find(tree->leaves[leaf]);
    if(!n) return QPointF();
    double s = Scale();
    int lx = n->locX, ly = n->locY;
    if(!dragKey.empty() && dragLeaves.count(leaf))
    {
        lx += dragDelta.x();
        ly += dragDelta.y();
    }
    double w = (maxX - minX + 1) * s;
    double h = (maxY - minY + 1) * s;
    double ox = (width() - w) / 2 + pan.x();
    double oy = (height() - h) / 2 + pan.y();
    return QPointF(ox + (lx - minX + 0.5) * s, oy + (ly - minY + 0.5) * s);
}

int PreviewWidget::LeafAt(const QPoint& p) const
{
    if(!tree) return -1;
    double s = Scale();
    double r = std::max(3.0, s * 0.5);
    int best = -1;
    double bestD = r * r;
    for(int i = 0; i < (int)tree->leaves.size(); i++)
    {
        QPointF c = LedPos(i);
        double dx = c.x() - p.x(), dy = c.y() - p.y();
        double d = dx * dx + dy * dy;
        if(d <= bestD)
        {
            bestD = d;
            best = i;
        }
    }
    return best;
}

void PreviewWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(8, 8, 10));
    if(!tree || tree->leaves.empty())
    {
        p.setPen(QColor(160, 160, 160));
        p.drawText(rect(), Qt::AlignCenter, "No devices");
        return;
    }
    p.setRenderHint(QPainter::Antialiasing, true);
    double s = Scale();
    double d = ledSize > 0 ? ledSize : std::clamp(s * 0.8, 2.0, 40.0);
    bool hl = !highlight.empty();
    for(int i = 0; i < (int)tree->leaves.size(); i++)
    {
        QPointF c = LedPos(i);
        Seq::Color col = i < (int)frame.size() ? frame[i] : Seq::Colors::Black;
        QColor q(col.r, col.g, col.b);
        bool dim = layoutMode ? false : (q.red() + q.green() + q.blue() == 0);
        if(dim) q = QColor(28, 28, 32);
        if(q.red() + q.green() + q.blue() > 0 && d >= 4)
        {
            QRadialGradient glow(c, d);
            glow.setColorAt(0, QColor(q.red(), q.green(), q.blue(), 110));
            glow.setColorAt(1, QColor(q.red(), q.green(), q.blue(), 0));
            p.setPen(Qt::NoPen);
            p.setBrush(glow);
            p.drawEllipse(c, d, d);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(q);
        p.drawEllipse(c, d / 2, d / 2);
        if((hl && highlight.count(i)) || (!dragKey.empty() && dragLeaves.count(i)))
        {
            p.setPen(QPen(QColor(80, 200, 255), 1));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(c, d / 2 + 2, d / 2 + 2);
        }
    }
    if(layoutMode)
    {
        p.setPen(QColor(255, 200, 80));
        p.drawText(rect().adjusted(6, 4, -6, -4), Qt::AlignTop | Qt::AlignLeft,
                   zoneMode ? "Layout: drag zones" : "Layout: drag devices");
    }
}

static std::string KeyForLeaf(const std::string& leafId, bool zone)
{
    size_t z = leafId.find("/z");
    if(z == std::string::npos) return std::string();
    if(!zone) return leafId.substr(0, z);
    size_t l = leafId.find('/', z + 2);
    return l == std::string::npos ? leafId : leafId.substr(0, l);
}

void PreviewWidget::mousePressEvent(QMouseEvent* ev)
{
    if(!tree) return;
    if(ev->button() == Qt::MiddleButton || (ev->button() == Qt::LeftButton && !layoutMode))
    {
        panning = true;
        panStart = ev->pos();
        panOrig = pan;
        return;
    }
    if(!layoutMode || ev->button() != Qt::LeftButton) return;
    int leaf = LeafAt(ev->pos());
    if(leaf < 0) return;
    dragKey = KeyForLeaf(tree->leaves[leaf], zoneMode);
    if(dragKey.empty()) return;
    dragLeaves.clear();
    for(int i = 0; i < (int)tree->leaves.size(); i++)
    {
        if(tree->leaves[i].rfind(dragKey + "/", 0) == 0) dragLeaves.insert(i);
    }
    dragStart = ev->pos();
    dragDelta = QPoint();
    update();
}

void PreviewWidget::mouseMoveEvent(QMouseEvent* ev)
{
    if(panning)
    {
        pan = panOrig + QPointF(ev->pos() - panStart);
        update();
        return;
    }
    if(dragKey.empty()) return;
    double s = Scale();
    QPoint d = ev->pos() - dragStart;
    dragDelta = QPoint((int)std::lround(d.x() / s), (int)std::lround(d.y() / s));
    update();
}

void PreviewWidget::mouseReleaseEvent(QMouseEvent*)
{
    if(panning)
    {
        panning = false;
        return;
    }
    if(dragKey.empty()) return;
    std::string key = dragKey;
    QPoint d = dragDelta;
    dragKey.clear();
    dragLeaves.clear();
    dragDelta = QPoint();
    if((d.x() != 0 || d.y() != 0) && onMoved) onMoved(key, d.x(), d.y());
    update();
}

void PreviewWidget::wheelEvent(QWheelEvent* ev)
{
    zoom = std::clamp(zoom * (ev->angleDelta().y() > 0 ? 1.2 : 1 / 1.2), 0.2, 20.0);
    update();
}

}
