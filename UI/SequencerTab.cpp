#include "SequencerTab.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QShowEvent>
#include <QShortcut>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSlider>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUndoCommand>
#include <QUndoStack>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include "BeatDetect.h"
#include "Dialogs.h"
#include "EffectBase.h"
#include "OpenRGBPluginInterface.h"
#include "Panels.h"
#include "PropertyEditor.h"
#include "Settings.h"
#include "VixenImport.h"
#include "VixenImportDialog.h"
#include "Widgets.h"

using SeqUi::JsonMap;

static const char* kClipMime = "application/x-openrgb-seq-effects";
static const char* kFileFilter = "OpenRGB sequences (*.rgbseq);;All files (*.*)";

/*---------------------------------------------------------*\
| Undo commands. Each holds before/after JSON and asks the  |
| tab to apply a state. The first redo is skipped because   |
| the edit has already been made when the command is pushed.|
\*---------------------------------------------------------*/
namespace
{

class EffectsCommand : public QUndoCommand
{
public:
    EffectsCommand(SequencerTab* t, const QString& label, JsonMap b, JsonMap a, std::string key)
        : QUndoCommand(label), tab(t), before(std::move(b)), after(std::move(a)), mergeKey(std::move(key)) {}
    void undo() override { tab->ApplyEffectsState(before); }
    void redo() override
    {
        if(first)
        {
            first = false;
            return;
        }
        tab->ApplyEffectsState(after);
    }
    int id() const override { return mergeKey.empty() ? -1 : 1; }
    bool mergeWith(const QUndoCommand* other) override
    {
        auto* o = dynamic_cast<const EffectsCommand*>(other);
        if(!o || o->mergeKey != mergeKey) return false;
        for(const auto& kv : o->after) after[kv.first] = kv.second;
        return true;
    }
private:
    SequencerTab*   tab;
    JsonMap         before, after;
    std::string     mergeKey;
    bool            first = true;
};

class JsonCommand : public QUndoCommand
{
public:
    using Fn = std::function<void(const nlohmann::json&)>;
    JsonCommand(const QString& label, nlohmann::json b, nlohmann::json a, Fn f)
        : QUndoCommand(label), before(std::move(b)), after(std::move(a)), apply(std::move(f)) {}
    void undo() override { apply(before); }
    void redo() override
    {
        if(first)
        {
            first = false;
            return;
        }
        apply(after);
    }
private:
    nlohmann::json  before, after;
    Fn              apply;
    bool            first = true;
};

bool SchemaHasMarks(const std::string& type)
{
    auto s = Seq::EffectRegistry::Schema(type);
    if(!s) return false;
    for(const auto& d : s->props) if(d.type == Seq::PropType::MarkCollection) return true;
    return false;
}

std::filesystem::path U8Path(const QString& s)
{
    return std::filesystem::path(s.toStdWString());
}

QString FormatTime(double ms)
{
    if(ms < 0) ms = 0;
    int total = (int)(ms / 1000);
    return QString("%1:%2.%3").arg(total / 60).arg(total % 60, 2, 10, QChar('0')).arg((int)std::fmod(ms, 1000.0), 3, 10, QChar('0'));
}

}

/*---------------------------------------------------------*\
| Construction                                              |
\*---------------------------------------------------------*/
SequencerTab::SequencerTab(OpenRGBPluginAPIInterface* a, QWidget* parent) : QWidget(parent), api(a)
{
    Seq::Settings& st = Seq::Settings::Get();
    std::filesystem::path base = api->GetConfigurationDirectory() / "plugins" / "settings" / "OpenRGBSequencer";
    st.SetBaseDir(base.string());
    st.Load();

    engine = std::make_unique<Seq::Engine>();
    undo = new QUndoStack(this);

    BuildUi();

    engine->onPlaybackEnded = [this]()
    {
        QMetaObject::invokeMethod(this, [this]()
        {
            if(!engine->player().IsPlaying()) timeline->SetPlayheadMs(-1, false);
        }, Qt::QueuedConnection);
    };
    engine->onEffectEntered = [](const Seq::EffectPtr& e)
    {
        /* Launcher-style effects act when playback reaches them */
        const Seq::EffectTypeInfo* info = Seq::EffectRegistry::Find(e->typeId);
        if(!info) return;
        Seq::PropertyBag props;
        {
            std::lock_guard<std::mutex> lk(e->cacheMutex);
            props = e->props.Clone();
        }
        info->create()->OnPlaybackEnter(props);
    };

    const nlohmann::json& ui = st.ui;
    engine->SetMasterBrightness(ui.value("brightness", 100) / 100.0);
    engine->SetGamma(ui.value("gamma", 1.0));

    SetSequence(std::make_shared<Seq::Sequence>());

    uiTimer = new QTimer(this);
    connect(uiTimer, &QTimer::timeout, this, [this]() { Tick(); });
    uiTimer->start(30);
}

SequencerTab::~SequencerTab()
{
    if(guardedWindow) guardedWindow->removeEventFilter(this);
    Shutdown();
}

void SequencerTab::BuildUi()
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(2, 2, 2, 2);
    v->setSpacing(2);

    toolbar = new QToolBar(this);
    toolbar->setIconSize(QSize(16, 16));
    v->addWidget(toolbar);

    auto* split = new QSplitter(Qt::Horizontal, this);
    v->addWidget(split, 1);

    palette = new SeqUi::EffectPalette(split);
    timeline = new SeqUi::TimelineWidget(split);
    timeline->SetEngine(engine.get());
    sideTabs = new QTabWidget(split);
    split->addWidget(palette);
    split->addWidget(timeline);
    split->addWidget(sideTabs);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setStretchFactor(2, 0);
    split->setSizes({170, 900, 360});

    /* effect editor */
    editor = new SeqUi::PropertyEditor;
    editor->SetHeader(BuildEditorHeader());
    editor->onEdited = [this](const std::string& k, const Seq::PropValue& val) { OnPropertyEdited(k, val); };
    editor->markProvider = [this]()
    {
        SeqUi::PropertyEditor::MarkList l;
        if(sequence) for(const auto& m : sequence->markCollections) l.push_back({m.id, m.name});
        return l;
    };
    /* Choice lists: the State effect's definitions and items (Display Setup > States) */
    SeqUi::PropertyEditor::choiceProvider = [this](const std::string& source, const Seq::PropertyBag& bag)
    {
        SeqUi::PropertyEditor::ChoiceList l;
        if(!tree) return l;
        auto sel = timeline->SelectedEffects();
        const Seq::PropertyBag* top = sel.empty() ? nullptr : &sel.front()->props;
        const std::string target = sel.empty() ? std::string() : sel.front()->target;
        auto inScope = [&](const std::string& owner)
        {
            return target.empty() || owner == target || tree->IsAncestor(target, owner);
        };
        if(source == "stateDefinitions")
        {
            for(const auto& d : tree->states)
            {
                if(!inScope(d.owner)) continue;
                const Seq::ElementNode* o = tree->Find(d.owner);
                l.push_back({d.id, d.name + (o ? " (" + o->name + ")" : std::string())});
            }
        }
        else if(source == "stateItems")
        {
            std::string defId = bag.Has("StateDefinition") ? bag.S("StateDefinition")
                              : (top && top->Has("StateDefinition") ? top->S("StateDefinition") : std::string());
            /* the top-level State Item property offers "all" (Vixen's <All>) */
            if(bag.Has("RenderSource")) l.push_back({std::string(), "<All>"});
            for(const auto& d : tree->states)
            {
                if(d.id != defId) continue;
                for(const auto& it : d.items) l.push_back({it.id, it.name});
            }
        }
        return l;
    };
    sideTabs->addTab(editor, "Effect");

    preview = new SeqUi::PreviewWidget;
    preview->SetEngine(engine.get());
    preview->onMoved = [this](const std::string& k, int dx, int dy) { OnPreviewMoved(k, dx, dy); };
    auto* pw = new QWidget;
    auto* pl = new QVBoxLayout(pw);
    pl->setContentsMargins(0, 0, 0, 0);
    auto* pbar = new QHBoxLayout;
    auto* layoutBtn = new QPushButton("Layout mode");
    layoutBtn->setCheckable(true);
    auto* zoneBtn = new QPushButton("Move zones");
    zoneBtn->setCheckable(true);
    zoneBtn->setEnabled(false);
    pbar->addWidget(layoutBtn);
    pbar->addWidget(zoneBtn);
    pbar->addStretch(1);
    popBtn = new QPushButton("Pop out");
    popBtn->setToolTip("Show the preview in its own window (close it to put it back)");
    connect(popBtn, &QPushButton::clicked, this, [this]() { if(previewWindow) DockPreview(); else PopOutPreview(); });
    pbar->addWidget(popBtn);
    pl->addLayout(pbar);
    pl->addWidget(preview, 1);
    connect(layoutBtn, &QPushButton::toggled, this, [this, zoneBtn](bool b)
    {
        preview->layoutMode = b;
        zoneBtn->setEnabled(b);
        preview->update();
    });
    connect(zoneBtn, &QPushButton::toggled, this, [this](bool b)
    {
        preview->zoneMode = b;
        preview->update();
    });
    sideTabs->addTab(pw, "Preview");
    previewPage = pw;

    marksPanel = new SeqUi::MarksPanel;
    marksPanel->SetEngine(engine.get());
    marksPanel->onChanged = [this](const QString& l, const nlohmann::json& b) { CommitMarks(l, b); };
    marksPanel->onActiveChanged = [this](const std::string& id)
    {
        timeline->activeMarks = id;
        timeline->update();
    };
    marksPanel->cursorMs = [this]() { return timeline->CursorMs(); };
    marksPanel->timeSelection = [this]() { return timeline->TimeSelection(); };
    sideTabs->addTab(marksPanel, "Marks");

    layersPanel = new SeqUi::LayersPanel;
    layersPanel->onChanged = [this](const QString& l, const nlohmann::json& b) { CommitLayers(l, b); };
    sideTabs->addTab(layersPanel, "Layers");

    /* status bar */
    auto* status = new QHBoxLayout;
    statusLabel = new QLabel("Ready");
    status->addWidget(statusLabel, 1);
    v->addLayout(status);

    BuildToolbar();

    /* timeline hooks */
    timeline->onEffectsEdited = [this](const QString& l, const JsonMap& b) { CommitEffects(l, b); };
    timeline->onMarksEdited = [this](const QString& l, const nlohmann::json& b) { CommitMarks(l, b); };
    timeline->onMarkersEdited = [this](const QString& l, const nlohmann::json& before)
    {
        nlohmann::json after = SeqUi::TimelineWidget::MarkersJson(*sequence);
        if(after == before) return;
        auto apply = [this](const nlohmann::json& j)
        {
            sequence->markers.clear();
            for(const auto& m : j)
            {
                Seq::Marker k;
                k.ms = m.value("t", 0.0);
                k.name = m.value("name", std::string());
                k.color = Seq::Color::FromHex(m.value("color", std::string("#FFFFAA00")));
                sequence->markers.push_back(k);
            }
            sequence->modified = true;
            timeline->update();
            UpdateTitle();
        };
        undo->push(new JsonCommand(l, before, after, apply));
        sequence->modified = true;
        UpdateTitle();
    };
    timeline->onCreateEffect = [this](const std::string& t, const Seq::NodeId& r, double s, double d) { return CreateEffect(t, r, s, d); };
    timeline->onEffectActivated = [this](const Seq::EffectPtr&) { sideTabs->setCurrentWidget(editor); };
    timeline->onContextMenu = [this](QMenu& m, bool onEffect)
    {
        bool sel = !timeline->SelectedEffects().empty();
        if(onEffect || sel)
        {
            m.addAction("Cut", this, [this]() { CutSelected(); });
            m.addAction("Copy", this, [this]() { CopySelected(); });
        }
        m.addAction("Paste at cursor", this, [this]() { Paste(); });
        QAction* inSel = m.addAction("Select all in time selection (Ctrl+Shift+A)", this, [this]()
        {
            statusLabel->setText(QString("Selected %1 effect(s)").arg(timeline->SelectInTimeSelection()));
        });
        inSel->setEnabled(timeline->TimeSelection().second > timeline->TimeSelection().first);
        {
            QMenu* pm = m.addMenu("Paste special");
            pm->addAction("Paste reversed", this, [this]() { if(Paste()) ReverseSelected(); });
            pm->addAction("Paste inverted", this, [this]() { if(Paste()) InvertSelected(); });
            pm->addAction("Paste with rows flipped", this, [this]() { if(Paste()) FlipRowsSelected(); });
        }
        if(sel)
        {
            m.addAction("Duplicate", this, [this]() { DuplicateSelected(); });
            m.addAction("Repeat...", this, [this]() { RepeatSelected(); });
            m.addAction("Scale timing...", this, [this]() { ScaleSelected(); });
            QMenu* tm = m.addMenu("Transform");
            tm->addAction("Reverse (Ctrl+Shift+R)", this, [this]() { ReverseSelected(); });
            tm->addAction("Invert direction (Ctrl+Shift+I)", this, [this]() { InvertSelected(); });
            tm->addAction("Flip rows upside down (Ctrl+Shift+F)", this, [this]() { FlipRowsSelected(); });
            m.addAction("Delete", this, [this]() { DeleteSelected(); });
            m.addSeparator();
            m.addAction("Split at cursor", this, [this]() { SplitAtCursor(); });
            m.addAction("Align starts", this, [this]() { AlignStarts(); });
            m.addAction("Align ends", this, [this]() { AlignEnds(false); });
            m.addAction("Extend or trim ends to cursor", this, [this]() { AlignEnds(true); });
            m.addAction("Distribute evenly", this, [this]() { DistributeSelected(); });
            QMenu* lm = m.addMenu("Move to layer");
            for(const auto& l : sequence->layers)
            {
                std::string id = l.id;
                lm->addAction(QString::fromStdString(l.name), this, [this, id]() { SetSelectedLayer(id); });
            }
            m.addAction("Save settings as preset...", this, [this]() { SavePreset(); });
        }
        m.addSeparator();
        std::string armed = timeline->armedType;
        if(!armed.empty())
        {
            const Seq::EffectTypeInfo* info = Seq::EffectRegistry::Find(armed);
            QString n = info ? QString::fromStdString(info->name) : QString::fromStdString(armed);
            m.addAction("Add " + n + " here", this, [this, armed]()
            {
                Seq::NodeId row = timeline->SelectedRow();
                if(row.empty()) return;
                Seq::EffectPtr e = CreateEffect(armed, row, timeline->CursorMs(), timeline->defaultEffectMs);
                if(e) timeline->SelectEffects({e->id});
            });
            m.addAction("Fill " + n + " between marks", this, [this]() { FillToMarks(); });
        }
    };
    connect(timeline, &SeqUi::TimelineWidget::SelectionChanged, this, [this]() { RefreshEditor(); });
    connect(timeline, &SeqUi::TimelineWidget::CursorMoved, this, [this](double ms)
    {
        if(!engine->player().IsPlaying()) engine->SetScrubMs(ms);
        timeLabel->setText(FormatTime(ms));
    });
    connect(timeline, &SeqUi::TimelineWidget::RowSelected, this, [this](QString id) { preview->SetHighlight(id.toStdString()); });

    connect(palette, &SeqUi::EffectPalette::Armed, this, [this](QString t) { timeline->armedType = t.toStdString(); });
    connect(palette, &SeqUi::EffectPalette::Activated, this, [this](QString t)
    {
        Seq::NodeId row = timeline->SelectedRow();
        if(row.empty())
        {
            statusLabel->setText("Select a row on the timeline first, or drag the effect onto a row.");
            return;
        }
        Seq::EffectPtr e = CreateEffect(t.toStdString(), row, timeline->CursorMs(), timeline->defaultEffectMs);
        if(e) timeline->SelectEffects({e->id});
    });

    connect(undo, &QUndoStack::cleanChanged, this, [this](bool) { UpdateTitle(); });
}

