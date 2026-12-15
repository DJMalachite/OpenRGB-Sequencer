#include "Dialogs.h"
#include <QApplication>
#include <map>
#include <functional>
#include <QIcon>
#include <QPixmap>
#include <QSignalBlocker>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTextStream>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <set>
#include "BeatDetect.h"
#include "Widgets.h"

namespace SeqUi
{

/*---------------------------------------------------------*\
| Sequence settings                                         |
\*---------------------------------------------------------*/
bool EditSequenceSettings(QWidget* parent, SequenceSettings& s)
{
    QDialog dlg(parent);
    dlg.setWindowTitle("Sequence Settings");
    auto* form = new QFormLayout(&dlg);

    auto* name = new QLineEdit(QString::fromStdString(s.name));
    form->addRow("Name", name);

    auto* len = new QDoubleSpinBox;
    len->setRange(1, 24 * 3600);
    len->setDecimals(3);
    len->setSuffix(" s");
    len->setValue(s.lengthMs / 1000.0);
    form->addRow("Length", len);

    auto* frame = new QSpinBox;
    frame->setRange(10, 200);
    frame->setSuffix(" ms");
    frame->setValue(s.frameMs);
    frame->setToolTip("Render and output interval (Vixen's update interval): 50 ms = 20 fps, 25 ms = 40 fps, 17 ms = 59 fps, 16 ms = 62.5 fps. Lower is smoother but slower to render.");
    form->addRow("Frame time", frame);

    auto* audioRow = new QWidget;
    auto* al = new QHBoxLayout(audioRow);
    al->setContentsMargins(0, 0, 0, 0);
    auto* audio = new QLineEdit(QString::fromStdString(s.audioPath));
    auto* browse = new QPushButton("Browse...");
    auto* clear = new QPushButton("Clear");
    al->addWidget(audio, 1);
    al->addWidget(browse);
    al->addWidget(clear);
    form->addRow("Audio", audioRow);

    auto* fit = new QPushButton("Set length from audio");
    form->addRow("", fit);

    QObject::connect(browse, &QPushButton::clicked, &dlg, [&]()
    {
        QString f = QFileDialog::getOpenFileName(&dlg, "Audio file", audio->text(),
                                                 "Audio (*.mp3 *.wav *.wma *.m4a *.aac *.flac);;All files (*.*)");
        if(!f.isEmpty()) audio->setText(f);
    });
    QObject::connect(clear, &QPushButton::clicked, &dlg, [&]() { audio->clear(); });
    QObject::connect(fit, &QPushButton::clicked, &dlg, [&]()
    {
        std::string err;
        auto a = Seq::AudioData::Load(audio->text().toStdString(), err);
        if(!a)
        {
            QMessageBox::warning(&dlg, "Audio", QString::fromStdString(err));
            return;
        }
        len->setValue(std::ceil(a->DurationMs()) / 1000.0);
    });

    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(bb);
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    dlg.resize(520, dlg.sizeHint().height());
    if(dlg.exec() != QDialog::Accepted) return false;
    s.name = name->text().toStdString();
    s.lengthMs = len->value() * 1000.0;
    s.frameMs = frame->value();
    s.audioPath = audio->text().toStdString();
    return true;
}

/*---------------------------------------------------------*\
| Layers                                                    |
\*---------------------------------------------------------*/
static const char* FilterHelp(Seq::MixFilter f)
{
    using F = Seq::MixFilter;
    switch(f)
    {
        case F::HighestValue:     return "Each colour channel takes the highest value of this layer and the layers below.";
        case F::ProportionalMix:  return "Lower layers are dimmed by this layer's brightness, then combined by highest value.";
        case F::Mask:             return "Where this layer is lit, the layers below are blacked out.";
        case F::MaskFill:         return "Where this layer is lit, it replaces the layers below.";
        case F::IntensityOverlay: return "This layer's brightness scales the layers below; its colour is ignored. Needs a lower layer.";
        case F::MultiplyColor:    return "This layer's colour subtracts from the layers below (colour filter).";
        case F::ColorChange:      return "The layers below keep their brightness but take this layer's colour. Needs a lower layer.";
        case F::LumaKey:          return "This layer shows only where the lower layers' brightness is inside the limits.";
        case F::ChromaKey:        return "This layer shows only where the lower layers match the key colour within the tolerances.";
    }
    return "";
}

nlohmann::json LayersPanel::LayersJson(const Seq::Sequence& s)
{
    nlohmann::json a = nlohmann::json::array();
    for(const auto& l : s.layers) a.push_back(l.ToJson());
    return a;
}

LayersPanel::LayersPanel(QWidget* parent) : QWidget(parent)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    v->addWidget(new QLabel("Layers (top mixes over bottom):"));
    list = new QListWidget;
    v->addWidget(list, 1);

    auto* bl = new QHBoxLayout;
    auto* add = new QPushButton("Add");
    auto* rem = new QPushButton("Remove");
    auto* up = new QPushButton("Up");
    auto* dn = new QPushButton("Down");
    bl->addWidget(add);
    bl->addWidget(rem);
    bl->addWidget(up);
    bl->addWidget(dn);
    v->addLayout(bl);

    auto* box = new QGroupBox("Layer");
    form = new QFormLayout(box);
    name = new QLineEdit;
    enabled = new QCheckBox("Enabled");
    filter = new QComboBox;
    for(const auto& n : Seq::MixFilterNames()) filter->addItem(QString::fromStdString(n));
    form->addRow("Name", name);
    form->addRow("", enabled);
    form->addRow("Mixing filter", filter);
    help = new QLabel;
    help->setWordWrap(true);
    help->setStyleSheet("color: gray;");
    form->addRow(help);

    lower = new QDoubleSpinBox;
    lower->setRange(0, 1);
    lower->setSingleStep(0.05);
    upper = new QDoubleSpinBox;
    upper->setRange(0, 1);
    upper->setSingleStep(0.05);
    keyColor = new ColorButton;
    hueTol = new QDoubleSpinBox;
    hueTol->setRange(0, 180);
    satTol = new QDoubleSpinBox;
    satTol->setRange(0, 1);
    satTol->setSingleStep(0.01);
    transparentZero = new QCheckBox("Transparent where this layer is black");
    excludeZero = new QCheckBox("Exclude zero values");
    requiresPartner = new QCheckBox("Requires mixing partner");
    form->addRow("Lower brightness", lower);
    form->addRow("Upper brightness", upper);
    form->addRow("Key colour", keyColor);
    form->addRow("Hue tolerance", hueTol);
    form->addRow("Saturation tolerance", satTol);
    form->addRow("", transparentZero);
    form->addRow("", excludeZero);
    form->addRow("", requiresPartner);
    v->addWidget(box);

