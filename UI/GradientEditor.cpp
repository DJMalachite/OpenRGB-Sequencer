#include "GradientEditor.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>
#include <numeric>
#include "Settings.h"
#include "Widgets.h"

namespace SeqUi
{

/*---------------------------------------------------------*\
| Canvas                                                    |
\*---------------------------------------------------------*/
GradientCanvas::GradientCanvas(QWidget* parent) : QWidget(parent)
{
    setMinimumSize(460, 110);
    setFocusPolicy(Qt::StrongFocus);
}

void GradientCanvas::SetGradient(const Seq::ColorGradient& g)
{
    grad = g;
    if(selKind == Kind::Color && selIndex >= (int)grad.ColorsList().size()) selKind = Kind::None;
    if(selKind == Kind::Alpha && selIndex >= (int)grad.AlphasList().size()) selKind = Kind::None;
    update();
}

QRect GradientCanvas::barRect() const
{
    return QRect(14, 28, width() - 28, height() - 62);
}

double GradientCanvas::posFromX(int x) const
{
    QRect r = barRect();
    return std::clamp((x - r.left()) / (double)std::max(1, r.width()), 0.0, 1.0);
}

int GradientCanvas::xFromPos(double p) const
{
    QRect r = barRect();
    return r.left() + (int)std::lround(p * r.width());
}

std::vector<int> GradientCanvas::sortedColorOrder() const
{
    std::vector<int> o(grad.ColorsList().size());
    std::iota(o.begin(), o.end(), 0);
    std::stable_sort(o.begin(), o.end(), [&](int a, int b) { return grad.ColorsList()[a].position < grad.ColorsList()[b].position; });
    return o;
}

std::vector<int> GradientCanvas::sortedAlphaOrder() const
{
    std::vector<int> o(grad.AlphasList().size());
    std::iota(o.begin(), o.end(), 0);
    std::stable_sort(o.begin(), o.end(), [&](int a, int b) { return grad.AlphasList()[a].position < grad.AlphasList()[b].position; });
    return o;
}

void GradientCanvas::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), palette().window());
    QRect r = barRect();
    PaintGradient(p, r, grad, true);
    p.setPen(Qt::black);
    p.drawRect(r.adjusted(0, 0, -1, -1));
    p.setRenderHint(QPainter::Antialiasing, true);

    /* colour stops below */
    const auto& cs = grad.ColorsList();
    for(int i = 0; i < (int)cs.size(); i++)
    {
        int x = xFromPos(cs[i].position);
        QPainterPath path;
        path.moveTo(x, r.bottom() + 2);
        path.lineTo(x - 7, r.bottom() + 14);
        path.lineTo(x + 7, r.bottom() + 14);
        path.closeSubpath();
        p.setPen(QPen(selKind == Kind::Color && selIndex == i ? QColor(255, 140, 0) : Qt::black, 2));
        p.setBrush(ToQ(cs[i].color));
        p.drawPath(path);
    }
    /* colour focus diamonds */
    std::vector<int> co = sortedColorOrder();
    for(size_t k = 1; k < co.size(); k++)
    {
        const auto& a = cs[co[k - 1]];
        const auto& b = cs[co[k]];
        if(b.position <= a.position) continue;
        int x = xFromPos(a.position + (b.position - a.position) * b.focus);
        QPolygon dia;
        int y = r.bottom() + 22;
        dia << QPoint(x, y - 5) << QPoint(x + 5, y) << QPoint(x, y + 5) << QPoint(x - 5, y);
        p.setPen(QPen(selKind == Kind::ColorFocus && selIndex == co[k] ? QColor(255, 140, 0) : Qt::black, 1));
        p.setBrush(QColor(200, 200, 200));
        p.drawPolygon(dia);
    }

    /* alpha stops above */
    const auto& as = grad.AlphasList();
    for(int i = 0; i < (int)as.size(); i++)
    {
        int x = xFromPos(as[i].position);
        QPainterPath path;
        path.moveTo(x, r.top() - 2);
        path.lineTo(x - 7, r.top() - 14);
        path.lineTo(x + 7, r.top() - 14);
        path.closeSubpath();
        int g = (int)(as[i].alpha * 255);
        p.setPen(QPen(selKind == Kind::Alpha && selIndex == i ? QColor(255, 140, 0) : Qt::black, 2));
        p.setBrush(QColor(g, g, g));
        p.drawPath(path);
    }
    std::vector<int> ao = sortedAlphaOrder();
    for(size_t k = 1; k < ao.size(); k++)
    {
        const auto& a = as[ao[k - 1]];
        const auto& b = as[ao[k]];
        if(b.position <= a.position) continue;
        int x = xFromPos(a.position + (b.position - a.position) * b.focus);
        QPolygon dia;
        int y = r.top() - 22;
        dia << QPoint(x, y - 5) << QPoint(x + 5, y) << QPoint(x, y + 5) << QPoint(x - 5, y);
        p.setPen(QPen(selKind == Kind::AlphaFocus && selIndex == ao[k] ? QColor(255, 140, 0) : Qt::black, 1));
        p.setBrush(QColor(200, 200, 200));
        p.drawPolygon(dia);
    }
}

