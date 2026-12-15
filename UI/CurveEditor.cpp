#include "CurveEditor.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cmath>
#include "Settings.h"
#include "Widgets.h"

namespace SeqUi
{

/*---------------------------------------------------------*\
| Canvas                                                    |
\*---------------------------------------------------------*/
CurveCanvas::CurveCanvas(QWidget* parent) : QWidget(parent)
{
    setMinimumSize(420, 300);
    setMouseTracking(true);
    setContextMenuPolicy(Qt::NoContextMenu);
}

void CurveCanvas::SetCurve(const Seq::Curve& c)
{
    curve = c;
    update();
}

QRect CurveCanvas::plotRect() const
{
    return rect().adjusted(36, 10, -12, -26);
}

QPointF CurveCanvas::toScreen(double x, double y) const
{
    QRect r = plotRect();
    return QPointF(r.left() + x / 100.0 * r.width(), r.bottom() - y / 100.0 * r.height());
}

void CurveCanvas::toCurve(const QPoint& p, double& x, double& y) const
{
    QRect r = plotRect();
    x = std::clamp((p.x() - r.left()) * 100.0 / std::max(1, r.width()), 0.0, 100.0);
    y = std::clamp((r.bottom() - p.y()) * 100.0 / std::max(1, r.height()), 0.0, 100.0);
}

int CurveCanvas::hitTest(const QPoint& p) const
{
    const auto& pts = curve.Points();
    for(int i = 0; i < (int)pts.size(); i++)
    {
        QPointF s = toScreen(pts[i].x, pts[i].y);
        if(std::abs(s.x() - p.x()) <= 6 && std::abs(s.y() - p.y()) <= 6) return i;
    }
    return -1;
}

void CurveCanvas::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(35, 35, 35));
    QRect r = plotRect();
    p.fillRect(r, QColor(15, 15, 15));
    p.setPen(QColor(60, 60, 60));
    for(int i = 0; i <= 10; i++)
    {
        int x = r.left() + r.width() * i / 10;
        int y = r.bottom() - r.height() * i / 10;
        p.drawLine(x, r.top(), x, r.bottom());
        p.drawLine(r.left(), y, r.right(), y);
    }
    p.setPen(QColor(170, 170, 170));
    QFont f = p.font();
    f.setPointSize(7);
    p.setFont(f);
    for(int i = 0; i <= 10; i += 2)
    {
        p.drawText(QRect(0, r.bottom() - r.height() * i / 10 - 8, 32, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(i * 10));
        p.drawText(QRect(r.left() + r.width() * i / 10 - 16, r.bottom() + 4, 32, 16), Qt::AlignCenter, QString::number(i * 10));
    }

    p.setRenderHint(QPainter::Antialiasing, true);
    const auto& pts = curve.Points();
    QColor line = curve.LibraryReferenceName.empty() ? QColor(0, 140, 255) : QColor(255, 200, 0);
    p.setPen(QPen(line, 2));
    for(size_t i = 1; i < pts.size(); i++)
    {
        p.drawLine(toScreen(pts[i - 1].x, pts[i - 1].y), toScreen(pts[i].x, pts[i].y));
    }
    p.setBrush(QColor(220, 220, 220));
    p.setPen(Qt::NoPen);
    for(const auto& pt : pts)
    {
        p.drawEllipse(toScreen(pt.x, pt.y), 4, 4);
    }
}

void CurveCanvas::mousePressEvent(QMouseEvent* e)
{
    int hit = hitTest(e->pos());
    if(e->button() == Qt::RightButton)
    {
        if(hit >= 0 && curve.Points().size() > 2)
        {
            auto pts = curve.Points();
            pts.erase(pts.begin() + hit);
            curve.SetPoints(pts);
            curve.LibraryReferenceName.clear();
            emit Changed();
            update();
        }
        return;
    }
    dragIndex = hit;
}

void CurveCanvas::mouseMoveEvent(QMouseEvent* e)
{
    double x, y;
    toCurve(e->pos(), x, y);
    emit Hover(x, y);
    if(dragIndex < 0 || !(e->buttons() & Qt::LeftButton)) return;
    auto pts = curve.Points();
    if(dragIndex >= (int)pts.size()) return;

    /* Vixen keeps the end points pinned to x = 0 and x = 100 */
    if(dragIndex == 0) x = 0;
    else if(dragIndex == (int)pts.size() - 1) x = 100;
    else
    {
        x = std::clamp(x, pts[dragIndex - 1].x, pts[dragIndex + 1].x);
    }
    if(e->modifiers() & Qt::ShiftModifier) y = std::round(y / 5) * 5;
    pts[dragIndex] = {x, y};
    curve.SetPoints(pts);
    curve.LibraryReferenceName.clear();
    emit Changed();
    update();
}

void CurveCanvas::mouseReleaseEvent(QMouseEvent*)
{
    dragIndex = -1;
}

