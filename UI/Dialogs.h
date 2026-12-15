/*---------------------------------------------------------*\
| Dialogs.h                                                 |
|                                                           |
|   Sequence settings, the layer (mixing filter) manager,   |
|   the mark collection manager and display setup.          |
\*---------------------------------------------------------*/

#pragma once

#include <QWidget>
#include <functional>
#include <nlohmann/json.hpp>
#include "Engine.h"
#include "Sequence.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QSpinBox;

namespace SeqUi
{

class ColorButton;

/*---------------------------------------------------------*\
| Sequence settings                                         |
\*---------------------------------------------------------*/
struct SequenceSettings
{
    std::string name;
    double      lengthMs = 60000;
    int         frameMs  = 50;
    std::string audioPath;
};

bool EditSequenceSettings(QWidget* parent, SequenceSettings& s);

/*---------------------------------------------------------*\
| Layers                                                    |
\*---------------------------------------------------------*/
class LayersPanel : public QWidget
{
    Q_OBJECT
public:
    explicit LayersPanel(QWidget* parent = nullptr);
    void    SetSequence(Seq::SequencePtr s);
    void    Refresh();

    /* called after the sequence's layers were changed */
    std::function<void(const QString& label, const nlohmann::json& layersBefore)> onChanged;

    static nlohmann::json LayersJson(const Seq::Sequence& s);

private:
    Seq::SequencePtr    seq;
    QListWidget*        list;
    QLineEdit*          name;
    QCheckBox*          enabled;
    QComboBox*          filter;
    QWidget*            params;
    QDoubleSpinBox*     lower;
    QDoubleSpinBox*     upper;
    ColorButton*        keyColor;
    QDoubleSpinBox*     hueTol;
    QDoubleSpinBox*     satTol;
    QCheckBox*          transparentZero;
    QCheckBox*          excludeZero;
    QCheckBox*          requiresPartner;
    QLabel*             help;
    QFormLayout*        form;
    bool                loading = false;

    int     CurrentIndex() const;           /* index into seq->layers */
    void    LoadCurrent();
    void    Apply(const QString& label, const std::function<void(Seq::Layer&)>& fn);
    void    UpdateParamVisibility();
};

/*---------------------------------------------------------*\
| Mark collections                                          |
\*---------------------------------------------------------*/
class MarksPanel : public QWidget
{
    Q_OBJECT
public:
    explicit MarksPanel(QWidget* parent = nullptr);
    void    SetSequence(Seq::SequencePtr s);
    void    SetEngine(Seq::Engine* e) { engine = e; }
    void    Refresh();
    void    SetActive(const std::string& id);

    std::function<void(const QString& label, const nlohmann::json& marksBefore)> onChanged;
    std::function<void(const std::string& id)> onActiveChanged;
    std::function<double()> cursorMs;
    std::function<std::pair<double,double>()> timeSelection;

private:
    Seq::SequencePtr    seq;
    Seq::Engine*        engine = nullptr;
    QListWidget*        list;
    QLineEdit*          name;
    ColorButton*        color;
    QComboBox*          type;
    QCheckBox*          visible;
    QCheckBox*          locked;
    QCheckBox*          showGrid;
    QCheckBox*          showBar;
    QSpinBox*           lineWidth;
    QLabel*             count;
    bool                loading = false;

    Seq::MarkCollection* Current();
    void    LoadCurrent();
    void    Apply(const QString& label, const std::function<void(Seq::MarkCollection&)>& fn);

    void    AddCollection();
    void    RemoveCollection();
    void    BeatGridDialog();
    void    DetectBeatsDialog();
    void    DetectOnsetsDialog();
    void    ImportLabels();
    void    ExportLabels();
    void    ShiftMarks();
};

/*---------------------------------------------------------*\
| Display setup: groups, names and orientation              |
\*---------------------------------------------------------*/
bool EditDisplaySetup(QWidget* parent, Seq::TreePtr tree, Seq::DisplayConfig& cfg);

}