void SequencerTab::BuildToolbar()
{
    auto addShort = [this](QAction* a, const QKeySequence& k)
    {
        a->setShortcut(k);
        a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        addAction(a);
    };

    QToolButton* fileBtn = new QToolButton;
    fileBtn->setText("File");
    fileBtn->setPopupMode(QToolButton::InstantPopup);
    QMenu* fm = new QMenu(fileBtn);
    addShort(fm->addAction("New", this, [this]() { NewSequence(); }), QKeySequence::New);
    addShort(fm->addAction("Open...", this, [this]() { OpenSequence(); }), QKeySequence::Open);
    recentMenu = fm->addMenu("Open recent");
    addShort(fm->addAction("Save", this, [this]() { SaveSequence(false); }), QKeySequence::Save);
    addShort(fm->addAction("Save as...", this, [this]() { SaveSequence(true); }), QKeySequence("Ctrl+Shift+S"));
    fm->addSeparator();
    fm->addAction("Sequence settings...", this, [this]() { EditSettings(); });
    fm->addAction("Display setup...", this, [this]() { EditDisplay(); });
    fm->addSeparator();
    fm->addAction("Import from Vixen 3...", this, [this]() { ImportVixen(); });
    fileBtn->setMenu(fm);
    toolbar->addWidget(fileBtn);
    RefreshRecent();

    toolbar->addSeparator();
    QAction* u = undo->createUndoAction(this, "Undo");
    QAction* r = undo->createRedoAction(this, "Redo");
    addShort(u, QKeySequence::Undo);
    addShort(r, QKeySequence::Redo);
    toolbar->addAction(u);
    toolbar->addAction(r);

    toolbar->addSeparator();
    addShort(toolbar->addAction("Cut", this, [this]() { CutSelected(); }), QKeySequence::Cut);
    addShort(toolbar->addAction("Copy", this, [this]() { CopySelected(); }), QKeySequence::Copy);
    addShort(toolbar->addAction("Paste", this, [this]() { Paste(); }), QKeySequence::Paste);
    addShort(toolbar->addAction("Delete", this, [this]() { DeleteSelected(); }), QKeySequence::Delete);
    QAction* dup = new QAction("Duplicate", this);
    connect(dup, &QAction::triggered, this, [this]() { DuplicateSelected(); });
    addShort(dup, QKeySequence("Ctrl+D"));
    QAction* rep = new QAction("Repeat", this);
    connect(rep, &QAction::triggered, this, [this]() { RepeatSelected(); });
    addShort(rep, QKeySequence("Ctrl+R"));
    QAction* revA = new QAction("Reverse", this);
    connect(revA, &QAction::triggered, this, [this]() { ReverseSelected(); });
    addShort(revA, QKeySequence("Ctrl+Shift+R"));
    QAction* invA = new QAction("Invert direction", this);
    connect(invA, &QAction::triggered, this, [this]() { InvertSelected(); });
    addShort(invA, QKeySequence("Ctrl+Shift+I"));
    QAction* flipA = new QAction("Flip rows", this);
    connect(flipA, &QAction::triggered, this, [this]() { FlipRowsSelected(); });
    addShort(flipA, QKeySequence("Ctrl+Shift+F"));
    QAction* all = new QAction("Select all", this);
    connect(all, &QAction::triggered, this, [this]() { timeline->SelectAll(); });
    addShort(all, QKeySequence::SelectAll);
    QAction* allIn = new QAction("Select all in time selection", this);
    connect(allIn, &QAction::triggered, this, [this]()
    {
        statusLabel->setText(QString("Selected %1 effect(s)").arg(timeline->SelectInTimeSelection()));
    });
    addShort(allIn, QKeySequence("Ctrl+Shift+A"));
    QAction* split = new QAction("Split", this);
    connect(split, &QAction::triggered, this, [this]() { SplitAtCursor(); });
    addShort(split, QKeySequence("Ctrl+K"));

    toolbar->addSeparator();
    actPlay = toolbar->addAction("Play", this, [this]() { TogglePlay(); });
    addShort(actPlay, QKeySequence(Qt::Key_Space));
    QAction* stop = toolbar->addAction("Stop", this, [this]() { StopPlayback(); });
    addShort(stop, QKeySequence(Qt::Key_Escape | Qt::ShiftModifier));
    actLoop = toolbar->addAction("Loop");
    actLoop->setCheckable(true);
    actLoop->setToolTip("Loop the time selection (Shift-drag on the ruler), or the whole sequence");
    connect(actLoop, &QAction::toggled, this, [this](bool) { UpdatePlayRange(); });
    speedCombo = new QComboBox;
    speedCombo->addItems({"0.25x", "0.5x", "0.75x", "1x", "1.5x", "2x"});
    speedCombo->setCurrentIndex(3);
    connect(speedCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i)
    {
        static const double rates[] = {0.25, 0.5, 0.75, 1.0, 1.5, 2.0};
        engine->player().SetRate(rates[i]);
    });
    toolbar->addWidget(speedCombo);
    timeLabel = new QLabel("0:00.000");
    timeLabel->setMinimumWidth(80);
    timeLabel->setAlignment(Qt::AlignCenter);
    toolbar->addWidget(timeLabel);

    toolbar->addSeparator();
    {
        QToolButton* expBtn = new QToolButton;
        expBtn->setText("Expand all");
        expBtn->setToolTip("Expand every group down to its zones (the arrow has more options)");
        expBtn->setPopupMode(QToolButton::MenuButtonPopup);
        connect(expBtn, &QToolButton::clicked, this, [this]() { timeline->SetAllExpanded(1); });
        QMenu* em = new QMenu(expBtn);
        em->addAction("Expand all groups", this, [this]() { timeline->SetAllExpanded(1); });
        em->addAction("Expand everything, down to single LEDs", this, [this]() { timeline->SetAllExpanded(2); });
        em->addAction("Collapse all", this, [this]() { timeline->SetAllExpanded(0); });
        expBtn->setMenu(em);
        toolbar->addWidget(expBtn);
    }
    toolbar->addAction("Zoom in", this, [this]() { timeline->ZoomBy(1.5); });
    toolbar->addAction("Zoom out", this, [this]() { timeline->ZoomBy(1 / 1.5); });
    toolbar->addAction("Fit", this, [this]() { timeline->ZoomToFit(); });
    actSnap = toolbar->addAction("Snap");
    actSnap->setCheckable(true);
    actSnap->setChecked(Seq::Settings::Get().ui.value("snap", true));
    actSnap->setToolTip("Snap to marks, effect edges and the cursor (hold Alt to override)");
    timeline->snapEnabled = actSnap->isChecked();
    connect(actSnap, &QAction::toggled, this, [this](bool b) { timeline->snapEnabled = b; });
    {
        QToolButton* gridBtn = new QToolButton;
        gridBtn->setText("Beat grid");
        gridBtn->setToolTip("Bar, beat and sub-beat lines from a tempo");
        gridBtn->setPopupMode(QToolButton::InstantPopup);
        QMenu* gm = new QMenu(gridBtn);
        connect(gm, &QMenu::aboutToShow, this, [this, gm]()
        {
            gm->clear();
            if(!sequence) return;
            Seq::TempoGrid& g = sequence->grid;
            QAction* show = gm->addAction("Show beat grid");
            show->setCheckable(true);
            show->setChecked(g.visible);
            show->setEnabled(g.bpm > 0);
            connect(show, &QAction::toggled, this, [this](bool b) { sequence->grid.visible = b; GridChanged(); });
            QAction* snap = gm->addAction("Snap to grid");
            snap->setCheckable(true);
            snap->setChecked(g.snap);
            snap->setEnabled(g.bpm > 0);
            connect(snap, &QAction::toggled, this, [this](bool b) { sequence->grid.snap = b; GridChanged(); });
            gm->addSeparator();
            QAction* det = gm->addAction("Detect tempo from audio", this, [this]() { DetectTempo(); });
            det->setEnabled(engine->player().Audio() != nullptr);
            gm->addAction("Tempo and sub-beats...", this, [this]() { EditBeatGrid(); });
            QAction* bar = gm->addAction("Bar starts at cursor", this, [this]()
            {
                sequence->grid.offsetMs = timeline->CursorMs();
                GridChanged();
            });
            bar->setEnabled(g.bpm > 0);
            gm->addSeparator();
            QAction* rm = gm->addAction("Remove grid", this, [this]() { sequence->grid = Seq::TempoGrid(); GridChanged(); });
            rm->setEnabled(g.bpm > 0);
        });
        gridBtn->setMenu(gm);
        toolbar->addWidget(gridBtn);
    }
    actDraw = toolbar->addAction("Draw");
    actDraw->setCheckable(true);
    actDraw->setToolTip("Drag on a row to draw the effect selected in the palette");
    connect(actDraw, &QAction::toggled, this, [this](bool b) { timeline->drawMode = b; });

    toolbar->addSeparator();
    actOutput = toolbar->addAction("Output");
    actOutput->setCheckable(true);
    actOutput->setToolTip("Send the sequence to the devices (switches them to Direct mode)");
    connect(actOutput, &QAction::toggled, this, [this](bool b)
    {
        engine->SetOutputEnabled(b);
        if(!b) statusLabel->setText("Output off");
    });
    toolbar->addWidget(new QLabel(" Brightness "));
    brightness = new QSlider(Qt::Horizontal);
    brightness->setRange(0, 100);
    brightness->setFixedWidth(90);
    brightness->setValue(Seq::Settings::Get().ui.value("brightness", 100));
    connect(brightness, &QSlider::valueChanged, this, [this](int v) { engine->SetMasterBrightness(v / 100.0); });
    toolbar->addWidget(brightness);
    toolbar->addWidget(new QLabel(" Gamma "));
    gammaSpin = new QDoubleSpinBox;
    gammaSpin->setRange(0.5, 3.0);
    gammaSpin->setSingleStep(0.1);
    gammaSpin->setValue(Seq::Settings::Get().ui.value("gamma", 1.0));
    connect(gammaSpin, &QDoubleSpinBox::valueChanged, this, [this](double g) { engine->SetGamma(g); });
    toolbar->addWidget(gammaSpin);
}