    connect(list, &QListWidget::currentRowChanged, this, [this](int) { LoadCurrent(); });
    connect(add, &QPushButton::clicked, this, [this]()
    {
        if(!seq) return;
        nlohmann::json before = LayersJson(*seq);
        Seq::Layer l;
        l.id = Seq::NewId();
        l.name = "Layer " + std::to_string(seq->layers.size());
        int idx = CurrentIndex();
        int at = idx < 0 ? (int)seq->layers.size() : idx + 1;
        seq->layers.insert(seq->layers.begin() + at, l);
        Refresh();
        list->setCurrentRow((int)seq->layers.size() - 1 - at);
        if(onChanged) onChanged("Add layer", before);
    });
    connect(rem, &QPushButton::clicked, this, [this]()
    {
        int idx = CurrentIndex();
        if(!seq || idx < 0 || seq->layers[idx].isDefault) return;
        nlohmann::json before = LayersJson(*seq);
        /* effects keep the id; an unknown layer composes as the default layer, */
        /* so undoing the removal restores them exactly                         */
        seq->layers.erase(seq->layers.begin() + idx);
        Refresh();
        if(onChanged) onChanged("Remove layer", before);
    });
    auto move = [this](int d)
    {
        int idx = CurrentIndex();
        if(!seq || idx < 0) return;
        int to = idx + d;
        if(seq->layers[idx].isDefault || to < 1 || to >= (int)seq->layers.size()) return;
        nlohmann::json before = LayersJson(*seq);
        std::swap(seq->layers[idx], seq->layers[to]);
        Refresh();
        list->setCurrentRow((int)seq->layers.size() - 1 - to);
        if(onChanged) onChanged("Reorder layers", before);
    };
    connect(up, &QPushButton::clicked, this, [move]() { move(1); });
    connect(dn, &QPushButton::clicked, this, [move]() { move(-1); });

    connect(name, &QLineEdit::editingFinished, this, [this]()
    {
        std::string n = name->text().toStdString();
        Apply("Rename layer", [n](Seq::Layer& l) { l.name = n; });
    });
    connect(enabled, &QCheckBox::toggled, this, [this](bool b) { Apply("Toggle layer", [b](Seq::Layer& l) { l.enabled = b; }); });
    connect(filter, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i)
    {
        Apply("Mixing filter", [i](Seq::Layer& l) { l.filter = (Seq::MixFilter)i; });
        UpdateParamVisibility();
    });
    connect(lower, &QDoubleSpinBox::valueChanged, this, [this](double d) { Apply("Layer setting", [d](Seq::Layer& l) { l.params.lowerLimit = d; }); });
    connect(upper, &QDoubleSpinBox::valueChanged, this, [this](double d) { Apply("Layer setting", [d](Seq::Layer& l) { l.params.upperLimit = d; }); });
    connect(hueTol, &QDoubleSpinBox::valueChanged, this, [this](double d) { Apply("Layer setting", [d](Seq::Layer& l) { l.params.hueTolerance = d; }); });
    connect(satTol, &QDoubleSpinBox::valueChanged, this, [this](double d) { Apply("Layer setting", [d](Seq::Layer& l) { l.params.saturationTolerance = d; }); });
    connect(keyColor, &ColorButton::ColorChanged, this, [this](Seq::Color c)
    {
        Apply("Layer setting", [c](Seq::Layer& l)
        {
            l.params.keyColor = c;
            l.params.keyHue = c.GetHue();
            l.params.keySaturation = std::round(Seq::HSV::FromRGB(c).S * 100.0) / 100.0;
        });
    });
    connect(transparentZero, &QCheckBox::toggled, this, [this](bool b) { Apply("Layer setting", [b](Seq::Layer& l) { l.params.transparentOnZeroBrightness = b; }); });
    connect(excludeZero, &QCheckBox::toggled, this, [this](bool b) { Apply("Layer setting", [b](Seq::Layer& l) { l.params.excludeZeroValues = b; }); });
    connect(requiresPartner, &QCheckBox::toggled, this, [this](bool b) { Apply("Layer setting", [b](Seq::Layer& l) { l.params.requiresMixingPartner = b; }); });
}

void LayersPanel::SetSequence(Seq::SequencePtr s)
{
    seq = std::move(s);
    Refresh();
}

void LayersPanel::Refresh()
{
    int keep = list->currentRow();
    loading = true;
    list->clear();
    if(seq)
    {
        for(int i = (int)seq->layers.size() - 1; i >= 0; i--)
        {
            const Seq::Layer& l = seq->layers[i];
            QString t = QString::fromStdString(l.name);
            if(l.isDefault) t += "  (default)";
            else t += QString("  [%1]").arg(Seq::MixFilterName(l.filter));
            if(!l.enabled) t += "  - off";
            list->addItem(t);
        }
    }
    loading = false;
    list->setCurrentRow(std::clamp(keep, 0, list->count() - 1));
    LoadCurrent();
}

int LayersPanel::CurrentIndex() const
{
    if(!seq) return -1;
    int r = list->currentRow();
    if(r < 0) return -1;
    return (int)seq->layers.size() - 1 - r;
}

void LayersPanel::LoadCurrent()
{
    if(loading) return;
    int idx = CurrentIndex();
    bool ok = idx >= 0 && idx < (int)seq->layers.size();
    for(QWidget* w : std::initializer_list<QWidget*>{name, enabled, filter, lower, upper, keyColor, hueTol, satTol, transparentZero, excludeZero, requiresPartner}) w->setEnabled(ok);
    if(!ok) return;
    const Seq::Layer& l = seq->layers[idx];
    loading = true;
    name->setText(QString::fromStdString(l.name));
    enabled->setChecked(l.enabled);
    filter->setCurrentIndex((int)l.filter);
    filter->setEnabled(!l.isDefault);
    enabled->setEnabled(!l.isDefault);
    lower->setValue(l.params.lowerLimit);
    upper->setValue(l.params.upperLimit);
    keyColor->SetColor(l.params.keyColor);
    hueTol->setValue(l.params.hueTolerance);
    satTol->setValue(l.params.saturationTolerance);
    transparentZero->setChecked(l.params.transparentOnZeroBrightness);
    excludeZero->setChecked(l.params.excludeZeroValues);
    requiresPartner->setChecked(l.params.requiresMixingPartner);
    loading = false;
    UpdateParamVisibility();
}

void LayersPanel::UpdateParamVisibility()
{
    using F = Seq::MixFilter;
    F f = (F)filter->currentIndex();
    help->setText(FilterHelp(f));
    auto show = [this](QWidget* w, bool s)
    {
        w->setVisible(s);
        if(QWidget* lab = form->labelForField(w)) lab->setVisible(s);
    };
    bool key = f == F::LumaKey || f == F::ChromaKey;
    show(lower, key);
    show(upper, key);
    show(keyColor, f == F::ChromaKey);
    show(hueTol, f == F::ChromaKey);
    show(satTol, f == F::ChromaKey);
    show(transparentZero, f == F::ChromaKey);
    show(excludeZero, f == F::MaskFill);
    show(requiresPartner, f == F::MaskFill);
}

void LayersPanel::Apply(const QString& label, const std::function<void(Seq::Layer&)>& fn)
{
    if(loading || !seq) return;
    int idx = CurrentIndex();
    if(idx < 0) return;
    nlohmann::json before = LayersJson(*seq);
    fn(seq->layers[idx]);
    if(LayersJson(*seq) == before) return;
    int row = list->currentRow();
    Refresh();
    list->setCurrentRow(row);
    if(onChanged) onChanged(label, before);
}