void GradientCanvas::hitTest(const QPoint& pt, Kind& kind, int& index) const
{
    kind = Kind::None;
    index = -1;
    QRect r = barRect();
    const auto& cs = grad.ColorsList();
    const auto& as = grad.AlphasList();
    if(pt.y() > r.bottom() && pt.y() <= r.bottom() + 16)
    {
        for(int i = (int)cs.size() - 1; i >= 0; i--)
        {
            if(std::abs(xFromPos(cs[i].position) - pt.x()) <= 7) { kind = Kind::Color; index = i; return; }
        }
    }
    if(pt.y() > r.bottom() + 16)
    {
        std::vector<int> co = sortedColorOrder();
        for(size_t k = 1; k < co.size(); k++)
        {
            const auto& a = cs[co[k - 1]];
            const auto& b = cs[co[k]];
            int x = xFromPos(a.position + (b.position - a.position) * b.focus);
            if(std::abs(x - pt.x()) <= 6) { kind = Kind::ColorFocus; index = co[k]; return; }
        }
    }
    if(pt.y() < r.top() && pt.y() >= r.top() - 16)
    {
        for(int i = (int)as.size() - 1; i >= 0; i--)
        {
            if(std::abs(xFromPos(as[i].position) - pt.x()) <= 7) { kind = Kind::Alpha; index = i; return; }
        }
    }
    if(pt.y() < r.top() - 16)
    {
        std::vector<int> ao = sortedAlphaOrder();
        for(size_t k = 1; k < ao.size(); k++)
        {
            const auto& a = as[ao[k - 1]];
            const auto& b = as[ao[k]];
            int x = xFromPos(a.position + (b.position - a.position) * b.focus);
            if(std::abs(x - pt.x()) <= 6) { kind = Kind::AlphaFocus; index = ao[k]; return; }
        }
    }
}

void GradientCanvas::mousePressEvent(QMouseEvent* e)
{
    setFocus();
    Kind k;
    int i;
    hitTest(e->pos(), k, i);
    if(e->button() == Qt::RightButton)
    {
        if(k == Kind::Color || k == Kind::Alpha)
        {
            selKind = k;
            selIndex = i;
            DeleteSelected();
        }
        return;
    }
    selKind = k;
    selIndex = i;
    dragging = k != Kind::None;
    emit SelectionChanged();
    update();
}

void GradientCanvas::mouseMoveEvent(QMouseEvent* e)
{
    if(!dragging || selIndex < 0) return;
    double pos = posFromX(e->pos().x());
    if(selKind == Kind::Color)
    {
        auto cs = grad.ColorsList();
        cs[selIndex].position = pos;
        grad.SetColors(cs);
    }
    else if(selKind == Kind::Alpha)
    {
        auto as = grad.AlphasList();
        as[selIndex].position = pos;
        grad.SetAlphas(as);
    }
    else if(selKind == Kind::ColorFocus)
    {
        auto cs = grad.ColorsList();
        std::vector<int> co = sortedColorOrder();
        auto it = std::find(co.begin(), co.end(), selIndex);
        if(it == co.begin() || it == co.end()) return;
        const auto& a = cs[*(it - 1)];
        auto& b = cs[selIndex];
        if(b.position > a.position) b.focus = std::clamp((pos - a.position) / (b.position - a.position), 0.0, 1.0);
        grad.SetColors(cs);
    }
    else if(selKind == Kind::AlphaFocus)
    {
        auto as = grad.AlphasList();
        std::vector<int> ao = sortedAlphaOrder();
        auto it = std::find(ao.begin(), ao.end(), selIndex);
        if(it == ao.begin() || it == ao.end()) return;
        const auto& a = as[*(it - 1)];
        auto& b = as[selIndex];
        if(b.position > a.position) b.focus = std::clamp((pos - a.position) / (b.position - a.position), 0.0, 1.0);
        grad.SetAlphas(as);
    }
    emit Changed();
    emit SelectionChanged();
    update();
}