QWidget* SequencerTab::BuildEditorHeader()
{
    editorHeader = new QWidget;
    auto* v = new QVBoxLayout(editorHeader);
    v->setContentsMargins(0, 0, 0, 4);
    edTitle = new QLabel("No effect selected");
    QFont f = edTitle->font();
    f.setBold(true);
    edTitle->setFont(f);
    v->addWidget(edTitle);

    auto* row = new QHBoxLayout;
    edStart = new QDoubleSpinBox;
    edStart->setRange(0, 24 * 3600);
    edStart->setDecimals(3);
    edStart->setSuffix(" s");
    edDuration = new QDoubleSpinBox;
    edDuration->setRange(0.01, 24 * 3600);
    edDuration->setDecimals(3);
    edDuration->setSuffix(" s");
    row->addWidget(new QLabel("Start"));
    row->addWidget(edStart);
    row->addWidget(new QLabel("Duration"));
    row->addWidget(edDuration);
    v->addLayout(row);

    auto* row2 = new QHBoxLayout;
    edLayer = new QComboBox;
    row2->addWidget(new QLabel("Layer"));
    row2->addWidget(edLayer, 1);
    v->addLayout(row2);

    auto* row3 = new QHBoxLayout;
    edPresets = new QComboBox;
    auto* apply = new QPushButton("Apply");
    auto* save = new QPushButton("Save...");
    auto* del = new QPushButton("Delete");
    row3->addWidget(new QLabel("Preset"));
    row3->addWidget(edPresets, 1);
    row3->addWidget(apply);
    row3->addWidget(save);
    row3->addWidget(del);
    v->addLayout(row3);

    connect(edStart, &QDoubleSpinBox::editingFinished, this, [this]()
    {
        auto sel = timeline->SelectedEffects();
        if(edLoading || sel.empty()) return;
        double ns = edStart->value() * 1000.0;
        double delta = ns - sel.front()->startMs;
        if(std::fabs(delta) < 0.5) return;
        JsonMap before;
        for(const auto& e : sel) before[e->id] = e->ToJson();
        for(const auto& e : sel) e->startMs = std::max(0.0, e->startMs + delta);
        CommitEffects("Set start", before);
    });
    connect(edDuration, &QDoubleSpinBox::editingFinished, this, [this]()
    {
        auto sel = timeline->SelectedEffects();
        if(edLoading || sel.empty()) return;
        double nd = edDuration->value() * 1000.0;
        JsonMap before;
        for(const auto& e : sel) if(std::fabs(e->durationMs - nd) >= 0.5) before[e->id] = e->ToJson();
        if(before.empty()) return;
        for(const auto& e : sel) e->durationMs = nd;
        CommitEffects("Set duration", before);
    });
    connect(edLayer, qOverload<int>(&QComboBox::activated), this, [this](int i)
    {
        if(edLoading || i < 0) return;
        SetSelectedLayer(edLayer->itemData(i).toString().toStdString());
    });
    connect(apply, &QPushButton::clicked, this, [this]() { ApplyPreset(); });
    connect(save, &QPushButton::clicked, this, [this]() { SavePreset(); });
    connect(del, &QPushButton::clicked, this, [this]() { DeletePreset(); });
    return editorHeader;
}

/*---------------------------------------------------------*\
| Devices                                                   |
\*---------------------------------------------------------*/
void SequencerTab::UpdateControllers()
{
    if(shutDown) return;
    tree = Seq::ElementTree::Build(api->GetRGBControllers(), Seq::Settings::Get().display);
    engine->SetTree(tree);
    timeline->SetTree(tree);
    preview->SetTree(tree);
    preview->SetHighlight(timeline->SelectedRow());
    RefreshEditor();
}

void SequencerTab::DetachDevices()
{
    if(engine) engine->DetachDevices();
}

void SequencerTab::Shutdown()
{
    if(shutDown) return;
    shutDown = true;
    if(uiTimer) uiTimer->stop();
    SaveUiState();
    if(engine)
    {
        engine->onPlaybackEnded = nullptr;
        engine->onEffectEntered = nullptr;
        engine->player().Stop();
        engine->Shutdown();
    }
}

void SequencerTab::SaveUiState()
{
    Seq::Settings& st = Seq::Settings::Get();
    st.ui["brightness"] = brightness->value();
    st.ui["gamma"] = gammaSpin->value();
    st.ui["snap"] = actSnap->isChecked();
    if(previewWindow) st.ui["previewGeometry"] = previewWindow->saveGeometry().toBase64().toStdString();
    st.Save();
}

void SequencerTab::OnPreviewMoved(const std::string& key, int dx, int dy)
{
    if(!tree) return;
    Seq::DisplayConfig& cfg = Seq::Settings::Get().display;
    auto minLoc = [this](const std::string& id) -> std::pair<int,int>
    {
        int mx = INT32_MAX, my = INT32_MAX;
        for(const Seq::NodeId& l : tree->LeafNodes(id))
        {
            const Seq::ElementNode* n = tree->Find(l);
            if(!n) continue;
            mx = std::min(mx, n->locX);
            my = std::min(my, n->locY);
        }
        if(mx == INT32_MAX) return {0, 0};
        return {mx, my};
    };
    size_t z = key.find("/z");
    if(z == std::string::npos)
    {
        auto it = cfg.offsets.find(key);
        std::pair<int,int> b = it != cfg.offsets.end() ? it->second : minLoc(key);
        cfg.offsets[key] = {b.first + dx, b.second + dy};
    }
    else
    {
        std::string dev = key.substr(0, z);
        auto dit = cfg.offsets.find(dev);
        std::pair<int,int> devBase = dit != cfg.offsets.end() ? dit->second : minLoc(dev);
        cfg.offsets[dev] = devBase;          /* pin the device so the zone offset stays relative */
        auto it = cfg.offsets.find(key);
        std::pair<int,int> rel;
        if(it != cfg.offsets.end()) rel = it->second;
        else
        {
            std::pair<int,int> zm = minLoc(key);
            rel = {zm.first - devBase.first, zm.second - devBase.second};
        }
        cfg.offsets[key] = {rel.first + dx, rel.second + dy};
    }
    Seq::Settings::Get().Save();
    UpdateControllers();
}

/*---------------------------------------------------------*\
| File handling                                             |
\*---------------------------------------------------------*/
void SequencerTab::SetSequence(Seq::SequencePtr s)
{
    engine->player().Stop();
    sequence = std::move(s);
    undo->clear();
    engine->SetSequence(sequence);
    timeline->SetSequence(sequence);
    timeline->SetTree(tree);
    marksPanel->SetSequence(sequence);
    layersPanel->SetSequence(sequence);
    LoadAudio();
    UpdateLibraryLinks();
    UpdatePlayRange();
    RefreshEditor();
    UpdateTitle();
    timeline->RefreshRows();
}