/*---------------------------------------------------------*\
| Marks                                                     |
\*---------------------------------------------------------*/
static nlohmann::json AllMarksJson(const Seq::Sequence& s)
{
    nlohmann::json a = nlohmann::json::array();
    for(const auto& m : s.markCollections) a.push_back(m.ToJson());
    return a;
}

MarksPanel::MarksPanel(QWidget* parent) : QWidget(parent)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    v->addWidget(new QLabel("Mark collections (selected = tap target, key T):"));
    list = new QListWidget;
    v->addWidget(list, 1);

    auto* bl = new QHBoxLayout;
    auto* add = new QPushButton("Add");
    auto* rem = new QPushButton("Remove");
    auto* tools = new QToolButton;
    tools->setText("Tools");
    tools->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(tools);
    menu->addAction("Beat grid from BPM...", this, [this]() { BeatGridDialog(); });
    menu->addAction("Detect beats and bars from audio...", this, [this]() { DetectBeatsDialog(); });
    menu->addAction("Detect onsets from audio...", this, [this]() { DetectOnsetsDialog(); });
    menu->addSeparator();
    menu->addAction("Shift marks...", this, [this]() { ShiftMarks(); });
    menu->addAction("Clear marks", this, [this]()
    {
        if(QMessageBox::question(this, "Clear marks", "Remove every mark in this collection?") != QMessageBox::Yes) return;
        Apply("Clear marks", [](Seq::MarkCollection& m) { m.marks.clear(); });
    });
    menu->addSeparator();
    menu->addAction("Import Audacity labels...", this, [this]() { ImportLabels(); });
    menu->addAction("Export Audacity labels...", this, [this]() { ExportLabels(); });
    tools->setMenu(menu);
    bl->addWidget(add);
    bl->addWidget(rem);
    bl->addWidget(tools);
    v->addLayout(bl);

    auto* box = new QGroupBox("Collection");
    auto* form = new QFormLayout(box);
    name = new QLineEdit;
    color = new ColorButton;
    type = new QComboBox;
    type->addItems({"Generic", "Phoneme", "Word", "Phrase"});
    visible = new QCheckBox("Visible");
    locked = new QCheckBox("Locked");
    showGrid = new QCheckBox("Show grid lines");
    showBar = new QCheckBox("Show mark bar");
    lineWidth = new QSpinBox;
    lineWidth->setRange(1, 5);
    count = new QLabel;
    form->addRow("Name", name);
    form->addRow("Colour", color);
    form->addRow("Type", type);
    form->addRow("", visible);
    form->addRow("", locked);
    form->addRow("", showGrid);
    form->addRow("", showBar);
    form->addRow("Line width", lineWidth);
    form->addRow("Marks", count);
    v->addWidget(box);

    connect(list, &QListWidget::currentRowChanged, this, [this](int)
    {
        LoadCurrent();
        Seq::MarkCollection* mc = Current();
        if(mc && onActiveChanged && !loading) onActiveChanged(mc->id);
    });
    connect(add, &QPushButton::clicked, this, [this]() { AddCollection(); });
    connect(rem, &QPushButton::clicked, this, [this]() { RemoveCollection(); });
    connect(name, &QLineEdit::editingFinished, this, [this]()
    {
        std::string n = name->text().toStdString();
        Apply("Rename marks", [n](Seq::MarkCollection& m) { m.name = n; });
    });
    connect(color, &ColorButton::ColorChanged, this, [this](Seq::Color c) { Apply("Mark colour", [c](Seq::MarkCollection& m) { m.color = c; }); });
    connect(type, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i)
    {
        Apply("Mark type", [i](Seq::MarkCollection& m) { m.type = (Seq::MarkCollectionType)i; });
    });
    connect(visible, &QCheckBox::toggled, this, [this](bool b) { Apply("Mark visibility", [b](Seq::MarkCollection& m) { m.visible = b; }); });
    connect(locked, &QCheckBox::toggled, this, [this](bool b) { Apply("Lock marks", [b](Seq::MarkCollection& m) { m.locked = b; }); });
    connect(showGrid, &QCheckBox::toggled, this, [this](bool b) { Apply("Mark grid", [b](Seq::MarkCollection& m) { m.showGrid = b; }); });
    connect(showBar, &QCheckBox::toggled, this, [this](bool b) { Apply("Mark bar", [b](Seq::MarkCollection& m) { m.showMarkBar = b; }); });
    connect(lineWidth, qOverload<int>(&QSpinBox::valueChanged), this, [this](int w) { Apply("Mark line width", [w](Seq::MarkCollection& m) { m.lineWidth = w; }); });
}

void MarksPanel::SetSequence(Seq::SequencePtr s)
{
    seq = std::move(s);
    Refresh();
}

void MarksPanel::Refresh()
{
    std::string keep = Current() ? Current()->id : std::string();
    loading = true;
    list->clear();
    int sel = 0;
    if(seq)
    {
        for(size_t i = 0; i < seq->markCollections.size(); i++)
        {
            const auto& m = seq->markCollections[i];
            auto* it = new QListWidgetItem(QString("%1  (%2)").arg(QString::fromStdString(m.name)).arg(m.marks.size()));
            QPixmap sw(10, 10);
            sw.fill(ToQ(m.color));
            it->setIcon(QIcon(sw));
            list->addItem(it);
            if(m.id == keep) sel = (int)i;
        }
    }
    list->setCurrentRow(list->count() ? sel : -1);
    loading = false;
    LoadCurrent();
}

void MarksPanel::SetActive(const std::string& id)
{
    if(!seq) return;
    for(size_t i = 0; i < seq->markCollections.size(); i++)
    {
        if(seq->markCollections[i].id == id && list->currentRow() != (int)i)
        {
            loading = true;
            list->setCurrentRow((int)i);
            loading = false;
            LoadCurrent();
        }
    }
}

Seq::MarkCollection* MarksPanel::Current()
{
    if(!seq) return nullptr;
    int r = list->currentRow();
    if(r < 0 || r >= (int)seq->markCollections.size()) return nullptr;
    return &seq->markCollections[r];
}

void MarksPanel::LoadCurrent()
{
    if(loading) return;
    Seq::MarkCollection* m = Current();
    for(QWidget* w : std::initializer_list<QWidget*>{name, color, type, visible, locked, showGrid, showBar, lineWidth}) w->setEnabled(m != nullptr);
    if(!m)
    {
        count->setText("-");
        return;
    }
    loading = true;
    name->setText(QString::fromStdString(m->name));
    color->SetColor(m->color);
    type->setCurrentIndex((int)m->type);
    visible->setChecked(m->visible);
    locked->setChecked(m->locked);
    showGrid->setChecked(m->showGrid);
    showBar->setChecked(m->showMarkBar);
    lineWidth->setValue(m->lineWidth);
    count->setText(QString::number(m->marks.size()));
    loading = false;
}