void GradientCanvas::mouseReleaseEvent(QMouseEvent*)
{
    dragging = false;
}

void GradientCanvas::mouseDoubleClickEvent(QMouseEvent* e)
{
    Kind k;
    int i;
    hitTest(e->pos(), k, i);
    QRect r = barRect();
    if(k == Kind::Color)
    {
        auto cs = grad.ColorsList();
        Seq::Color c = cs[i].color;
        if(PickColor(this, c))
        {
            cs[i].color = c;
            grad.SetColors(cs);
            emit Changed();
            emit SelectionChanged();
            update();
        }
        return;
    }
    double pos = posFromX(e->pos().x());
    if(e->pos().y() < r.top())
    {
        auto as = grad.AlphasList();
        as.push_back({grad.GetColorAt(pos).a / 255.0, pos, 0.5});
        grad.SetAlphas(as);
        selKind = Kind::Alpha;
        selIndex = (int)as.size() - 1;
    }
    else
    {
        auto cs = grad.ColorsList();
        Seq::Color c = grad.GetColorAt(pos);
        c.a = 255;
        cs.push_back({c, pos, 0.5});
        grad.SetColors(cs);
        selKind = Kind::Color;
        selIndex = (int)cs.size() - 1;
    }
    emit Changed();
    emit SelectionChanged();
    update();
}

void GradientCanvas::keyPressEvent(QKeyEvent* e)
{
    if(e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace)
    {
        DeleteSelected();
        return;
    }
    QWidget::keyPressEvent(e);
}

void GradientCanvas::DeleteSelected()
{
    if(selKind == Kind::Color && grad.ColorsList().size() > 1)
    {
        auto cs = grad.ColorsList();
        cs.erase(cs.begin() + selIndex);
        grad.SetColors(cs);
    }
    else if(selKind == Kind::Alpha && grad.AlphasList().size() > 1)
    {
        auto as = grad.AlphasList();
        as.erase(as.begin() + selIndex);
        grad.SetAlphas(as);
    }
    else
    {
        return;
    }
    selKind = Kind::None;
    selIndex = -1;
    emit Changed();
    emit SelectionChanged();
    update();
}

void GradientCanvas::UpdateSelected(double pos, double focus, const Seq::Color* c, const double* alpha)
{
    if(selKind == Kind::Color || selKind == Kind::ColorFocus)
    {
        auto cs = grad.ColorsList();
        if(selIndex < 0 || selIndex >= (int)cs.size()) return;
        cs[selIndex].position = pos;
        cs[selIndex].focus = focus;
        if(c) cs[selIndex].color = *c;
        grad.SetColors(cs);
    }
    else if(selKind == Kind::Alpha || selKind == Kind::AlphaFocus)
    {
        auto as = grad.AlphasList();
        if(selIndex < 0 || selIndex >= (int)as.size()) return;
        as[selIndex].position = pos;
        as[selIndex].focus = focus;
        if(alpha) as[selIndex].alpha = *alpha;
        grad.SetAlphas(as);
    }
    emit Changed();
    update();
}