void CurveCanvas::mouseDoubleClickEvent(QMouseEvent* e)
{
    if(hitTest(e->pos()) >= 0) return;
    double x, y;
    toCurve(e->pos(), x, y);
    auto pts = curve.Points();
    pts.push_back({x, y});
    curve.SetPoints(pts);
    curve.LibraryReferenceName.clear();
    emit Changed();
    update();
}

/*---------------------------------------------------------*\
| Dialog                                                    |
\*---------------------------------------------------------*/
CurveEditorDialog::CurveEditorDialog(const Seq::Curve& c, QWidget* parent) : QDialog(parent)
{
    setWindowTitle("Curve Editor");
    linkedName = c.LibraryReferenceName;

    QVBoxLayout* main = new QVBoxLayout(this);

    canvas = new CurveCanvas(this);
    canvas->SetCurve(Seq::Settings::Get().ResolveCurve(c));
    main->addWidget(canvas, 1);

    status = new QLabel("Drag points to move them; double-click to add; right-click to delete; Shift snaps to 5%.", this);
    main->addWidget(status);
    connect(canvas, &CurveCanvas::Hover, this, [this](double x, double y)
    {
        status->setText(QString("Time %1%   Value %2%").arg(x, 0, 'f', 1).arg(y, 0, 'f', 1));
    });

    linkLabel = new QLabel(this);
    main->addWidget(linkLabel);
    connect(canvas, &CurveCanvas::Changed, this, [this]()
    {
        linkedName.clear();
        UpdateLinkLabel();
    });

    /* presets row */
    QHBoxLayout* presets = new QHBoxLayout();
    auto addPreset = [&](const QString& name, std::function<Seq::Curve()> make)
    {
        QPushButton* b = new QPushButton(name, this);
        connect(b, &QPushButton::clicked, this, [this, make]()
        {
            canvas->SetCurve(make());
            linkedName.clear();
            UpdateLinkLabel();
        });
        presets->addWidget(b);
    };
    addPreset("Ramp Up",   []() { return Seq::Curve(Seq::Curve::Type::RampUp); });
    addPreset("Ramp Down", []() { return Seq::Curve(Seq::Curve::Type::RampDown); });
    addPreset("Full",      []() { return Seq::Curve(Seq::Curve::Type::Flat100); });
    addPreset("50%",       []() { return Seq::Curve(50.0); });
    addPreset("Off",       []() { return Seq::Curve(0.0); });
    QPushButton* invert = new QPushButton("Invert", this);
    connect(invert, &QPushButton::clicked, this, [this]()
    {
        Seq::Curve cv = canvas->GetCurve();
        auto pts = cv.Points();
        for(auto& p : pts) p.y = 100 - p.y;
        cv.SetPoints(pts);
        cv.LibraryReferenceName.clear();
        canvas->SetCurve(cv);
        linkedName.clear();
        UpdateLinkLabel();
    });
    presets->addWidget(invert);
    QPushButton* reverse = new QPushButton("Reverse", this);
    connect(reverse, &QPushButton::clicked, this, [this]()
    {
        Seq::Curve cv = canvas->GetCurve();
        auto pts = cv.Points();
        for(auto& p : pts) p.x = 100 - p.x;
        cv.SetPoints(pts);
        cv.LibraryReferenceName.clear();
        canvas->SetCurve(cv);
        linkedName.clear();
        UpdateLinkLabel();
    });
    presets->addWidget(reverse);
    QPushButton* gen = new QPushButton("Generate...", this);
    connect(gen, &QPushButton::clicked, this, &CurveEditorDialog::Generate);
    presets->addWidget(gen);
    main->addLayout(presets);

    /* library row */
    QHBoxLayout* lib = new QHBoxLayout();
    lib->addWidget(new QLabel("Library:", this));
    library = new QComboBox(this);
    lib->addWidget(library, 1);
    QPushButton* load = new QPushButton("Load", this);
    QPushButton* link = new QPushButton("Link", this);
    QPushButton* save = new QPushButton("Save to library...", this);
    QPushButton* del  = new QPushButton("Delete", this);
    link->setToolTip("Use the library curve and stay linked: later changes to it update this effect.");
    lib->addWidget(load);
    lib->addWidget(link);
    lib->addWidget(save);
    lib->addWidget(del);
    main->addLayout(lib);

    connect(load, &QPushButton::clicked, this, [this]()
    {
        std::string n = library->currentText().toStdString();
        auto& lib = Seq::Settings::Get().curveLibrary;
        if(lib.count(n))
        {
            Seq::Curve cv = lib[n];
            cv.LibraryReferenceName.clear();
            canvas->SetCurve(cv);
            linkedName.clear();
            UpdateLinkLabel();
        }
    });
    connect(link, &QPushButton::clicked, this, [this]()
    {
        std::string n = library->currentText().toStdString();
        auto& lib = Seq::Settings::Get().curveLibrary;
        if(lib.count(n))
        {
            Seq::Curve cv = lib[n];
            cv.LibraryReferenceName = n;
            canvas->SetCurve(cv);
            linkedName = n;
            UpdateLinkLabel();
        }
    });
    connect(save, &QPushButton::clicked, this, [this]()
    {
        bool ok = false;
        QString n = QInputDialog::getText(this, "Save curve", "Library name:", QLineEdit::Normal, library->currentText(), &ok);
        if(!ok || n.trimmed().isEmpty()) return;
        Seq::Curve cv = canvas->GetCurve();
        cv.LibraryReferenceName.clear();
        Seq::Settings::Get().curveLibrary[n.trimmed().toStdString()] = cv;
        Seq::Settings::Get().Save();
        RefreshLibrary();
        library->setCurrentText(n.trimmed());
    });
    connect(del, &QPushButton::clicked, this, [this]()
    {
        std::string n = library->currentText().toStdString();
        if(n.empty()) return;
        if(QMessageBox::question(this, "Delete curve", QString("Delete \"%1\" from the library?").arg(library->currentText())) != QMessageBox::Yes) return;
        Seq::Settings::Get().curveLibrary.erase(n);
        Seq::Settings::Get().Save();
        RefreshLibrary();
    });

    QDialogButtonBox* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    main->addWidget(bb);

    RefreshLibrary();
    UpdateLinkLabel();
    resize(620, 520);
}