void MarksPanel::Apply(const QString& label, const std::function<void(Seq::MarkCollection&)>& fn)
{
    if(loading || !seq) return;
    Seq::MarkCollection* m = Current();
    if(!m) return;
    nlohmann::json before = AllMarksJson(*seq);
    fn(*m);
    m->Sort();
    if(AllMarksJson(*seq) == before) return;
    Refresh();
    if(onChanged) onChanged(label, before);
}

void MarksPanel::AddCollection()
{
    if(!seq) return;
    static const Seq::Color palette[] = {Seq::Colors::Yellow, Seq::Colors::Cyan, Seq::Colors::Magenta, Seq::Colors::Lime,
                                         Seq::Colors::Orange, Seq::Colors::Red, Seq::Colors::DodgerBlue, Seq::Colors::White};
    nlohmann::json before = AllMarksJson(*seq);
    Seq::MarkCollection m;
    m.id = Seq::NewId();
    m.name = "Marks " + std::to_string(seq->markCollections.size() + 1);
    m.color = palette[seq->markCollections.size() % 8];
    seq->markCollections.push_back(m);
    Refresh();
    list->setCurrentRow((int)seq->markCollections.size() - 1);
    if(onChanged) onChanged("Add mark collection", before);
}

void MarksPanel::RemoveCollection()
{
    if(!seq) return;
    int r = list->currentRow();
    if(r < 0 || r >= (int)seq->markCollections.size()) return;
    if(!seq->markCollections[r].marks.empty() &&
       QMessageBox::question(this, "Remove", "Remove this collection and its marks?") != QMessageBox::Yes) return;
    nlohmann::json before = AllMarksJson(*seq);
    seq->markCollections.erase(seq->markCollections.begin() + r);
    Refresh();
    if(onChanged) onChanged("Remove mark collection", before);
}

static Seq::AudioPtr NeedAudio(QWidget* parent, Seq::Engine* engine)
{
    Seq::AudioPtr a = engine ? engine->player().Audio() : nullptr;
    if(!a || a->mono.empty())
    {
        QMessageBox::information(parent, "Audio", "Load an audio file in Sequence Settings first.");
        return nullptr;
    }
    return a;
}

void MarksPanel::BeatGridDialog()
{
    if(!seq || !Current()) return;
    QDialog dlg(this);
    dlg.setWindowTitle("Beat Grid");
    auto* form = new QFormLayout(&dlg);
    auto* bpm = new QDoubleSpinBox;
    bpm->setRange(10, 400);
    bpm->setDecimals(2);
    bpm->setValue(120);
    auto* offset = new QDoubleSpinBox;
    offset->setRange(0, 24 * 3600);
    offset->setDecimals(3);
    offset->setSuffix(" s");
    offset->setValue(cursorMs ? cursorMs() / 1000.0 : 0);
    auto* every = new QSpinBox;
    every->setRange(1, 64);
    every->setValue(1);
    every->setToolTip("1 = every beat, 4 = every bar in 4/4");
    auto* from = new QDoubleSpinBox;
    auto* to = new QDoubleSpinBox;
    for(auto* d : {from, to})
    {
        d->setRange(0, 24 * 3600);
        d->setDecimals(3);
        d->setSuffix(" s");
    }
    auto sel = timeSelection ? timeSelection() : std::pair<double,double>{0, 0};
    from->setValue(sel.second > sel.first ? sel.first / 1000.0 : 0);
    to->setValue(sel.second > sel.first ? sel.second / 1000.0 : seq->lengthMs / 1000.0);
    auto* replace = new QCheckBox("Replace existing marks");
    replace->setChecked(true);
    form->addRow("Tempo (BPM)", bpm);
    form->addRow("First beat at", offset);
    form->addRow("Mark every n beats", every);
    form->addRow("From", from);
    form->addRow("To", to);
    form->addRow("", replace);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if(dlg.exec() != QDialog::Accepted) return;
    std::vector<double> ts = Seq::BeatGrid(bpm->value(), offset->value() * 1000.0, from->value() * 1000.0, to->value() * 1000.0, every->value());
    bool rep = replace->isChecked();
    double f0 = from->value() * 1000.0, f1 = to->value() * 1000.0;
    Apply("Beat grid", [&](Seq::MarkCollection& m)
    {
        if(rep) m.marks.erase(std::remove_if(m.marks.begin(), m.marks.end(), [&](const Seq::Mark& k) { return k.startMs >= f0 && k.startMs <= f1; }), m.marks.end());
        for(double t : ts) m.marks.push_back({t, 0, std::string()});
    });
}

void MarksPanel::DetectBeatsDialog()
{
    if(!seq) return;
    Seq::AudioPtr a = NeedAudio(this, engine);
    if(!a) return;
    QDialog dlg(this);
    dlg.setWindowTitle("Detect Beats and Bars");
    auto* form = new QFormLayout(&dlg);
    auto* minB = new QDoubleSpinBox;
    minB->setRange(30, 300);
    minB->setValue(70);
    auto* maxB = new QDoubleSpinBox;
    maxB->setRange(40, 400);
    maxB->setValue(180);
    auto* bpb = new QSpinBox;
    bpb->setRange(1, 16);
    bpb->setValue(4);
    auto* beats = new QCheckBox("Create a Beats collection");
    beats->setChecked(true);
    auto* bars = new QCheckBox("Create a Bars collection");
    bars->setChecked(true);
    form->addRow("Min BPM", minB);
    form->addRow("Max BPM", maxB);
    form->addRow("Beats per bar", bpb);
    form->addRow("", beats);
    form->addRow("", bars);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if(dlg.exec() != QDialog::Accepted) return;

    QApplication::setOverrideCursor(Qt::WaitCursor);
    Seq::BeatResult r = Seq::DetectBeats(*a, minB->value(), maxB->value(), bpb->value());
    QApplication::restoreOverrideCursor();
    if(r.bpm <= 0)
    {
        QMessageBox::information(this, "Beats", "No steady tempo was found.");
        return;
    }
    nlohmann::json before = AllMarksJson(*seq);
    auto make = [&](const std::string& nm, Seq::Color c, const std::vector<double>& ts)
    {
        Seq::MarkCollection m;
        m.id = Seq::NewId();
        m.name = nm;
        m.color = c;
        for(double t : ts) m.marks.push_back({t, 0, std::string()});
        seq->markCollections.push_back(m);
    };
    QString bpmS = QString::number(r.bpm, 'f', 1);
    if(beats->isChecked()) make(("Beats " + bpmS + " BPM").toStdString(), Seq::Colors::Yellow, r.beats);
    if(bars->isChecked()) make(("Bars " + bpmS + " BPM").toStdString(), Seq::Colors::Orange, r.bars);
    Refresh();
    list->setCurrentRow((int)seq->markCollections.size() - 1);
    if(onChanged) onChanged("Detect beats", before);
    QMessageBox::information(this, "Beats", QString("Estimated tempo %1 BPM, %2 beats.").arg(bpmS).arg(r.beats.size()));
}