/*---------------------------------------------------------*\
| Dialog                                                    |
\*---------------------------------------------------------*/
GradientEditorDialog::GradientEditorDialog(const Seq::ColorGradient& g, QWidget* parent) : QDialog(parent)
{
    setWindowTitle("Color Gradient Editor");
    linkedName = g.LibraryReferenceName;

    QVBoxLayout* main = new QVBoxLayout(this);
    canvas = new GradientCanvas(this);
    canvas->SetGradient(Seq::Settings::Get().ResolveGradient(g));
    main->addWidget(canvas);
    main->addWidget(new QLabel("Colour stops sit under the bar, alpha stops above it, diamonds set the mid-point.\n"
                               "Double-click to add a stop (or edit a colour); right-click or Delete removes one.", this));

    QFormLayout* f = new QFormLayout();
    colorBtn = new ColorButton(this);
    posSpin = new QDoubleSpinBox(this);
    posSpin->setRange(0, 100);
    posSpin->setSuffix(" %");
    focusSpin = new QDoubleSpinBox(this);
    focusSpin->setRange(0, 100);
    focusSpin->setSuffix(" %");
    alphaSpin = new QDoubleSpinBox(this);
    alphaSpin->setRange(0, 100);
    alphaSpin->setSuffix(" %");
    f->addRow("Colour", colorBtn);
    f->addRow("Location", posSpin);
    f->addRow("Mid-point", focusSpin);
    f->addRow("Opacity", alphaSpin);
    main->addLayout(f);

    linkLabel = new QLabel(this);
    main->addWidget(linkLabel);

    auto apply = [this]()
    {
        if(updating) return;
        Seq::Color c = colorBtn->GetColor();
        double a = alphaSpin->value() / 100.0;
        canvas->UpdateSelected(posSpin->value() / 100.0, focusSpin->value() / 100.0, &c, &a);
    };
    connect(posSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, apply);
    connect(focusSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, apply);
    connect(alphaSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, apply);
    connect(colorBtn, &ColorButton::ColorChanged, this, apply);
    connect(canvas, &GradientCanvas::SelectionChanged, this, &GradientEditorDialog::SyncControls);
    connect(canvas, &GradientCanvas::Changed, this, &GradientEditorDialog::Unlink);

    QHBoxLayout* tools = new QHBoxLayout();
    QPushButton* reverse = new QPushButton("Reverse", this);
    QPushButton* even = new QPushButton("Distribute evenly", this);
    QPushButton* single = new QPushButton("Single colour", this);
    tools->addWidget(reverse);
    tools->addWidget(even);
    tools->addWidget(single);
    tools->addStretch();
    main->addLayout(tools);
    connect(reverse, &QPushButton::clicked, this, [this]()
    {
        canvas->SetGradient(canvas->GetGradient().GetReverseColorGradient());
        Unlink();
    });
    connect(even, &QPushButton::clicked, this, [this]()
    {
        Seq::ColorGradient g = canvas->GetGradient();
        auto cs = g.ColorsList();
        std::stable_sort(cs.begin(), cs.end(), [](const Seq::ColorPoint& a, const Seq::ColorPoint& b) { return a.position < b.position; });
        for(size_t i = 0; i < cs.size(); i++)
        {
            cs[i].position = cs.size() > 1 ? (double)i / (cs.size() - 1) : 0.0;
            cs[i].focus = 0.5;
        }
        g.SetColors(cs);
        canvas->SetGradient(g);
        Unlink();
    });
    connect(single, &QPushButton::clicked, this, [this]()
    {
        Seq::Color c = canvas->GetGradient().GetColorAt(0);
        c.a = 255;
        if(PickColor(this, c))
        {
            canvas->SetGradient(Seq::ColorGradient(c));
            Unlink();
        }
    });

    QHBoxLayout* lib = new QHBoxLayout();
    lib->addWidget(new QLabel("Library:", this));
    library = new QComboBox(this);
    lib->addWidget(library, 1);
    QPushButton* load = new QPushButton("Load", this);
    QPushButton* link = new QPushButton("Link", this);
    QPushButton* save = new QPushButton("Save to library...", this);
    QPushButton* del = new QPushButton("Delete", this);
    link->setToolTip("Use the library gradient and stay linked: later changes to it update this effect.");
    lib->addWidget(load);
    lib->addWidget(link);
    lib->addWidget(save);
    lib->addWidget(del);
    main->addLayout(lib);

    connect(load, &QPushButton::clicked, this, [this]()
    {
        auto& L = Seq::Settings::Get().gradientLibrary;
        std::string n = library->currentText().toStdString();
        if(!L.count(n)) return;
        Seq::ColorGradient g = L[n];
        g.LibraryReferenceName.clear();
        canvas->SetGradient(g);
        Unlink();
    });
    connect(link, &QPushButton::clicked, this, [this]()
    {
        auto& L = Seq::Settings::Get().gradientLibrary;
        std::string n = library->currentText().toStdString();
        if(!L.count(n)) return;
        Seq::ColorGradient g = L[n];
        canvas->SetGradient(g);
        linkedName = n;
        UpdateLinkLabel();
    });
    connect(save, &QPushButton::clicked, this, [this]()
    {
        bool ok = false;
        QString n = QInputDialog::getText(this, "Save gradient", "Library name:", QLineEdit::Normal, library->currentText(), &ok);
        if(!ok || n.trimmed().isEmpty()) return;
        Seq::ColorGradient g = canvas->GetGradient();
        g.LibraryReferenceName.clear();
        Seq::Settings::Get().gradientLibrary[n.trimmed().toStdString()] = g;
        Seq::Settings::Get().Save();
        RefreshLibrary();
        library->setCurrentText(n.trimmed());
    });
    connect(del, &QPushButton::clicked, this, [this]()
    {
        std::string n = library->currentText().toStdString();
        if(n.empty()) return;
        if(QMessageBox::question(this, "Delete gradient", QString("Delete \"%1\" from the library?").arg(library->currentText())) != QMessageBox::Yes) return;
        Seq::Settings::Get().gradientLibrary.erase(n);
        Seq::Settings::Get().Save();
        RefreshLibrary();
    });

    QDialogButtonBox* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    main->addWidget(bb);

    RefreshLibrary();
    SyncControls();
    UpdateLinkLabel();
    resize(560, 420);
}