void CurveEditorDialog::RefreshLibrary()
{
    library->clear();
    for(const auto& kv : Seq::Settings::Get().curveLibrary) library->addItem(QString::fromStdString(kv.first));
}

void CurveEditorDialog::UpdateLinkLabel()
{
    linkLabel->setText(linkedName.empty() ? QString("Not linked to the library.")
                                          : QString("Linked to library curve \"%1\".").arg(QString::fromStdString(linkedName)));
}

void CurveEditorDialog::Generate()
{
    QDialog d(this);
    d.setWindowTitle("Function generator");
    QFormLayout* f = new QFormLayout(&d);
    QComboBox* type = new QComboBox(&d);
    type->addItems({"Sine", "Cosine", "Square", "Triangle", "Sawtooth", "Reverse sawtooth", "Random"});
    QDoubleSpinBox* cycles = new QDoubleSpinBox(&d);
    cycles->setRange(0.25, 50);
    cycles->setValue(2);
    QDoubleSpinBox* lo = new QDoubleSpinBox(&d);
    lo->setRange(0, 100);
    lo->setValue(0);
    QDoubleSpinBox* hi = new QDoubleSpinBox(&d);
    hi->setRange(0, 100);
    hi->setValue(100);
    QSpinBox* points = new QSpinBox(&d);
    points->setRange(4, 400);
    points->setValue(100);
    f->addRow("Function", type);
    f->addRow("Cycles", cycles);
    f->addRow("Minimum", lo);
    f->addRow("Maximum", hi);
    f->addRow("Points", points);
    QDialogButtonBox* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    f->addRow(bb);
    if(d.exec() != QDialog::Accepted) return;

    std::vector<Seq::CurvePoint> pts;
    int n = points->value();
    double cyc = cycles->value();
    double mn = lo->value(), mx = hi->value();
    srand(12345);
    for(int i = 0; i <= n; i++)
    {
        double x = 100.0 * i / n;
        double ph = cyc * i / (double)n;
        double fr = ph - std::floor(ph);
        double v = 0;
        switch(type->currentIndex())
        {
            case 0: v = 0.5 + 0.5 * std::sin(ph * 2 * M_PI); break;
            case 1: v = 0.5 + 0.5 * std::cos(ph * 2 * M_PI); break;
            case 2: v = fr < 0.5 ? 1 : 0; break;
            case 3: v = fr < 0.5 ? fr * 2 : 2 - fr * 2; break;
            case 4: v = fr; break;
            case 5: v = 1 - fr; break;
            default: v = (rand() % 1000) / 999.0; break;
        }
        pts.push_back({x, mn + (mx - mn) * v});
        if(type->currentIndex() == 2 && i < n)
        {
            /* add the vertical edges of the square wave */
            double nx = 100.0 * (i + 1) / n;
            double nph = cyc * (i + 1) / (double)n;
            double nfr = nph - std::floor(nph);
            double nv = nfr < 0.5 ? 1 : 0;
            if(nv != v) pts.push_back({nx - 0.0001, mn + (mx - mn) * v});
        }
    }
    Seq::Curve cv;
    cv.SetPoints(pts);
    canvas->SetCurve(cv);
    linkedName.clear();
    UpdateLinkLabel();
}

Seq::Curve CurveEditorDialog::Result() const
{
    Seq::Curve c = canvas->GetCurve();
    c.LibraryReferenceName = linkedName;
    return c;
}

bool CurveEditorDialog::Edit(QWidget* parent, Seq::Curve& c)
{
    CurveEditorDialog d(c, parent);
    if(d.exec() != QDialog::Accepted) return false;
    c = d.Result();
    return true;
}

}