void MarksPanel::DetectOnsetsDialog()
{
    if(!seq) return;
    Seq::AudioPtr a = NeedAudio(this, engine);
    if(!a) return;
    QDialog dlg(this);
    dlg.setWindowTitle("Detect Onsets");
    auto* form = new QFormLayout(&dlg);
    auto* sens = new QDoubleSpinBox;
    sens->setRange(0, 1);
    sens->setSingleStep(0.05);
    sens->setValue(0.5);
    auto* gap = new QSpinBox;
    gap->setRange(10, 2000);
    gap->setValue(120);
    gap->setSuffix(" ms");
    auto* band = new QComboBox;
    band->addItems({"Full range", "Bass (20-150 Hz)", "Mids (150-2000 Hz)", "Highs (2000+ Hz)"});
    form->addRow("Sensitivity", sens);
    form->addRow("Minimum gap", gap);
    form->addRow("Band", band);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if(dlg.exec() != QDialog::Accepted) return;
    Seq::OnsetOptions o;
    o.sensitivity = sens->value();
    o.minGapMs = gap->value();
    static const double lo[] = {0, 20, 150, 2000}, hi[] = {0, 150, 2000, 0};
    o.lowHz = lo[band->currentIndex()];
    o.highHz = hi[band->currentIndex()];
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::vector<double> ts = Seq::DetectOnsets(*a, o);
    QApplication::restoreOverrideCursor();
    nlohmann::json before = AllMarksJson(*seq);
    Seq::MarkCollection m;
    m.id = Seq::NewId();
    m.name = ("Onsets - " + band->currentText()).toStdString();
    m.color = Seq::Colors::Cyan;
    for(double t : ts) m.marks.push_back({t, 0, std::string()});
    seq->markCollections.push_back(m);
    Refresh();
    list->setCurrentRow((int)seq->markCollections.size() - 1);
    if(onChanged) onChanged("Detect onsets", before);
}

void MarksPanel::ShiftMarks()
{
    if(!Current()) return;
    bool ok = false;
    double d = QInputDialog::getDouble(this, "Shift marks", "Shift by (ms, negative = earlier):", 0, -3600000, 3600000, 0, &ok);
    if(!ok || d == 0) return;
    Apply("Shift marks", [d](Seq::MarkCollection& m)
    {
        for(auto& k : m.marks) k.startMs = std::max(0.0, k.startMs + d);
    });
}