void GradientEditorDialog::Unlink()
{
    linkedName.clear();
    UpdateLinkLabel();
}

void GradientEditorDialog::UpdateLinkLabel()
{
    linkLabel->setText(linkedName.empty() ? QString("Not linked to the library.")
                                          : QString("Linked to library gradient \"%1\".").arg(QString::fromStdString(linkedName)));
}

void GradientEditorDialog::RefreshLibrary()
{
    library->clear();
    for(const auto& kv : Seq::Settings::Get().gradientLibrary) library->addItem(QString::fromStdString(kv.first));
}

void GradientEditorDialog::SyncControls()
{
    updating = true;
    Seq::ColorGradient g = canvas->GetGradient();
    bool isColor = canvas->selKind == GradientCanvas::Kind::Color || canvas->selKind == GradientCanvas::Kind::ColorFocus;
    bool isAlpha = canvas->selKind == GradientCanvas::Kind::Alpha || canvas->selKind == GradientCanvas::Kind::AlphaFocus;
    colorBtn->setEnabled(isColor);
    posSpin->setEnabled(isColor || isAlpha);
    focusSpin->setEnabled(isColor || isAlpha);
    alphaSpin->setEnabled(isAlpha);
    if(isColor && canvas->selIndex < (int)g.ColorsList().size())
    {
        const auto& c = g.ColorsList()[canvas->selIndex];
        colorBtn->SetColor(c.color);
        posSpin->setValue(c.position * 100);
        focusSpin->setValue(c.focus * 100);
    }
    else if(isAlpha && canvas->selIndex < (int)g.AlphasList().size())
    {
        const auto& a = g.AlphasList()[canvas->selIndex];
        alphaSpin->setValue(a.alpha * 100);
        posSpin->setValue(a.position * 100);
        focusSpin->setValue(a.focus * 100);
    }
    updating = false;
}

Seq::ColorGradient GradientEditorDialog::Result() const
{
    Seq::ColorGradient g = canvas->GetGradient();
    g.LibraryReferenceName = linkedName;
    return g;
}

bool GradientEditorDialog::Edit(QWidget* parent, Seq::ColorGradient& g)
{
    GradientEditorDialog d(g, parent);
    if(d.exec() != QDialog::Accepted) return false;
    g = d.Result();
    return true;
}

}