void SequencerTab::LoadAudio()
{
    engine->player().SetAudio(nullptr);
    if(!sequence || sequence->audioPath.empty())
    {
        timeline->RefreshRows();
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::string err;
    auto a = Seq::AudioData::Load(sequence->audioPath, err);
    QApplication::restoreOverrideCursor();
    if(!a)
    {
        statusLabel->setText("Audio failed to load: " + QString::fromStdString(err));
    }
    else
    {
        engine->player().SetAudio(a);
        /* audio-reactive effects read the audio at render time */
        engine->InvalidateAll();
    }
    timeline->RefreshRows();
    timeline->update();
}

/*---------------------------------------------------------*\
| Ask to save when OpenRGB itself is closed                 |
\*---------------------------------------------------------*/
void SequencerTab::PopOutPreview()
{
    if(previewWindow || !previewPage) return;
    previewWindow = new QWidget(this, Qt::Window);
    previewWindow->setWindowTitle("Sequencer preview");
    previewWindow->setAttribute(Qt::WA_DeleteOnClose, false);
    auto* l = new QVBoxLayout(previewWindow);
    l->setContentsMargins(4, 4, 4, 4);
    int idx = sideTabs->indexOf(previewPage);
    if(idx >= 0) sideTabs->removeTab(idx);
    l->addWidget(previewPage);
    previewPage->show();
    /* Space plays and stops from the preview window too */
    auto* sc = new QShortcut(QKeySequence(Qt::Key_Space), previewWindow);
    connect(sc, &QShortcut::activated, this, [this]() { TogglePlay(); });
    std::string geo = Seq::Settings::Get().ui.value("previewGeometry", std::string());
    if(geo.empty() || !previewWindow->restoreGeometry(QByteArray::fromBase64(QByteArray::fromStdString(geo))))
        previewWindow->resize(900, 500);
    previewWindow->installEventFilter(this);
    previewWindow->show();
    previewWindow->raise();
    popBtn->setText("Dock");
    popBtn->setToolTip("Put the preview back in its tab");
}

void SequencerTab::DockPreview()
{
    if(!previewWindow) return;
    Seq::Settings::Get().ui["previewGeometry"] = previewWindow->saveGeometry().toBase64().toStdString();
    QWidget* w = previewWindow;
    previewWindow = nullptr;
    w->removeEventFilter(this);
    w->hide();
    sideTabs->insertTab(1, previewPage, "Preview");
    sideTabs->setCurrentWidget(previewPage);
    w->deleteLater();
    popBtn->setText("Pop out");
    popBtn->setToolTip("Show the preview in its own window (close it to put it back)");
}

void SequencerTab::showEvent(QShowEvent* ev)
{
    QWidget::showEvent(ev);
    QWidget* w = window();
    if(w && w != this && w != guardedWindow)
    {
        if(guardedWindow) guardedWindow->removeEventFilter(this);
        guardedWindow = w;
        guardedWindow->installEventFilter(this);
    }
}

bool SequencerTab::MinimizeOnClose() const
{
    /* OpenRGB's "Minimize on Close": the X button then only hides the window */
    try
    {
        std::ifstream f(api->GetConfigurationDirectory() / "OpenRGB.json");
        nlohmann::json j = nlohmann::json::parse(f, nullptr, false);
        if(!j.is_discarded() && j.contains("UserInterface") && j["UserInterface"].contains("minimize_on_close"))
            return j["UserInterface"]["minimize_on_close"].get<bool>();
    }
    catch(...) {}
    return false;
}

bool SequencerTab::eventFilter(QObject* obj, QEvent* ev)
{
    if(obj == previewWindow && ev->type() == QEvent::Close && !shutDown)
    {
        DockPreview();
        return true;
    }
    if(obj == guardedWindow && ev->type() == QEvent::Close && sequence
       && !(undo->isClean() && !sequence->modified))
    {
        bool onlyHides = guardedWindow->isVisible() && ev->spontaneous() && MinimizeOnClose();
        if(!onlyHides)
        {
            /* tray Exit hides the window first: bring it and this tab back to ask */
            if(!guardedWindow->isVisible()) guardedWindow->show();
            guardedWindow->raise();
            guardedWindow->activateWindow();
            for(QWidget* p = parentWidget(); p; p = p->parentWidget())
            {
                if(auto* tw = qobject_cast<QTabWidget*>(p))
                {
                    for(int i = 0; i < tw->count(); i++)
                        if(tw->widget(i)->isAncestorOf(this) || tw->widget(i) == this) tw->setCurrentIndex(i);
                }
            }
            if(!MaybeSave())
            {
                ev->ignore();
                return true;        /* OpenRGB keeps running */
            }
        }
    }
    return QWidget::eventFilter(obj, ev);
}

bool SequencerTab::MaybeSave()
{
    if(!sequence || (undo->isClean() && !sequence->modified)) return true;
    auto r = QMessageBox::question(this, "Sequencer", "Save changes to " + QString::fromStdString(sequence->name) + "?",
                                   QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if(r == QMessageBox::Cancel) return false;
    if(r == QMessageBox::Save) return SaveSequence(false);
    return true;
}

void SequencerTab::NewSequence()
{
    if(!MaybeSave()) return;
    SetSequence(std::make_shared<Seq::Sequence>());
    EditSettings();
}

void SequencerTab::OpenSequence(const QString& given)
{
    if(!MaybeSave()) return;
    QString path = given;
    if(path.isEmpty())
    {
        path = QFileDialog::getOpenFileName(this, "Open sequence", QString::fromStdString(Seq::Settings::Get().SequencesDir()), kFileFilter);
        if(path.isEmpty()) return;
    }
    std::ifstream in(U8Path(path), std::ios::binary);
    if(!in)
    {
        QMessageBox::warning(this, "Open", "Cannot open " + path);
        return;
    }
    nlohmann::json j;
    try
    {
        in >> j;
    }
    catch(const std::exception& ex)
    {
        QMessageBox::warning(this, "Open", QString("Not a valid sequence file: %1").arg(ex.what()));
        return;
    }
    auto s = std::make_shared<Seq::Sequence>();
    std::string err;
    if(!s->FromJson(j, err))
    {
        QMessageBox::warning(this, "Open", QString::fromStdString(err));
        return;
    }
    s->filePath = path.toStdString();
    s->modified = false;
    /* audio stored next to the sequence moves with it */
    if(!s->audioPath.empty() && !std::filesystem::exists(U8Path(QString::fromStdString(s->audioPath))))
    {
        QString alt = QFileInfo(path).absolutePath() + "/" + QFileInfo(QString::fromStdString(s->audioPath)).fileName();
        if(QFileInfo::exists(alt)) s->audioPath = alt.toStdString();
    }
    Seq::Settings::Get().AddRecent(s->filePath);
    Seq::Settings::Get().Save();
    RefreshRecent();
    SetSequence(s);
    std::vector<std::string> unknown;
    for(const auto& e : s->effects) if(!Seq::EffectRegistry::Find(e->typeId)) unknown.push_back(e->typeId);
    if(!unknown.empty())
    {
        std::sort(unknown.begin(), unknown.end());
        unknown.erase(std::unique(unknown.begin(), unknown.end()), unknown.end());
        QStringList l;
        for(const auto& u : unknown) l << QString::fromStdString(u);
        statusLabel->setText("Unknown effect types kept but not rendered: " + l.join(", "));
    }
}

bool SequencerTab::SaveSequence(bool saveAs)
{
    if(!sequence) return false;
    QString path = QString::fromStdString(sequence->filePath);
    if(saveAs || path.isEmpty())
    {
        QString def = path.isEmpty() ? QString::fromStdString(Seq::Settings::Get().SequencesDir()) + "/" + QString::fromStdString(sequence->name) + ".rgbseq" : path;
        path = QFileDialog::getSaveFileName(this, "Save sequence", def, kFileFilter);
        if(path.isEmpty()) return false;
    }
    std::string text = sequence->ToJson().dump(1, '\t');
    std::filesystem::path p = U8Path(path);
    std::filesystem::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if(!out)
        {
            QMessageBox::warning(this, "Save", "Cannot write " + path);
            return false;
        }
        out << text;
        if(!out.good())
        {
            QMessageBox::warning(this, "Save", "Write failed for " + path);
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, p, ec);
    if(ec)
    {
        std::filesystem::remove(p, ec);
        std::filesystem::rename(tmp, p, ec);
        if(ec)
        {
            QMessageBox::warning(this, "Save", "Cannot replace " + path);
            return false;
        }
    }
    sequence->filePath = path.toStdString();
    sequence->modified = false;
    undo->setClean();
    Seq::Settings::Get().AddRecent(sequence->filePath);
    Seq::Settings::Get().Save();
    RefreshRecent();
    UpdateTitle();
    statusLabel->setText("Saved " + path);
    return true;
}

void SequencerTab::RefreshRecent()
{
    recentMenu->clear();
    for(const auto& r : Seq::Settings::Get().recentFiles)
    {
        QString p = QString::fromStdString(r);
        recentMenu->addAction(QFileInfo(p).fileName(), this, [this, p]() { OpenSequence(p); })->setToolTip(p);
    }
    recentMenu->setEnabled(!recentMenu->isEmpty());
}

void SequencerTab::UpdateTitle()
{
    if(!sequence) return;
    bool dirty = !undo->isClean() || sequence->modified;
    timeline->setToolTip(QString());
    QString t = QString::fromStdString(sequence->name) + (dirty ? " *" : "");
    if(statusLabel->text() == "Ready" || statusLabel->text().startsWith("Sequence:"))
    {
        statusLabel->setText("Sequence: " + t);
    }
}

void SequencerTab::EditSettings()
{
    if(!sequence) return;
    SeqUi::SequenceSettings s;
    s.name = sequence->name;
    s.lengthMs = sequence->lengthMs;
    s.frameMs = sequence->frameMs;
    s.audioPath = sequence->audioPath;
    if(!SeqUi::EditSequenceSettings(this, s)) return;
    bool audioChanged = s.audioPath != sequence->audioPath;
    bool frameChanged = s.frameMs != sequence->frameMs;
    sequence->name = s.name;
    sequence->lengthMs = s.lengthMs;
    sequence->frameMs = s.frameMs;
    sequence->audioPath = s.audioPath;
    sequence->modified = true;
    if(audioChanged) LoadAudio();
    if(frameChanged) engine->InvalidateAll();
    engine->Rebuild();
    UpdatePlayRange();
    timeline->RefreshRows();
    timeline->ZoomToFit();
    UpdateTitle();
}

void SequencerTab::EditDisplay()
{
    Seq::DisplayConfig cfg = Seq::Settings::Get().display;
    if(!SeqUi::EditDisplaySetup(this, tree, cfg)) return;
    Seq::Settings::Get().display = cfg;
    Seq::Settings::Get().Save();
    UpdateControllers();
}

/*---------------------------------------------------------*\
| Vixen 3 import                                            |
\*---------------------------------------------------------*/
void SequencerTab::GridChanged()
{
    if(!sequence) return;
    sequence->modified = true;
    UpdateTitle();
    timeline->update();
    engine->InvalidateAll();        /* tempo-locked effects re-render on the new grid */
}

void SequencerTab::DetectTempo()
{
    Seq::AudioPtr a = engine->player().Audio();
    if(!a || !sequence) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    Seq::BeatResult r = Seq::DetectBeats(*a, 60, 200, std::max(1, sequence->grid.beatsPerBar));
    QApplication::restoreOverrideCursor();
    if(r.bpm <= 0)
    {
        QMessageBox::information(this, "Beat grid", "No steady tempo found in the audio.");
        return;
    }
    Seq::TempoGrid& g = sequence->grid;
    g.bpm      = r.bpm;
    g.offsetMs = !r.bars.empty() ? r.bars.front() : r.phaseMs;
    g.visible  = true;
    GridChanged();
    statusLabel->setText(QString("Tempo %1 BPM").arg(r.bpm, 0, 'f', 2));
}

void SequencerTab::EditBeatGrid()
{
    if(!sequence) return;
    Seq::TempoGrid& g = sequence->grid;
    QDialog dlg(this);
    dlg.setWindowTitle("Beat grid");
    auto* form = new QFormLayout(&dlg);
    auto* bpm = new QDoubleSpinBox;
    bpm->setRange(10, 400);
    bpm->setDecimals(3);
    bpm->setValue(g.bpm > 0 ? g.bpm : 120);
    form->addRow("Tempo (BPM)", bpm);
    auto* offset = new QDoubleSpinBox;
    offset->setRange(-60, 3600);
    offset->setDecimals(3);
    offset->setSuffix(" s");
    offset->setValue(g.offsetMs / 1000.0);
    auto* offRow = new QHBoxLayout;
    offRow->addWidget(offset, 1);
    auto* atCursor = new QPushButton("Cursor");
    atCursor->setToolTip("A bar starts at the cursor");
    connect(atCursor, &QPushButton::clicked, &dlg, [this, offset]() { offset->setValue(timeline->CursorMs() / 1000.0); });
    offRow->addWidget(atCursor);
    form->addRow("First bar at", offRow);
    auto* beats = new QSpinBox;
    beats->setRange(1, 32);
    beats->setValue(g.beatsPerBar);
    form->addRow("Beats per bar", beats);
    auto* sub = new QComboBox;
    const int subs[] = { 1, 2, 3, 4, 6, 8, 12, 16 };
    const char* subNames[] = { "None (beats only)", "1/2 (eighths)", "1/3 (triplets)", "1/4 (sixteenths)",
                               "1/6 (sixteenth triplets)", "1/8 (32nds)", "1/12", "1/16" };
    for(int i = 0; i < 8; i++)
    {
        sub->addItem(subNames[i], subs[i]);
        if(subs[i] == g.subdivisions) sub->setCurrentIndex(i);
    }
    form->addRow("Sub-beats", sub);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(box);
    if(dlg.exec() != QDialog::Accepted) return;
    g.bpm          = bpm->value();
    g.offsetMs     = offset->value() * 1000.0;
    g.beatsPerBar  = beats->value();
    g.subdivisions = sub->currentData().toInt();
    g.visible      = true;
    GridChanged();
}

void SequencerTab::ImportVixen()
{
    Seq::Settings& st = Seq::Settings::Get();

    /* live devices, keyed as ElementTree::Build keys them */
    std::vector<Seq::Vixen::DeviceInfo> devices;
    std::map<std::string, int> seenKeys;
    for(RGBControllerInterface* c : api->GetRGBControllers())
    {
        if(!c) continue;
        std::string base = Seq::ElementTree::DeviceKey(c, 0);
        int ordinal = seenKeys[base]++;
        devices.push_back({ ordinal == 0 ? base : Seq::ElementTree::DeviceKey(c, ordinal), c->GetDisplayName(), c->GetLocation(), (int)c->GetLEDCount() });
    }

    std::string dir = st.ui.value("vixenDir", std::string());
    if(dir.empty())
    {
        QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Vixen 3";
        if(QFileInfo::exists(docs + "/SystemData/SystemConfig.xml")) dir = docs.toStdString();
    }
    std::string umapPath = (api->GetConfigurationDirectory() / "plugins" / "settings" / "E131UniverseMap.json").u8string();
    Seq::Vixen::ControllerMap saved;
    if(st.ui.contains("vixenMap")) saved.FromJson(st.ui["vixenMap"]);
    QString outDir = QString::fromStdString(st.SequencesDir()) + "/Vixen";

    Seq::Vixen::System sys;
    SeqUi::VixenImportChoice choice;
    if(!SeqUi::RunVixenImportDialog(this, devices, dir, umapPath, saved, outDir.toStdString(), sys, choice)) return;
    st.ui["vixenDir"] = choice.dir;
    st.ui["vixenMap"] = choice.map.ToJson();

    /* convert */
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::vector<Seq::SequencePtr> seqs;
    std::set<std::string> targetLeaves;
    std::set<std::string> unknownTypes;
    QStringList failed, warnings;
    int effects = 0, unknown = 0, untargeted = 0;
    for(const std::string& f : choice.files)
    {
        Seq::Vixen::SequenceReport rep;
        std::string err;
        Seq::SequencePtr s = Seq::Vixen::ImportSequence(f, sys, rep, err);
        if(!s)
        {
            failed << QString::fromStdString(err);
            continue;
        }
        effects    += rep.effects;
        unknown    += rep.unknownType;
        untargeted += rep.noTarget;
        unknownTypes.insert(rep.unknownTypes.begin(), rep.unknownTypes.end());
        targetLeaves.insert(rep.targetLeaves.begin(), rep.targetLeaves.end());
        for(const std::string& w : rep.warnings)
        {
            QString q = QString::fromStdString(s->name + ": " + w);
            if(!warnings.contains(q)) warnings << q;
        }
        s->filePath = (outDir + "/" + QString::fromStdString(s->name) + ".rgbseq").toStdString();
        seqs.push_back(s);
    }
    QApplication::restoreOverrideCursor();

    /* earlier imports may have been edited since: ask before replacing them */
    int existing = 0;
    for(const auto& s : seqs) existing += QFileInfo::exists(QString::fromStdString(s->filePath)) ? 1 : 0;
    bool skipExisting = false;
    if(existing > 0)
    {
        QMessageBox box(QMessageBox::Question, "Import from Vixen 3",
                        QString("%1 of these sequences were imported before and are in %2.\nReplace them?").arg(existing).arg(outDir),
                        QMessageBox::NoButton, this);
        QPushButton* replace = box.addButton("Replace", QMessageBox::AcceptRole);
        QPushButton* keep = box.addButton("Keep existing", QMessageBox::RejectRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if(box.clickedButton() == keep) skipExisting = true;
        else if(box.clickedButton() != replace) return;
    }

    std::error_code ec;
    std::filesystem::create_directories(U8Path(outDir), ec);
    QStringList written;
    for(const auto& s : seqs)
    {
        QString path = QString::fromStdString(s->filePath);
        if(skipExisting && QFileInfo::exists(path)) continue;
        s->modified = false;
        std::ofstream out(U8Path(path), std::ios::binary | std::ios::trunc);
        out << s->ToJson().dump(1, '\t');
        if(!out.good())
        {
            failed << "Cannot write " + path;
            continue;
        }
        written << path;
    }

    /* element groups, placed by the controller mapping */
    Seq::Vixen::GroupReport grep;
    if(tree) grep = Seq::Vixen::BuildGroups(sys, choice.map, Seq::Vixen::DeviceLedsFromTree(*tree), targetLeaves, st.display);
    st.Save();
    UpdateControllers();

    QString msg = QString("Imported %1 sequence(s) with %2 effects into %3.\n\n"
                          "%4 Vixen groups; %5 pixels placed on OpenRGB LEDs, %6 not mapped.")
                      .arg(written.size()).arg(effects).arg(outDir)
                      .arg(grep.groups).arg(grep.ledsMapped).arg(grep.leavesUnmapped);
    if(unknown)
    {
        QStringList t;
        for(const auto& u : unknownTypes) t << QString::fromStdString(u);
        msg += QString("\n\n%1 effects of types this plugin lacks were kept but do not render: %2.").arg(unknown).arg(t.join(", "));
    }
    if(untargeted) msg += QString("\n\n%1 effects targeted elements missing from the Vixen setup and were skipped.").arg(untargeted);
    if(!warnings.isEmpty())
    {
        msg += "\n\nWarnings:\n" + warnings.mid(0, 10).join("\n");
        if(warnings.size() > 10) msg += QString("\n(and %1 more)").arg(warnings.size() - 10);
    }
    if(!failed.isEmpty()) msg += "\n\nFailed:\n" + failed.join("\n");
    QMessageBox::information(this, "Import from Vixen 3", msg);

    if(!written.isEmpty()) OpenSequence(written.front());
}

/*---------------------------------------------------------*\
| Edits and undo                                            |
\*---------------------------------------------------------*/
void SequencerTab::CommitEffects(const QString& label, const JsonMap& before, const std::string& mergeKey)
{
    JsonMap after;
    for(const auto& kv : before)
    {
        Seq::EffectPtr e = sequence->FindEffect(kv.first);
        after[kv.first] = e ? e->ToJson() : nlohmann::json();
        if(e && kv.second != after[kv.first])
        {
            /* frames are relative to the effect, but marks and audio depend on its position */
            e->Touch();
        }
    }
    if(after == before) return;
    undo->push(new EffectsCommand(this, label, before, after, mergeKey));
    AfterModelChange(mergeKey.empty());
}

void SequencerTab::ApplyEffectsState(const JsonMap& state)
{
    for(const auto& kv : state)
    {
        auto it = std::find_if(sequence->effects.begin(), sequence->effects.end(), [&](const Seq::EffectPtr& e) { return e->id == kv.first; });
        if(kv.second.is_null())
        {
            if(it != sequence->effects.end()) sequence->effects.erase(it);
            continue;
        }
        if(it == sequence->effects.end())
        {
            sequence->effects.push_back(Seq::Sequence::EffectFromJson(kv.second));
            continue;
        }
        Seq::EffectPtr e = *it;
        const nlohmann::json& j = kv.second;
        if(e->ToJson() == j) continue;
        {
            std::lock_guard<std::mutex> lk(e->cacheMutex);
            e->startMs = j.value("start", e->startMs);
            e->durationMs = j.value("duration", e->durationMs);
            e->target = j.value("target", e->target);
            e->layerId = j.value("layer", e->layerId);
            if(j.contains("props")) e->props.FromJson(j["props"]);
            e->reverse = j.value("reverse", false);
            e->invert = j.value("invert", false);
        }
        e->Touch();
    }
    AfterModelChange();
}

void SequencerTab::AfterModelChange(bool refreshEditor)
{
    sequence->modified = true;
    sequence->SortEffects();
    timeline->RefreshEffects();
    timeline->RefreshRows();
    engine->Rebuild();
    if(refreshEditor) RefreshEditor();
    else RefreshEditorHeader();
    UpdateTitle();
}

void SequencerTab::CommitMarks(const QString& label, const nlohmann::json& before)
{
    nlohmann::json after = SeqUi::TimelineWidget::MarksJson(*sequence);
    if(after == before) return;
    auto apply = [this](const nlohmann::json& j) { ApplyMarksState(j); };
    undo->push(new JsonCommand(label, before, after, apply));
    sequence->modified = true;
    InvalidateMarkDependents();
    marksPanel->Refresh();
    timeline->update();
    UpdateTitle();
}

void SequencerTab::ApplyMarksState(const nlohmann::json& marks)
{
    sequence->markCollections.clear();
    for(const auto& m : marks) sequence->markCollections.push_back(Seq::MarkCollection::FromJson(m));
    sequence->modified = true;
    InvalidateMarkDependents();
    marksPanel->Refresh();
    timeline->RefreshRows();
    UpdateTitle();
}

void SequencerTab::CommitLayers(const QString& label, const nlohmann::json& before)
{
    nlohmann::json after = SeqUi::LayersPanel::LayersJson(*sequence);
    if(after == before) return;
    auto apply = [this](const nlohmann::json& j) { ApplyLayersState(j); };
    undo->push(new JsonCommand(label, before, after, apply));
    sequence->modified = true;
    engine->Rebuild();
    RefreshEditorHeader();
    timeline->update();
    UpdateTitle();
}

void SequencerTab::ApplyLayersState(const nlohmann::json& layers)
{
    sequence->layers.clear();
    for(const auto& l : layers) sequence->layers.push_back(Seq::Layer::FromJson(l));
    if(sequence->layers.empty())
    {
        Seq::Layer def;
        def.id = "default";
        def.name = "Default Layer";
        def.isDefault = true;
        sequence->layers.push_back(def);
    }
    sequence->modified = true;
    engine->Rebuild();
    layersPanel->Refresh();
    RefreshEditorHeader();
    timeline->update();
    UpdateTitle();
}

void SequencerTab::InvalidateMarkDependents()
{
    for(const auto& e : sequence->effects)
    {
        if(SchemaHasMarks(e->typeId)) e->Touch();
    }
    engine->Rebuild();     /* also refreshes the render workers' copy of the marks */
}

std::string SequencerTab::DefaultLayerId() const
{
    for(const auto& l : sequence->layers) if(l.isDefault) return l.id;
    return sequence->layers.empty() ? std::string("default") : sequence->layers.front().id;
}

Seq::EffectPtr SequencerTab::CreateEffect(const std::string& type, const Seq::NodeId& row, double startMs, double durMs)
{
    if(!sequence || !tree || row.empty() || !tree->Find(row)) return nullptr;
    const Seq::EffectTypeInfo* info = Seq::EffectRegistry::Find(type);
    if(!info) return nullptr;
    auto e = std::make_shared<Seq::EffectInstance>();
    e->id = Seq::NewId();
    e->typeId = type;
    e->startMs = std::max(0.0, startMs);
    e->durationMs = std::max((double)sequence->frameMs, durMs);
    e->target = row;
    e->layerId = DefaultLayerId();     /* new effects start on the Default layer, not the last selected effect's */
    e->props = Seq::EffectRegistry::NewProps(type);
    info->create()->InitForTarget(e->props, *tree, row);
    sequence->effects.push_back(e);
    JsonMap before;
    before[e->id] = nlohmann::json();
    CommitEffects("Add " + QString::fromStdString(info->name), before);
    return e;
}

void SequencerTab::DeleteSelected()
{
    if(timeline->HasSelectedMarks())
    {
        timeline->DeleteSelectedMarks();
        return;
    }
    auto sel = timeline->SelectedEffects();
    if(sel.empty()) return;
    JsonMap before;
    for(const auto& e : sel) before[e->id] = e->ToJson();
    for(const auto& e : sel) sequence->effects.erase(std::remove(sequence->effects.begin(), sequence->effects.end(), e), sequence->effects.end());
    timeline->ClearSelection();
    CommitEffects(sel.size() == 1 ? "Delete effect" : "Delete effects", before);
}

void SequencerTab::CopySelected()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty()) return;
    double base = 1e18;
    for(const auto& e : sel) base = std::min(base, e->startMs);
    /* remember each effect's row relative to the topmost copied row, so a paste */
    /* lands on the same pattern of rows starting at the selected row             */
    std::vector<Seq::NodeId> vis = timeline->VisibleRows();
    auto rowOf = [&](const Seq::NodeId& id) -> int
    {
        auto it = std::find(vis.begin(), vis.end(), id);
        return it == vis.end() ? -1 : (int)(it - vis.begin());
    };
    int top = INT32_MAX;
    for(const auto& e : sel)
    {
        int r = rowOf(e->target);
        if(r >= 0) top = std::min(top, r);
    }
    nlohmann::json j;
    j["base"] = base;
    j["effects"] = nlohmann::json::array();
    for(const auto& e : sel)
    {
        nlohmann::json ej = e->ToJson();
        int r = rowOf(e->target);
        if(r >= 0 && top != INT32_MAX) ej["_rowOffset"] = r - top;
        j["effects"].push_back(ej);
    }
    auto* mime = new QMimeData;
    QByteArray data = QByteArray::fromStdString(j.dump());
    mime->setData(kClipMime, data);
    mime->setText(QString("%1 sequencer effect(s)").arg(sel.size()));
    QApplication::clipboard()->setMimeData(mime);
    statusLabel->setText(QString("Copied %1 effect(s)").arg(sel.size()));
}

void SequencerTab::CutSelected()
{
    CopySelected();
    auto sel = timeline->SelectedEffects();
    if(sel.empty()) return;
    JsonMap before;
    for(const auto& e : sel) before[e->id] = e->ToJson();
    for(const auto& e : sel) sequence->effects.erase(std::remove(sequence->effects.begin(), sequence->effects.end(), e), sequence->effects.end());
    timeline->ClearSelection();
    CommitEffects("Cut", before);
}

bool SequencerTab::Paste()
{
    const QMimeData* mime = QApplication::clipboard()->mimeData();
    if(!mime || !mime->hasFormat(kClipMime) || !sequence) return false;
    nlohmann::json j = nlohmann::json::parse(mime->data(kClipMime).toStdString(), nullptr, false);
    if(j.is_discarded() || !j.contains("effects")) return false;
    double base = j.value("base", 0.0);
    double offset = timeline->CursorMs() - base;
    /* with a row selected, the topmost copied row lands on it and the others keep */
    /* their spacing below it (rows past the bottom keep their original element)    */
    std::vector<Seq::NodeId> vis = timeline->VisibleRows();
    Seq::NodeId row = timeline->SelectedRow();
    auto sr = std::find(vis.begin(), vis.end(), row);
    int startRow = (sr != vis.end() && tree && tree->Find(row)) ? (int)(sr - vis.begin()) : -1;
    std::set<std::string> targets;
    for(const auto& ej : j["effects"]) targets.insert(ej.value("target", std::string()));
    bool retarget = targets.size() == 1 && startRow >= 0;
    JsonMap before;
    std::set<std::string> ids;
    for(auto ej : j["effects"])
    {
        ej["id"] = Seq::NewId();
        ej["start"] = std::max(0.0, ej.value("start", 0.0) + offset);
        if(startRow >= 0 && ej.contains("_rowOffset"))
        {
            int idx = startRow + ej["_rowOffset"].get<int>();
            if(idx >= 0 && idx < (int)vis.size()) ej["target"] = vis[idx];
        }
        else if(retarget)
        {
            ej["target"] = row;
        }
        ej.erase("_rowOffset");
        if(!sequence->FindLayer(ej.value("layer", std::string()))) ej["layer"] = sequence->layers.front().id;
        Seq::EffectPtr e = Seq::Sequence::EffectFromJson(ej);
        sequence->effects.push_back(e);
        before[e->id] = nlohmann::json();
        ids.insert(e->id);
    }
    CommitEffects("Paste", before);
    timeline->SelectEffects(ids);
    return !ids.empty();
}

void SequencerTab::DuplicateSelected()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty()) return;
    double first = 1e18, last = 0;
    for(const auto& e : sel)
    {
        first = std::min(first, e->startMs);
        last = std::max(last, e->EndMs());
    }
    double offset = last - first;
    JsonMap before;
    std::set<std::string> ids;
    for(const auto& src : sel)
    {
        nlohmann::json ej = src->ToJson();
        ej["id"] = Seq::NewId();
        ej["start"] = src->startMs + offset;
        Seq::EffectPtr e = Seq::Sequence::EffectFromJson(ej);
        sequence->effects.push_back(e);
        before[e->id] = nlohmann::json();
        ids.insert(e->id);
    }
    CommitEffects("Duplicate", before);
    timeline->SelectEffects(ids);
}