void MarksPanel::ImportLabels()
{
    if(!seq) return;
    QString f = QFileDialog::getOpenFileName(this, "Import Audacity labels", QString(), "Label files (*.txt);;All files (*.*)");
    if(f.isEmpty()) return;
    QFile file(f);
    if(!file.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    QTextStream in(&file);
    Seq::MarkCollection m;
    m.id = Seq::NewId();
    m.name = QFileInfo(f).completeBaseName().toStdString();
    m.color = Seq::Colors::Lime;
    while(!in.atEnd())
    {
        QString line = in.readLine();
        if(line.startsWith('\\')) continue;     /* spectral selection lines */
        QStringList p = line.split('\t');
        if(p.size() < 2) continue;
        bool ok1 = false, ok2 = false;
        double s = p[0].toDouble(&ok1), e = p[1].toDouble(&ok2);
        if(!ok1 || !ok2) continue;
        Seq::Mark k;
        k.startMs = s * 1000.0;
        k.durationMs = std::max(0.0, (e - s) * 1000.0);
        if(p.size() > 2) k.text = p.mid(2).join('\t').toStdString();
        m.marks.push_back(k);
    }
    m.Sort();
    nlohmann::json before = AllMarksJson(*seq);
    seq->markCollections.push_back(m);
    Refresh();
    list->setCurrentRow((int)seq->markCollections.size() - 1);
    if(onChanged) onChanged("Import labels", before);
}

void MarksPanel::ExportLabels()
{
    Seq::MarkCollection* m = Current();
    if(!m) return;
    QString f = QFileDialog::getSaveFileName(this, "Export Audacity labels", QString::fromStdString(m->name) + ".txt", "Label files (*.txt)");
    if(f.isEmpty()) return;
    QFile file(f);
    if(!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) return;
    QTextStream out(&file);
    for(const auto& k : m->marks)
    {
        out << QString::number(k.startMs / 1000.0, 'f', 6) << '\t'
            << QString::number((k.startMs + k.durationMs) / 1000.0, 'f', 6) << '\t'
            << QString::fromStdString(k.text) << '\n';
    }
}

/*---------------------------------------------------------*\
| Display setup                                             |
\*---------------------------------------------------------*/
namespace
{

QString OrientationLabel(Seq::NodeOrientation o)
{
    switch(o)
    {
        case Seq::NodeOrientation::Horizontal: return "Horizontal";
        case Seq::NodeOrientation::Vertical:   return "Vertical";
        default:                               return "Default";
    }
}

/*---------------------------------------------------------*\
| State definitions editor (Vixen's State property setup)   |
\*---------------------------------------------------------*/
class StatesDialog : public QDialog
{
public:
    StatesDialog(QWidget* parent, Seq::TreePtr t, std::vector<Seq::StateDefinitionDef>& s,
                 std::function<QString(const std::string&)> nameOf)
        : QDialog(parent), tree(t), states(s), NameOf(std::move(nameOf))
    {
        setWindowTitle("States");
        resize(820, 560);
        auto* v = new QVBoxLayout(this);
        auto* help = new QLabel("A State definition belongs to an element (the prop) and holds named items, each a colour and a set of "
                                "elements. Items sharing a name light together. The State effect, placed on the prop, lights them.");
        help->setWordWrap(true);
        v->addWidget(help);

        auto* top = new QHBoxLayout;
        defs = new QComboBox;
        auto* newD = new QPushButton("New");
        auto* renD = new QPushButton("Rename");
        auto* delD = new QPushButton("Delete");
        top->addWidget(new QLabel("Definition:"));
        top->addWidget(defs, 1);
        top->addWidget(newD);
        top->addWidget(renD);
        top->addWidget(delD);
        v->addLayout(top);
        auto* ownRow = new QHBoxLayout;
        owner = new QComboBox;
        ownRow->addWidget(new QLabel("Owner element:"));
        ownRow->addWidget(owner, 1);
        v->addLayout(ownRow);

        auto* split = new QSplitter;
        auto* left = new QWidget;
        auto* ll = new QVBoxLayout(left);
        ll->setContentsMargins(0, 0, 0, 0);
        ll->addWidget(new QLabel("Items"));
        items = new QListWidget;
        ll->addWidget(items, 1);
        auto* ib = new QHBoxLayout;
        auto* addI = new QPushButton("Add");
        auto* renI = new QPushButton("Rename");
        colour = new ColorButton;
        auto* delI = new QPushButton("Remove");
        auto* upI = new QPushButton("Up");
        auto* dnI = new QPushButton("Down");
        for(QWidget* w : std::initializer_list<QWidget*>{addI, renI, colour, delI, upI, dnI}) ib->addWidget(w);
        ll->addLayout(ib);
        split->addWidget(left);
        auto* right = new QWidget;
        auto* rl = new QVBoxLayout(right);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->addWidget(new QLabel("Elements lit by the selected item"));
        nodes = new QTreeWidget;
        nodes->setHeaderHidden(true);
        rl->addWidget(nodes, 1);
        split->addWidget(right);
        v->addWidget(split, 1);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        v->addWidget(bb);
        connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);

        /* owner choices: every non-leaf node */
        std::function<void(const std::string&, int)> addOwner = [&](const std::string& id, int depth)
        {
            const Seq::ElementNode* n = tree ? tree->Find(id) : nullptr;
            if(!n || n->isLeaf) return;
            owner->addItem(QString(depth * 2, ' ') + NameOf(id), QString::fromStdString(id));
            for(const auto& c : n->children) addOwner(c, depth + 1);
        };
        if(tree) for(const auto& r : tree->roots) addOwner(r, 0);

        BuildNodeTree();
        FillDefs(0);

        connect(defs, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { FillDef(); });
        connect(owner, QOverload<int>::of(&QComboBox::activated), this, [this](int i)
        {
            if(auto* d = Def()) d->owner = owner->itemData(i).toString().toStdString();
        });
        connect(newD, &QPushButton::clicked, this, [this]()
        {
            bool ok = false;
            QString name = QInputDialog::getText(this, "New State", "Name:", QLineEdit::Normal, "State", &ok);
            if(!ok || name.isEmpty()) return;
            Seq::StateDefinitionDef d;
            d.id = Seq::NewId();
            d.name = name.toStdString();
            if(owner->count()) d.owner = owner->itemData(std::max(0, owner->currentIndex())).toString().toStdString();
            states.push_back(d);
            FillDefs((int)states.size() - 1);
        });
        connect(renD, &QPushButton::clicked, this, [this]()
        {
            auto* d = Def();
            if(!d) return;
            bool ok = false;
            QString name = QInputDialog::getText(this, "Rename State", "Name:", QLineEdit::Normal, QString::fromStdString(d->name), &ok);
            if(ok && !name.isEmpty()) { d->name = name.toStdString(); FillDefs(defs->currentIndex()); }
        });
        connect(delD, &QPushButton::clicked, this, [this]()
        {
            int i = defs->currentIndex();
            if(i < 0 || i >= (int)states.size()) return;
            states.erase(states.begin() + i);
            FillDefs(std::max(0, i - 1));
        });
        connect(addI, &QPushButton::clicked, this, [this]()
        {
            auto* d = Def();
            if(!d) return;
            bool ok = false;
            QString name = QInputDialog::getText(this, "New item", "Name:", QLineEdit::Normal,
                                                 QString("State %1").arg(d->items.size() + 1), &ok);
            if(!ok || name.isEmpty()) return;
            Seq::StateItemDef it;
            it.id = Seq::NewId();
            it.name = name.toStdString();
            d->items.push_back(it);
            FillItems((int)d->items.size() - 1);
        });
        connect(renI, &QPushButton::clicked, this, [this]()
        {
            auto* it = Item();
            if(!it) return;
            bool ok = false;
            QString name = QInputDialog::getText(this, "Rename item", "Name:", QLineEdit::Normal, QString::fromStdString(it->name), &ok);
            if(ok && !name.isEmpty()) { it->name = name.toStdString(); FillItems(items->currentRow()); }
        });
        connect(colour, &ColorButton::ColorChanged, this, [this](Seq::Color c)
        {
            if(auto* it = Item()) { it->argb = c.ToArgb(); FillItems(items->currentRow()); }
        });
        connect(delI, &QPushButton::clicked, this, [this]()
        {
            auto* d = Def();
            int r = items->currentRow();
            if(!d || r < 0 || r >= (int)d->items.size()) return;
            d->items.erase(d->items.begin() + r);
            FillItems(std::max(0, r - 1));
        });
        auto move = [this](int dir)
        {
            auto* d = Def();
            int r = items->currentRow(), n = r + dir;
            if(!d || r < 0 || n < 0 || n >= (int)d->items.size()) return;
            std::swap(d->items[r], d->items[n]);
            FillItems(n);
        };
        connect(upI, &QPushButton::clicked, this, [move]() { move(-1); });
        connect(dnI, &QPushButton::clicked, this, [move]() { move(1); });
        connect(items, &QListWidget::currentRowChanged, this, [this](int) { FillNodes(); });
        connect(nodes, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* w, int)
        {
            if(filling) return;
            auto* it = Item();
            if(!it) return;
            std::string id = w->data(0, Qt::UserRole).toString().toStdString();
            auto f = std::find(it->nodes.begin(), it->nodes.end(), id);
            bool on = w->checkState(0) == Qt::Checked;
            if(on && f == it->nodes.end()) it->nodes.push_back(id);
            if(!on && f != it->nodes.end()) it->nodes.erase(f);
            FillItems(items->currentRow(), false);
        });
    }

private:
    Seq::TreePtr                            tree;
    std::vector<Seq::StateDefinitionDef>&   states;
    std::function<QString(const std::string&)> NameOf;
    QComboBox*      defs;
    QComboBox*      owner;
    QListWidget*    items;
    ColorButton*    colour;
    QTreeWidget*    nodes;
    std::map<std::string, QTreeWidgetItem*> nodeItems;
    bool            filling = false;

    Seq::StateDefinitionDef* Def()
    {
        int i = defs->currentIndex();
        return i >= 0 && i < (int)states.size() ? &states[i] : nullptr;
    }
    Seq::StateItemDef* Item()
    {
        auto* d = Def();
        int r = items->currentRow();
        return d && r >= 0 && r < (int)d->items.size() ? &d->items[r] : nullptr;
    }

    void BuildNodeTree()
    {
        /* elements down to zones; single LEDs are listed too, but collapsed */
        std::function<void(QTreeWidgetItem*, const std::string&)> add = [&](QTreeWidgetItem* parent, const std::string& id)
        {
            const Seq::ElementNode* n = tree->Find(id);
            if(!n) return;
            auto* w = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(nodes);
            w->setText(0, NameOf(id));
            w->setData(0, Qt::UserRole, QString::fromStdString(id));
            w->setFlags(w->flags() | Qt::ItemIsUserCheckable);
            w->setCheckState(0, Qt::Unchecked);
            nodeItems[id] = w;
            for(const auto& c : n->children) add(w, c);
        };
        if(tree) for(const auto& r : tree->roots) add(nullptr, r);
        if(nodes->topLevelItemCount()) nodes->topLevelItem(0)->setExpanded(true);
    }

    void FillDefs(int select)
    {
        QSignalBlocker b(defs);
        defs->clear();
        for(const auto& d : states) defs->addItem(QString::fromStdString(d.name));
        defs->setCurrentIndex(std::min(select, defs->count() - 1));
        FillDef();
    }

    void FillDef()
    {
        auto* d = Def();
        owner->setEnabled(d != nullptr);
        if(d)
        {
            int oi = owner->findData(QString::fromStdString(d->owner));
            owner->setCurrentIndex(oi);
        }
        FillItems(0);
    }

    void FillItems(int select, bool refreshNodes = true)
    {
        auto* d = Def();
        {
            QSignalBlocker b(items);
            items->clear();
            if(d)
            {
                for(const auto& it : d->items)
                {
                    auto* w = new QListWidgetItem(QString("%1  (%2 elements)").arg(QString::fromStdString(it.name)).arg(it.nodes.size()));
                    QPixmap px(14, 14);
                    px.fill(QColor::fromRgba(it.argb));
                    w->setIcon(QIcon(px));
                    items->addItem(w);
                }
            }
            if(items->count()) items->setCurrentRow(std::clamp(select, 0, items->count() - 1));
        }
        if(auto* it = Item())
        {
            QSignalBlocker b(colour);
            colour->SetColor(Seq::Color::FromArgbUnchecked(it->argb));
        }
        if(refreshNodes) FillNodes();
    }

    void FillNodes()
    {
        filling = true;
        auto* it = Item();
        nodes->setEnabled(it != nullptr);
        for(auto& kv : nodeItems) kv.second->setCheckState(0, Qt::Unchecked);
        if(it)
        {
            for(const auto& id : it->nodes)
            {
                auto f = nodeItems.find(id);
                if(f == nodeItems.end()) continue;
                f->second->setCheckState(0, Qt::Checked);
                for(QTreeWidgetItem* p = f->second->parent(); p; p = p->parent()) p->setExpanded(true);
            }
        }
        filling = false;
    }
};

