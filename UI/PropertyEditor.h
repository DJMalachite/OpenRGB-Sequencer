/*---------------------------------------------------------*\
| PropertyEditor.h                                          |
|                                                           |
|   Builds an editing form from a PropertyBag's schema,     |
|   grouped by category like Vixen's effect editor.         |
\*---------------------------------------------------------*/

#pragma once

#include <QScrollArea>
#include <functional>
#include <map>
#include "Property.h"

class QFormLayout;
class QLabel;
class QVBoxLayout;

namespace SeqUi
{

class PropertyEditor : public QScrollArea
{
    Q_OBJECT
public:
    explicit PropertyEditor(QWidget* parent = nullptr);

    using MarkList = std::vector<std::pair<std::string, std::string>>;   /* id, name */

    /* Show a bag. The editor reads `bag` but never writes it; */
    /* edits are reported through onEdited and the owner      */
    /* updates the bag before returning.                      */
    void    SetBag(const Seq::PropertyBag* bag);
    void    Clear();
    void    RefreshVisibility();

    std::function<void(const std::string& key, const Seq::PropValue& v)> onEdited;
    std::function<MarkList()> markProvider;

    /* Options for Choice properties: (value, label) pairs for a source key. */
    /* Shared by every editor, including nested ObjectList dialogs.          */
    using ChoiceList = std::vector<std::pair<std::string, std::string>>;
    static std::function<ChoiceList(const std::string& source, const Seq::PropertyBag& bag)> choiceProvider;

    /* Optional header widget shown above the properties */
    void    SetHeader(QWidget* w);

private:
    const Seq::PropertyBag*     bag = nullptr;
    QWidget*                    container = nullptr;
    QVBoxLayout*                layout = nullptr;
    QWidget*                    header = nullptr;

    struct Row
    {
        QLabel*  label  = nullptr;
        QWidget* editor = nullptr;
        const Seq::PropDesc* desc = nullptr;
    };
    std::vector<Row>            rows;

    QWidget*    MakeEditor(const Seq::PropDesc& d, QWidget* parent);
    void        Emit(const std::string& key, const Seq::PropValue& v);
};

/* Edit one ObjectList item in a modal dialog; returns true on OK */
bool EditBagDialog(QWidget* parent, const QString& title, Seq::PropertyBag& bag, std::function<PropertyEditor::MarkList()> marks);

}