/*---------------------------------------------------------*\
| Repeat: copies of the selection at an exact interval      |
\*---------------------------------------------------------*/
void SequencerTab::RepeatSelected()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty() || !sequence) return;
    double first = 1e18, last = 0;
    for(const auto& e : sel)
    {
        first = std::min(first, e->startMs);
        last  = std::max(last, e->EndMs());
    }
    const double span = last - first;
    const Seq::TempoGrid& g = sequence->grid;
    const bool hasGrid = g.bpm > 0;
    auto sel2 = timeline->TimeSelection();
    const bool hasRange = sel2.second > sel2.first && sel2.second > first;

    QDialog dlg(this);
    dlg.setWindowTitle(QString("Repeat %1 effect(s)").arg(sel.size()));
    auto* form = new QFormLayout(&dlg);

    auto* every = new QComboBox;
    every->addItem("Back to back", 0);
    if(hasGrid)
    {
        every->addItem("Every sub-beat", 1);
        every->addItem("Every beat", 2);
        every->addItem("Every bar", 3);
        every->addItem("Every N beats", 4);
    }
    every->addItem("Custom interval", 5);
    form->addRow("Repeat", every);

    auto* beats = new QDoubleSpinBox;
    beats->setRange(0.125, 256);
    beats->setDecimals(3);
    beats->setValue(2);
    beats->setSuffix(" beats");
    form->addRow("Beats", beats);

    auto* custom = new QDoubleSpinBox;
    custom->setRange(1, 3600000);
    custom->setDecimals(3);
    custom->setSuffix(" ms");
    custom->setValue(std::max(1.0, span));
    form->addRow("Interval", custom);

    auto* until = new QComboBox;
    until->addItem("A number of copies", 0);
    if(hasRange) until->addItem("End of the time selection", 1);
    until->addItem("End of the sequence", 2);
    form->addRow("Until", until);

    auto* count = new QSpinBox;
    count->setRange(1, 9999);
    count->setValue(3);
    form->addRow("Copies", count);

    auto* info = new QLabel;
    form->addRow(info);

    auto interval = [&]() -> double
    {
        switch(every->currentData().toInt())
        {
            case 1: return g.BeatMs() / std::max(1, g.subdivisions);
            case 2: return g.BeatMs();
            case 3: return g.BeatMs() * std::max(1, g.beatsPerBar);
            case 4: return g.BeatMs() * beats->value();
            case 5: return custom->value();
            default: return span;
        }
    };
    auto limit = [&]() -> double
    {
        switch(until->currentData().toInt())
        {
            case 1: return sel2.second;
            case 2: return sequence->lengthMs;
            default: return 1e18;
        }
    };
    auto planned = [&]() -> int
    {
        double iv = interval();
        if(iv <= 0) return 0;
        if(until->currentData().toInt() == 0) return count->value();
        int n = 0;
        while(n < 100000 && first + (n + 1) * iv < limit() - 1e-6) n++;
        return n;
    };
    auto refresh = [&]()
    {
        int mode = every->currentData().toInt();
        beats->setEnabled(mode == 4);
        custom->setEnabled(mode == 5);
        count->setEnabled(until->currentData().toInt() == 0);
        double iv = interval();
        QString warn = iv < span - 1e-6 ? "  (shorter than the selection: copies overlap)" : "";
        info->setText(QString("Every %1 ms, %2 copies%3").arg(iv, 0, 'f', 3).arg(planned()).arg(warn));
    };
    connect(every, &QComboBox::currentIndexChanged, &dlg, refresh);
    connect(until, &QComboBox::currentIndexChanged, &dlg, refresh);
    connect(beats, &QDoubleSpinBox::valueChanged, &dlg, refresh);
    connect(custom, &QDoubleSpinBox::valueChanged, &dlg, refresh);
    connect(count, &QSpinBox::valueChanged, &dlg, refresh);
    refresh();

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(box);
    if(dlg.exec() != QDialog::Accepted) return;

    const double iv = interval();
    const int n = planned();
    if(iv <= 0 || n <= 0) return;
    JsonMap before;
    std::set<std::string> ids;
    for(int k = 1; k <= n; k++)
    {
        const double offset = k * iv;       /* from the original: no accumulated rounding */
        for(const auto& src : sel)
        {
            nlohmann::json ej = src->ToJson();
            ej["id"] = Seq::NewId();
            ej["start"] = src->startMs + offset;
            Seq::EffectPtr e = Seq::Sequence::EffectFromJson(ej);
            sequence->effects.push_back(e);
            before[e->id] = nlohmann::json();
            ids.insert(e->id);
        }
    }
    sequence->SortEffects();
    CommitEffects("Repeat", before);
    for(const auto& e : sel) ids.insert(e->id);
    timeline->SelectEffects(ids);
    statusLabel->setText(QString("Repeated %1 time(s), every %2 ms").arg(n).arg(iv, 0, 'f', 3));
}