class DisplaySetup : public QDialog
{
public:
    DisplaySetup(QWidget* parent, Seq::TreePtr t, Seq::DisplayConfig& c) : QDialog(parent), tree(std::move(t)), cfg(c)
    {
        setWindowTitle("Display Setup");
        resize(900, 600);
        auto* v = new QVBoxLayout(this);
        auto* help = new QLabel("Build groups from devices, zones, rows and LEDs (Vixen's element groups). "
                                "Double-click a name to rename it. Orientation sets how pixel effects read strings. "
                                "Arrange devices and zones in the Preview tab with Layout mode.");
        help->setWordWrap(true);
        v->addWidget(help);

        auto* split = new QSplitter;
        v->addWidget(split, 1);

        /* left: elements */
        auto* left = new QWidget;
        auto* ll = new QVBoxLayout(left);
        ll->setContentsMargins(0, 0, 0, 0);
        ll->addWidget(new QLabel("Elements"));
        elements = new QTreeWidget;
        elements->setHeaderLabels({"Name", "Orientation", "LEDs"});
        elements->setSelectionMode(QAbstractItemView::ExtendedSelection);
        elements->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        ll->addWidget(elements, 1);
        auto* ol = new QHBoxLayout;
        orient = new QComboBox;
        orient->addItems({"Default", "Horizontal", "Vertical"});
        auto* setOrient = new QPushButton("Set orientation");
        ol->addWidget(new QLabel("Orientation:"));
        ol->addWidget(orient);
        ol->addWidget(setOrient);
        ll->addLayout(ol);
        split->addWidget(left);

        /* right: groups */
        auto* right = new QWidget;
        auto* rl = new QVBoxLayout(right);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->addWidget(new QLabel("Groups"));
        groups = new QTreeWidget;
        groups->setHeaderLabels({"Group / member"});
        rl->addWidget(groups, 1);
        auto* gb = new QHBoxLayout;
        auto* newG = new QPushButton("New group");
        auto* addTo = new QPushButton("Add selected →");
        auto* remove = new QPushButton("Remove");
        auto* up = new QPushButton("Up");
        auto* dn = new QPushButton("Down");
        gb->addWidget(newG);
        gb->addWidget(addTo);
        gb->addWidget(remove);
        gb->addWidget(up);
        gb->addWidget(dn);
        rl->addLayout(gb);
        split->addWidget(right);
        split->setStretchFactor(0, 1);
        split->setStretchFactor(1, 1);

        auto* bottom = new QHBoxLayout;
        auto* resetLayout = new QPushButton("Reset layout offsets");
        auto* resetNames = new QPushButton("Reset names");
        auto* statesBtn = new QPushButton("States...");
        bottom->addWidget(resetLayout);
        bottom->addWidget(resetNames);
        bottom->addWidget(statesBtn);
        connect(statesBtn, &QPushButton::clicked, this, [this]()
        {
            std::vector<Seq::StateDefinitionDef> copy = cfg.states;
            StatesDialog sd(this, tree, copy, [this](const std::string& id) { return NameOf(id); });
            if(sd.exec() == QDialog::Accepted) cfg.states = copy;
        });
        bottom->addStretch(1);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        bottom->addWidget(bb);
        v->addLayout(bottom);

        connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(newG, &QPushButton::clicked, this, [this]()
        {
            bool ok = false;
            QString n = QInputDialog::getText(this, "New group", "Name:", QLineEdit::Normal, "Group", &ok);
            if(!ok || n.isEmpty()) return;
            Seq::UserGroup g;
            g.id = "grp-" + Seq::NewId().substr(0, 8);
            g.name = n.toStdString();
            cfg.groups.push_back(g);
            FillElements();
            FillGroups(g.id);
        });
        connect(addTo, &QPushButton::clicked, this, [this]()
        {
            Seq::UserGroup* g = CurrentGroup();
            if(!g)
            {
                QMessageBox::information(this, "Groups", "Select a group on the right first.");
                return;
            }
            for(QTreeWidgetItem* it : elements->selectedItems())
            {
                std::string id = it->data(0, Qt::UserRole).toString().toStdString();
                if(id.empty() || id == g->id || id == Seq::ElementTree::DevicesId || id == Seq::ElementTree::GroupsId) continue;
                if(Contains(id, g->id)) continue;      /* would make a cycle */
                if(std::find(g->children.begin(), g->children.end(), id) == g->children.end()) g->children.push_back(id);
            }
            FillGroups(g->id);
        });
        connect(remove, &QPushButton::clicked, this, [this]()
        {
            QTreeWidgetItem* it = groups->currentItem();
            if(!it) return;
            std::string id = it->data(0, Qt::UserRole).toString().toStdString();
            if(it->parent())
            {
                Seq::UserGroup* g = Find(it->parent()->data(0, Qt::UserRole).toString().toStdString());
                if(g) g->children.erase(std::remove(g->children.begin(), g->children.end(), id), g->children.end());
                FillGroups(g ? g->id : std::string());
                return;
            }
            cfg.groups.erase(std::remove_if(cfg.groups.begin(), cfg.groups.end(), [&](const Seq::UserGroup& g) { return g.id == id; }), cfg.groups.end());
            for(auto& g : cfg.groups) g.children.erase(std::remove(g.children.begin(), g.children.end(), id), g.children.end());
            FillElements();
            FillGroups(std::string());
        });
        auto move = [this](int d)
        {
            QTreeWidgetItem* it = groups->currentItem();
            if(!it) return;
            std::string id = it->data(0, Qt::UserRole).toString().toStdString();
            if(it->parent())
            {
                Seq::UserGroup* g = Find(it->parent()->data(0, Qt::UserRole).toString().toStdString());
                if(!g) return;
                auto p = std::find(g->children.begin(), g->children.end(), id);
                if(p == g->children.end()) return;
                int i = (int)(p - g->children.begin()), j = i + d;
                if(j < 0 || j >= (int)g->children.size()) return;
                std::swap(g->children[i], g->children[j]);
                FillGroups(g->id, id);
                return;
            }
            for(int i = 0; i < (int)cfg.groups.size(); i++)
            {
                if(cfg.groups[i].id != id) continue;
                int j = i + d;
                if(j < 0 || j >= (int)cfg.groups.size()) return;
                std::swap(cfg.groups[i], cfg.groups[j]);
                FillGroups(id);
                return;
            }
        };
        connect(up, &QPushButton::clicked, this, [move]() { move(-1); });
        connect(dn, &QPushButton::clicked, this, [move]() { move(1); });

        connect(setOrient, &QPushButton::clicked, this, [this]()
        {
            Seq::NodeOrientation o = (Seq::NodeOrientation)orient->currentIndex();
            for(QTreeWidgetItem* it : elements->selectedItems())
            {
                std::string id = it->data(0, Qt::UserRole).toString().toStdString();
                if(id.empty()) continue;
                if(o == Seq::NodeOrientation::None) cfg.orientations.erase(id);
                else cfg.orientations[id] = o;
                it->setText(1, OrientationLabel(o));
            }
        });
        connect(elements, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int)
        {
            Rename(it->data(0, Qt::UserRole).toString().toStdString());
        });
        connect(groups, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int)
        {
            Rename(it->data(0, Qt::UserRole).toString().toStdString());
        });
        connect(resetLayout, &QPushButton::clicked, this, [this]() { cfg.offsets.clear(); });
        connect(resetNames, &QPushButton::clicked, this, [this]()
        {
            cfg.renames.clear();
            FillElements();
            FillGroups(std::string());
        });

        FillElements();
        FillGroups(std::string());
    }

