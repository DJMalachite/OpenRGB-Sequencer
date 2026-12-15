/*---------------------------------------------------------*\
| SequencerTab.h                                            |
|                                                           |
|   Main sequencer window: toolbar, effect palette,         |
|   timeline, effect editor, preview, marks and layers.     |
\*---------------------------------------------------------*/

#pragma once

#include <QWidget>
#include <memory>
#include <nlohmann/json.hpp>
#include "Engine.h"
#include "Sequence.h"
#include "Timeline.h"

class OpenRGBPluginAPIInterface;
class QAction;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QMenu;
class QPushButton;
class QSlider;
class QTabWidget;
class QTimer;
class QToolBar;
class QUndoStack;

namespace SeqUi
{
class EffectPalette;
class LayersPanel;
class MarksPanel;
class PreviewWidget;
class PropertyEditor;
}

class SequencerTab : public QWidget
{
    Q_OBJECT

public:
    explicit SequencerTab(OpenRGBPluginAPIInterface* api, QWidget* parent = nullptr);
    ~SequencerTab() override;

    void    UpdateControllers();
    void    DetachDevices();
    void    Shutdown();

    /*-----------------------------------------------------*\
    | Undo plumbing (used by the command classes)           |
    \*-----------------------------------------------------*/
    void    ApplyEffectsState(const SeqUi::JsonMap& state);
    void    ApplyMarksState(const nlohmann::json& marks);
    void    ApplyLayersState(const nlohmann::json& layers);

public slots:
    void    TogglePlay();
    void    StopPlayback();

protected:
    void    showEvent(QShowEvent* ev) override;
    bool    eventFilter(QObject* obj, QEvent* ev) override;

private:
    QWidget*    guardedWindow = nullptr;
    QWidget*    previewPage = nullptr;      /* the Preview tab's contents */
    QWidget*    previewWindow = nullptr;    /* set while the preview is popped out */
    QPushButton* popBtn = nullptr;
    void        PopOutPreview();
    void        DockPreview();    /* OpenRGB's main window: closing it asks to save */
    bool        MinimizeOnClose() const;
    OpenRGBPluginAPIInterface*  api;
    std::unique_ptr<Seq::Engine> engine;
    Seq::SequencePtr            sequence;
    Seq::TreePtr                tree;
    bool                        shutDown = false;

    /* widgets */
    QToolBar*                   toolbar;
    SeqUi::EffectPalette*       palette;
    SeqUi::TimelineWidget*      timeline;
    QTabWidget*                 sideTabs;
    SeqUi::PropertyEditor*      editor;
    SeqUi::PreviewWidget*       preview;
    SeqUi::MarksPanel*          marksPanel;
    SeqUi::LayersPanel*         layersPanel;
    QLabel*                     timeLabel;
    QLabel*                     statusLabel;
    QTimer*                     uiTimer;
    QUndoStack*                 undo;
    QMenu*                      recentMenu;

    /* effect editor header */
    QWidget*                    editorHeader;
    QLabel*                     edTitle;
    QDoubleSpinBox*             edStart;
    QDoubleSpinBox*             edDuration;
    QComboBox*                  edLayer;
    QComboBox*                  edPresets;
    bool                        edLoading = false;

    /* actions */
    QAction*                    actPlay;
    QAction*                    actLoop;
    QAction*                    actOutput;
    QAction*                    actSnap;
    QAction*                    actDraw;
    QSlider*                    brightness;
    QDoubleSpinBox*             gammaSpin;
    QComboBox*                  speedCombo;

    int                         lastPending = -1;
    bool                        wasPlaying = false;

    /* building */
    void    BuildUi();
    void    BuildToolbar();
    QWidget* BuildEditorHeader();

    /* file */
    void    NewSequence();
    void    OpenSequence(const QString& path = QString());
    bool    SaveSequence(bool saveAs);
    bool    MaybeSave();
    void    SetSequence(Seq::SequencePtr s);
    void    LoadAudio();
    void    UpdateTitle();
    void    RefreshRecent();
    void    EditSettings();
    void    EditDisplay();
    void    ImportVixen();
    void    RepeatSelected();
    void    ScaleSelected();        /* stretch or squash the selected pattern in time */
    void    ReverseSelected();      /* mirror in time: positions and playback */
    void    InvertSelected();       /* mirror each effect along its LEDs */
    void    FlipRowsSelected();     /* top row to bottom row */
    void    EditBeatGrid();
    void    DetectTempo();
    void    GridChanged();

    /* edits */
    void    CommitEffects(const QString& label, const SeqUi::JsonMap& before, const std::string& mergeKey = std::string());
    void    CommitMarks(const QString& label, const nlohmann::json& before);
    void    CommitLayers(const QString& label, const nlohmann::json& before);
    std::string    DefaultLayerId() const;
    Seq::EffectPtr CreateEffect(const std::string& type, const Seq::NodeId& row, double startMs, double durMs);
    void    DeleteSelected();
    void    CopySelected();
    void    CutSelected();
    bool    Paste();        /* true when something was pasted (it is then selected) */
    void    DuplicateSelected();
    void    SplitAtCursor();
    void    AlignStarts();
    void    AlignEnds(bool stretch);    /* end at the cursor: move (keep length) or stretch (keep start) */
    void    DistributeSelected();
    void    FillToMarks();
    void    SetSelectedLayer(const std::string& layerId);
    void    InvalidateMarkDependents();
    void    UpdateLibraryLinks();
    void    AfterModelChange(bool refreshEditor = true);

    /* effect editor */
    void    RefreshEditor();
    void    RefreshEditorHeader();
    void    OnPropertyEdited(const std::string& key, const Seq::PropValue& v);
    void    RefreshPresets();
    void    ApplyPreset();
    void    SavePreset();
    void    DeletePreset();

    /* playback */
    void    Tick();
    void    Play();
    void    UpdatePlayRange();
    void    OnPreviewMoved(const std::string& key, int dx, int dy);
    void    SaveUiState();
};