/*---------------------------------------------------------*\
| Transforms                                                |
\*---------------------------------------------------------*/
void SequencerTab::ReverseSelected()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty() || !sequence) return;
    /* mirror inside the time selection if one covers the effects, else their own span */
    double first = 1e18, last = 0;
    for(const auto& e : sel)
    {
        first = std::min(first, e->startMs);
        last  = std::max(last, e->EndMs());
    }
    auto ts = timeline->TimeSelection();
    if(ts.second > ts.first && ts.first <= first && ts.second >= last)
    {
        first = ts.first;
        last = ts.second;
    }
    JsonMap before;
    for(const auto& e : sel)
    {
        before[e->id] = e->ToJson();
        std::lock_guard<std::mutex> lk(e->cacheMutex);
        e->startMs = std::max(0.0, first + last - e->EndMs());
        e->reverse = !e->reverse;
    }
    sequence->SortEffects();
    CommitEffects("Reverse", before);
    statusLabel->setText(QString("Reversed %1 effect(s)").arg(sel.size()));
}

void SequencerTab::InvertSelected()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty() || !sequence) return;
    JsonMap before;
    for(const auto& e : sel)
    {
        before[e->id] = e->ToJson();
        std::lock_guard<std::mutex> lk(e->cacheMutex);
        e->invert = !e->invert;
    }
    CommitEffects("Invert", before);
    statusLabel->setText(QString("Inverted %1 effect(s)").arg(sel.size()));
}