private:
    Seq::TreePtr        tree;
    Seq::DisplayConfig& cfg;
    QTreeWidget*        elements;
    QTreeWidget*        groups;
    QComboBox*          orient;

    Seq::UserGroup* Find(const std::string& id)
    {
        for(auto& g : cfg.groups) if(g.id == id) return &g;
        return nullptr;
    }

    /* true if `node` (transitively) contains group `id` */
    bool Contains(const std::string& node, const std::string& id)
    {
        if(node == id) return true;
        Seq::UserGroup* g = Find(node);
        if(!g) return false;
        for(const auto& c : g->children) if(Contains(c, id)) return true;
        return false;
    }

    Seq::UserGroup* CurrentGroup()
    {
        QTreeWidgetItem* it = groups->currentItem();
        if(!it) return nullptr;
        if(it->parent()) it = it->parent();
        return Find(it->data(0, Qt::UserRole).toString().toStdString());
    }

    QString NameOf(const std::string& id)
    {
        auto r = cfg.renames.find(id);
        if(r != cfg.renames.end() && !r->second.empty()) return QString::fromStdString(r->second);
        if(Seq::UserGroup* g = Find(id)) return QString::fromStdString(g->name);
        if(tree)
        {
            if(const Seq::ElementNode* n = tree->Find(id)) return QString::fromStdString(n->name);
        }
        return QString::fromStdString(id) + " (missing)";
    }

    void Rename(const std::string& id)
    {
        if(id.empty() || id == Seq::ElementTree::DevicesId || id == Seq::ElementTree::GroupsId) return;
        bool ok = false;
        QString n = QInputDialog::getText(this, "Rename", "Name (empty = original):", QLineEdit::Normal, NameOf(id), &ok);
        if(!ok) return;
        if(Seq::UserGroup* g = Find(id))
        {
            if(!n.isEmpty()) g->name = n.toStdString();
        }
        else if(n.isEmpty()) cfg.renames.erase(id);
        else cfg.renames[id] = n.toStdString();
        FillElements();
        FillGroups(std::string());
    }

    void AddElement(QTreeWidgetItem* parent, const std::string& id, int depth)
    {
        const Seq::ElementNode* n = tree->Find(id);
        if(!n || depth > 8) return;
        auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(elements);
        it->setText(0, NameOf(id));
        it->setData(0, Qt::UserRole, QString::fromStdString(id));
        auto o = cfg.orientations.find(id);
        it->setText(1, OrientationLabel(o != cfg.orientations.end() ? o->second : Seq::NodeOrientation::None));
        if(!n->isLeaf) it->setText(2, QString::number(tree->LeafIndices(id).size()));
        if(n->isUserGroup) return;      /* groups are listed from the config below */
        for(const auto& c : n->children) AddElement(it, c, depth + 1);
    }

    void FillElements()
    {
        elements->clear();
        if(!tree) return;
        AddElement(nullptr, Seq::ElementTree::DevicesId, 0);
        auto* g = new QTreeWidgetItem(elements);
        g->setText(0, "Groups");
        g->setData(0, Qt::UserRole, QString::fromStdString(Seq::ElementTree::GroupsId));
        for(const auto& ug : cfg.groups)
        {
            auto* it = new QTreeWidgetItem(g);
            it->setText(0, QString::fromStdString(ug.name));
            it->setData(0, Qt::UserRole, QString::fromStdString(ug.id));
            auto o = cfg.orientations.find(ug.id);
            it->setText(1, OrientationLabel(o != cfg.orientations.end() ? o->second : Seq::NodeOrientation::None));
        }
        elements->topLevelItem(0)->setExpanded(true);
        g->setExpanded(true);
    }

    void FillGroups(const std::string& selectGroup, const std::string& selectChild = std::string())
    {
        groups->clear();
        for(const auto& ug : cfg.groups)
        {
            auto* gi = new QTreeWidgetItem(groups);
            gi->setText(0, QString::fromStdString(ug.name));
            gi->setData(0, Qt::UserRole, QString::fromStdString(ug.id));
            QFont f = gi->font(0);
            f.setBold(true);
            gi->setFont(0, f);
            for(const auto& c : ug.children)
            {
                auto* ci = new QTreeWidgetItem(gi);
                ci->setText(0, NameOf(c));
                ci->setData(0, Qt::UserRole, QString::fromStdString(c));
                if(ug.id == selectGroup && c == selectChild) groups->setCurrentItem(ci);
            }
            gi->setExpanded(true);
            if(ug.id == selectGroup && selectChild.empty()) groups->setCurrentItem(gi);
        }
    }
};

}

bool EditDisplaySetup(QWidget* parent, Seq::TreePtr tree, Seq::DisplayConfig& cfg)
{
    Seq::DisplayConfig copy = cfg;
    DisplaySetup dlg(parent, tree, copy);
    if(dlg.exec() != QDialog::Accepted) return false;
    cfg = copy;
    return true;
}

}