void SequencerTab::FlipRowsSelected()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty() || !sequence) return;
    std::vector<Seq::NodeId> vis = timeline->VisibleRows();
    auto rowOf = [&](const Seq::NodeId& id) -> int
    {
        auto it = std::find(vis.begin(), vis.end(), id);
        return it == vis.end() ? -1 : (int)(it - vis.begin());
    };
    int top = INT32_MAX, bottom = -1;
    for(const auto& e : sel)
    {
        int r = rowOf(e->target);
        if(r < 0) continue;
        top = std::min(top, r);
        bottom = std::max(bottom, r);
    }
    if(bottom <= top)
    {
        statusLabel->setText("Flip rows needs effects on more than one visible row");
        return;
    }
    JsonMap before;
    for(const auto& e : sel)
    {
        int r = rowOf(e->target);
        if(r < 0) continue;
        before[e->id] = e->ToJson();
        std::lock_guard<std::mutex> lk(e->cacheMutex);
        e->target = vis[top + bottom - r];
    }
    CommitEffects("Flip rows", before);
    statusLabel->setText(QString("Flipped %1 effect(s) across %2 rows").arg(before.size()).arg(bottom - top + 1));
}

void SequencerTab::ScaleSelected()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty() || !sequence) return;
    double first = 1e18, last = 0;
    for(const auto& e : sel)
    {
        first = std::min(first, e->startMs);
        last  = std::max(last, e->EndMs());
    }
    const double span = last - first;
    if(span < 1) return;
    auto ts = timeline->TimeSelection();
    const bool hasRange = ts.second - ts.first >= 1;

    QDialog dlg(this);
    dlg.setWindowTitle(QString("Scale timing of %1 effect(s)").arg(sel.size()));
    auto* form = new QFormLayout(&dlg);
    auto* mode = new QComboBox;
    mode->addItem("By percentage", 0);
    mode->addItem("To a length", 1);
    if(hasRange) mode->addItem("Fit the highlighted time range", 2);
    form->addRow("Scale", mode);
    auto* pct = new QDoubleSpinBox;
    pct->setRange(2, 5000);
    pct->setDecimals(2);
    pct->setSuffix(" %");
    pct->setValue(50);
    form->addRow("Percentage", pct);
    auto* len = new QDoubleSpinBox;
    len->setRange(0.01, 36000);
    len->setDecimals(3);
    len->setSuffix(" s");
    len->setValue(span / 1000.0);
    form->addRow("New length", len);
    auto* anchor = new QComboBox;
    anchor->addItem("Start of the pattern stays put", 0);
    anchor->addItem("End of the pattern stays put", 1);
    anchor->addItem("Middle stays put", 2);
    form->addRow("Keep", anchor);
    auto* lengths = new QCheckBox("Scale effect lengths too (off: only the gaps between starts change)");
    lengths->setChecked(true);
    form->addRow(lengths);
    auto* info = new QLabel;
    form->addRow(info);
    auto factor = [&]() -> double
    {
        switch(mode->currentData().toInt())
        {
            case 1: return len->value() * 1000.0 / span;
            case 2: return (ts.second - ts.first) / span;
            default: return pct->value() / 100.0;
        }
    };
    auto refresh = [&]()
    {
        int m = mode->currentData().toInt();
        pct->setEnabled(m == 0);
        len->setEnabled(m == 1);
        anchor->setEnabled(m != 2);
        info->setText(QString("%1 -> %2  (%3%)").arg(FormatTime(span)).arg(FormatTime(span * factor())).arg(factor() * 100, 0, 'f', 1));
    };
    connect(mode, &QComboBox::currentIndexChanged, &dlg, refresh);
    connect(pct, &QDoubleSpinBox::valueChanged, &dlg, refresh);
    connect(len, &QDoubleSpinBox::valueChanged, &dlg, refresh);
    refresh();
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(box);
    if(dlg.exec() != QDialog::Accepted) return;

    const double f = factor();
    double pivot = first, target = first;
    if(mode->currentData().toInt() == 2) { pivot = first; target = ts.first; }
    else if(anchor->currentData().toInt() == 1) { pivot = last; target = last; }
    else if(anchor->currentData().toInt() == 2) { pivot = target = (first + last) / 2; }
    const double minDur = std::max(1, sequence->frameMs);
    JsonMap before;
    for(const auto& e : sel)
    {
        before[e->id] = e->ToJson();
        std::lock_guard<std::mutex> lk(e->cacheMutex);
        double ns = target + (e->startMs - pivot) * f;
        e->startMs = std::max(0.0, ns);
        if(lengths->isChecked()) e->durationMs = std::max(minDur, e->durationMs * f);
    }
    sequence->SortEffects();
    CommitEffects("Scale timing", before);
    statusLabel->setText(QString("Scaled %1 effect(s) to %2%").arg(sel.size()).arg(f * 100, 0, 'f', 1));
}

void SequencerTab::SplitAtCursor()
{
    double t = timeline->CursorMs();
    JsonMap before;
    std::set<std::string> ids;
    for(const auto& e : timeline->SelectedEffects())
    {
        if(t <= e->startMs + sequence->frameMs || t >= e->EndMs() - sequence->frameMs) continue;
        before[e->id] = e->ToJson();
        nlohmann::json ej = e->ToJson();
        ej["id"] = Seq::NewId();
        ej["start"] = t;
        ej["duration"] = e->EndMs() - t;
        e->durationMs = t - e->startMs;
        Seq::EffectPtr n = Seq::Sequence::EffectFromJson(ej);
        sequence->effects.push_back(n);
        before[n->id] = nlohmann::json();
        ids.insert(e->id);
        ids.insert(n->id);
    }
    if(before.empty())
    {
        statusLabel->setText("Place the cursor inside the selected effects to split them.");
        return;
    }
    CommitEffects("Split effects", before);
    timeline->SelectEffects(ids);
}

void SequencerTab::AlignStarts()
{
    auto sel = timeline->SelectedEffects();
    if(sel.size() < 2) return;
    double t = timeline->CursorMs();
    JsonMap before;
    for(const auto& e : sel) before[e->id] = e->ToJson();
    for(const auto& e : sel) e->startMs = t;
    CommitEffects("Align starts to cursor", before);
}

void SequencerTab::AlignEnds(bool stretch)
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty() || (!stretch && sel.size() < 2)) return;
    const double t = timeline->CursorMs();
    const double minLen = std::max(1, sequence->frameMs);
    JsonMap before;
    int skipped = 0;
    for(const auto& e : sel)
    {
        if(stretch && t - e->startMs < minLen) { skipped++; continue; }    /* would end before it starts */
        if(!stretch && t - e->durationMs < 0) { skipped++; continue; }     /* would start before 0 */
        before[e->id] = e->ToJson();
        std::lock_guard<std::mutex> lk(e->cacheMutex);
        if(stretch) e->durationMs = t - e->startMs;
        else        e->startMs = t - e->durationMs;
    }
    if(before.empty())
    {
        statusLabel->setText(stretch ? "Place the cursor after the effects' starts" : "The effects would start before 0");
        return;
    }
    sequence->SortEffects();
    CommitEffects(stretch ? "Extend ends to cursor" : "Align ends to cursor", before);
    QString msg = QString("%1 %2 effect(s) to end at %3").arg(stretch ? "Stretched" : "Moved").arg(before.size()).arg(FormatTime(t));
    if(skipped) msg += QString(", %1 skipped").arg(skipped);
    statusLabel->setText(msg);
}

void SequencerTab::DistributeSelected()
{
    auto sel = timeline->SelectedEffects();
    auto ts = timeline->TimeSelection();
    const bool ranged = ts.second - ts.first >= 1;
    if(sel.empty() || (sel.size() < 2 && !ranged)) return;
    /* in time order; effects that start together go top row first, so a */
    /* stack across rows becomes a cascade down them                      */
    std::vector<Seq::NodeId> vis = timeline->VisibleRows();
    auto rowOf = [&](const Seq::NodeId& id)
    {
        auto it = std::find(vis.begin(), vis.end(), id);
        return (int)(it - vis.begin());
    };
    std::stable_sort(sel.begin(), sel.end(), [&](const Seq::EffectPtr& a, const Seq::EffectPtr& b)
    {
        if(std::fabs(a->startMs - b->startMs) > 0.5) return a->startMs < b->startMs;
        return rowOf(a->target) < rowOf(b->target);
    });
    /* the highlighted part of the song if there is one, else the effects' own span */
    double first = sel.front()->startMs, last = 0;
    for(const auto& e : sel) last = std::max(last, e->EndMs());
    if(ranged)
    {
        first = ts.first;
        last = ts.second;
    }
    double dur = (last - first) / sel.size();
    JsonMap before;
    for(const auto& e : sel) before[e->id] = e->ToJson();
    for(size_t i = 0; i < sel.size(); i++)
    {
        sel[i]->startMs = first + i * dur;
        sel[i]->durationMs = dur;
    }
    sequence->SortEffects();
    CommitEffects("Distribute effects", before);
    statusLabel->setText(QString("Distributed %1 effect(s) over %2, %3 each%4")
                             .arg(sel.size()).arg(FormatTime(last - first)).arg(FormatTime(dur))
                             .arg(ranged ? " (time selection)" : ""));
}

void SequencerTab::FillToMarks()
{
    std::string type = timeline->armedType;
    Seq::NodeId row = timeline->SelectedRow();
    const Seq::MarkCollection* mc = sequence->FindMarks(timeline->activeMarks);
    if(type.empty() || row.empty() || !mc || mc->marks.size() < 1 || !tree || !tree->Find(row))
    {
        statusLabel->setText("Choose an effect in the palette, a row and an active mark collection first.");
        return;
    }
    auto sel = timeline->TimeSelection();
    bool ranged = sel.second > sel.first;
    std::vector<double> ts;
    for(const auto& m : mc->marks)
    {
        if(ranged && (m.startMs < sel.first || m.startMs > sel.second)) continue;
        ts.push_back(m.startMs);
    }
    if(ts.empty()) return;
    const Seq::EffectTypeInfo* info = Seq::EffectRegistry::Find(type);
    if(!info) return;
    JsonMap before;
    std::set<std::string> ids;
    for(size_t i = 0; i < ts.size(); i++)
    {
        double end = i + 1 < ts.size() ? ts[i + 1] : (ranged ? sel.second : std::min(sequence->lengthMs, ts[i] + timeline->defaultEffectMs));
        if(end - ts[i] < sequence->frameMs) continue;
        auto e = std::make_shared<Seq::EffectInstance>();
        e->id = Seq::NewId();
        e->typeId = type;
        e->startMs = ts[i];
        e->durationMs = end - ts[i];
        e->target = row;
        e->layerId = DefaultLayerId();
        e->props = Seq::EffectRegistry::NewProps(type);
        info->create()->InitForTarget(e->props, *tree, row);
        sequence->effects.push_back(e);
        before[e->id] = nlohmann::json();
        ids.insert(e->id);
    }
    CommitEffects("Fill effects between marks", before);
    timeline->SelectEffects(ids);
}

void SequencerTab::SetSelectedLayer(const std::string& layerId)
{
    JsonMap before;
    for(const auto& e : timeline->SelectedEffects())
    {
        if(e->layerId == layerId) continue;
        before[e->id] = e->ToJson();
        e->layerId = layerId;
    }
    if(!before.empty()) CommitEffects("Change layer", before);
}

/*---------------------------------------------------------*\
| Library links: effects that reference a library curve or  |
| gradient follow the library (Vixen's linked items).       |
\*---------------------------------------------------------*/
static bool ResolveLinks(Seq::PropertyBag& bag)
{
    const Seq::Settings& st = Seq::Settings::Get();
    bool changed = false;
    for(auto& kv : bag.values)
    {
        Seq::PropValue& v = kv.second;
        if(auto* c = std::get_if<Seq::Curve>(&v))
        {
            if(c->LibraryReferenceName.empty()) continue;
            Seq::Curve r = st.ResolveCurve(*c);
            if(!(r == *c))
            {
                *c = r;
                changed = true;
            }
        }
        else if(auto* g = std::get_if<Seq::ColorGradient>(&v))
        {
            if(g->LibraryReferenceName.empty()) continue;
            Seq::ColorGradient r = st.ResolveGradient(*g);
            if(!(r == *g))
            {
                *g = r;
                changed = true;
            }
        }
        else if(auto* gl = std::get_if<std::vector<Seq::ColorGradient>>(&v))
        {
            for(auto& g2 : *gl)
            {
                if(g2.LibraryReferenceName.empty()) continue;
                Seq::ColorGradient r = st.ResolveGradient(g2);
                if(!(r == g2))
                {
                    g2 = r;
                    changed = true;
                }
            }
        }
        else if(auto* bl = std::get_if<Seq::BagList>(&v))
        {
            for(auto& item : bl->items)
            {
                if(!item) continue;
                Seq::PropertyBag copy = item->Clone();
                if(ResolveLinks(copy))
                {
                    item = std::make_shared<Seq::PropertyBag>(copy);
                    changed = true;
                }
            }
        }
    }
    return changed;
}

void SequencerTab::UpdateLibraryLinks()
{
    if(!sequence) return;
    bool any = false;
    for(const auto& e : sequence->effects)
    {
        bool changed;
        {
            std::lock_guard<std::mutex> lk(e->cacheMutex);
            changed = ResolveLinks(e->props);
        }
        if(changed)
        {
            e->Touch();
            any = true;
        }
    }
    if(any)
    {
        engine->Rebuild();
        timeline->update();
    }
}

/*---------------------------------------------------------*\
| Effect editor                                             |
\*---------------------------------------------------------*/
void SequencerTab::RefreshEditor()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty())
    {
        editor->SetBag(nullptr);
        RefreshEditorHeader();
        return;
    }
    /* target depth for Vixen's targeting visibility rules (leaf = 1) */
    Seq::EditContext::targetDepth = tree && tree->Find(sel.front()->target) ? tree->MaxChildDepth(sel.front()->target) + 1 : -1;
    editor->SetBag(&sel.front()->props);
    RefreshEditorHeader();
    RefreshPresets();
}

void SequencerTab::RefreshEditorHeader()
{
    edLoading = true;
    auto sel = timeline->SelectedEffects();
    edLayer->clear();
    if(sequence)
    {
        for(int i = (int)sequence->layers.size() - 1; i >= 0; i--)
        {
            edLayer->addItem(QString::fromStdString(sequence->layers[i].name), QString::fromStdString(sequence->layers[i].id));
        }
    }
    bool has = !sel.empty();
    edStart->setEnabled(has);
    edDuration->setEnabled(has);
    edPresets->setEnabled(has);
    if(!has)
    {
        edTitle->setText("No effect selected. Drag an effect from the palette onto a row.");
        edLayer->setCurrentIndex(0);
        edLoading = false;
        return;
    }
    const Seq::EffectPtr& e = sel.front();
    const Seq::EffectTypeInfo* info = Seq::EffectRegistry::Find(e->typeId);
    QString name = info ? QString::fromStdString(info->name) : QString::fromStdString(e->typeId) + " (unknown)";
    int same = 0;
    for(const auto& s : sel) if(s->typeId == e->typeId) same++;
    QString target;
    if(tree)
    {
        const Seq::ElementNode* n = tree->Find(e->target);
        target = n ? QString::fromStdString(n->name) : QString("missing element");
    }
    if(sel.size() == 1) edTitle->setText(name + " on " + target);
    else edTitle->setText(QString("%1 - editing %2 of %3 selected (same type)").arg(name).arg(same).arg(sel.size()));
    edStart->setValue(e->startMs / 1000.0);
    edDuration->setValue(e->durationMs / 1000.0);
    int li = edLayer->findData(QString::fromStdString(e->layerId));
    edLayer->setCurrentIndex(li >= 0 ? li : edLayer->count() - 1);
    edLoading = false;
}

void SequencerTab::OnPropertyEdited(const std::string& key, const Seq::PropValue& v)
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty()) return;
    std::string type = sel.front()->typeId;
    JsonMap before;
    std::string ids;
    bool linked = false;
    for(const auto& e : sel)
    {
        if(e->typeId != type) continue;
        before[e->id] = e->ToJson();
        ids += e->id;
        {
            std::lock_guard<std::mutex> lk(e->cacheMutex);
            const Seq::PropDesc* d = e->props.schema ? e->props.schema->Find(key) : nullptr;
            Seq::PropValue old = e->props.Has(key) ? e->props.Get(key) : Seq::PropValue();
            e->props.Set(key, v);
            if(d && d->onChanged && !(old == v))
            {
                d->onChanged(e->props, old);
                linked = true;
            }
        }
    }
    CommitEffects("Edit " + QString::fromStdString(key), before, "prop:" + key + ":" + ids);
    /* a linked change edits other properties: show their new values */
    /* (deferred: the editing widget is still inside its signal) */
    if(linked) QTimer::singleShot(0, this, [this]() { RefreshEditor(); });
    else editor->RefreshVisibility();
    /* a library item may have been saved from the editor */
    UpdateLibraryLinks();
}

void SequencerTab::RefreshPresets()
{
    edPresets->clear();
    auto sel = timeline->SelectedEffects();
    if(sel.empty()) return;
    const auto& all = Seq::Settings::Get().presets;
    auto it = all.find(sel.front()->typeId);
    if(it == all.end()) return;
    for(const auto& p : it->second) edPresets->addItem(QString::fromStdString(p.first));
}

void SequencerTab::ApplyPreset()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty() || edPresets->currentIndex() < 0) return;
    std::string type = sel.front()->typeId;
    const auto& all = Seq::Settings::Get().presets;
    auto t = all.find(type);
    if(t == all.end()) return;
    auto p = t->second.find(edPresets->currentText().toStdString());
    if(p == t->second.end()) return;
    JsonMap before;
    for(const auto& e : sel)
    {
        if(e->typeId != type) continue;
        before[e->id] = e->ToJson();
        std::lock_guard<std::mutex> lk(e->cacheMutex);
        e->props.FromJson(p->second);
    }
    CommitEffects("Apply preset", before);
}

void SequencerTab::SavePreset()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty()) return;
    bool ok = false;
    QString n = QInputDialog::getText(this, "Save preset", "Preset name:", QLineEdit::Normal, edPresets->currentText(), &ok);
    if(!ok || n.trimmed().isEmpty()) return;
    Seq::Settings::Get().presets[sel.front()->typeId][n.trimmed().toStdString()] = sel.front()->props.ToJson();
    Seq::Settings::Get().Save();
    RefreshPresets();
    edPresets->setCurrentText(n.trimmed());
}

void SequencerTab::DeletePreset()
{
    auto sel = timeline->SelectedEffects();
    if(sel.empty() || edPresets->currentIndex() < 0) return;
    auto& all = Seq::Settings::Get().presets;
    auto t = all.find(sel.front()->typeId);
    if(t == all.end()) return;
    t->second.erase(edPresets->currentText().toStdString());
    Seq::Settings::Get().Save();
    RefreshPresets();
}

/*---------------------------------------------------------*\
| Playback                                                  |
\*---------------------------------------------------------*/
void SequencerTab::UpdatePlayRange()
{
    if(!sequence) return;
    auto sel = timeline->TimeSelection();
    bool ranged = sel.second > sel.first;
    double s = ranged ? sel.first : 0;
    double e = ranged ? sel.second : sequence->lengthMs;
    engine->SetLoop(actLoop && actLoop->isChecked(), s, e);
    engine->SetPlayRange(s, ranged ? e : -1);
}

void SequencerTab::Play()
{
    UpdatePlayRange();
    auto sel = timeline->TimeSelection();
    double start = timeline->CursorMs();
    if(sel.second > sel.first && (start < sel.first || start >= sel.second)) start = sel.first;
    if(sequence && start >= sequence->lengthMs) start = 0;
    engine->player().Play(start);
}

void SequencerTab::TogglePlay()
{
    if(shutDown) return;
    if(engine->player().IsPlaying())
    {
        /* the cursor is the start position: the play head returns to it */
        engine->player().Stop();
        timeline->SetPlayheadMs(-1, false);
        engine->SetScrubMs(timeline->CursorMs());
    }
    else
    {
        Play();
    }
}

void SequencerTab::StopPlayback()
{
    if(shutDown) return;
    engine->player().Stop();
    timeline->SetPlayheadMs(-1, false);
    engine->SetScrubMs(timeline->CursorMs());
}

void SequencerTab::Tick()
{
    bool playing = engine->player().IsPlaying();
    if(playing)
    {
        double pos = engine->player().PositionMs();
        timeline->SetPlayheadMs(pos, true);
        timeLabel->setText(FormatTime(pos));
    }
    else if(wasPlaying)
    {
        timeline->SetPlayheadMs(-1, false);
        timeLabel->setText(FormatTime(timeline->CursorMs()));
    }
    if(playing != wasPlaying) actPlay->setText(playing ? "Pause" : "Play");
    wasPlaying = playing;

    preview->Tick();

    int pending = engine->PendingRenders();
    if(pending != lastPending)
    {
        if(pending > 0) statusLabel->setText(QString("Rendering %1 effect(s)...").arg(pending));
        else if(lastPending > 0) statusLabel->setText("Ready");
        lastPending = pending;
        timeline->update();
    }
    else if(pending > 0)
    {
        static int n = 0;
        if(++n % 10 == 0) timeline->update();
    }
    if(engine->OutputEnabled() && !actOutput->isChecked()) actOutput->setChecked(true);
}
