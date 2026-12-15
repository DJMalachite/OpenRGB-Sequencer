#include "PropertyEditor.h"
#include <algorithm>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFontDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include "Widgets.h"

namespace SeqUi
{

PropertyEditor::PropertyEditor(QWidget* parent) : QScrollArea(parent)
{
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    Clear();
}

void PropertyEditor::SetHeader(QWidget* w)
{
    header = w;
}

void PropertyEditor::Clear()
{
    bag = nullptr;
    rows.clear();
    if(header) header->setParent(nullptr);
    container = new QWidget();
    layout = new QVBoxLayout(container);
    layout->setContentsMargins(4, 4, 4, 4);
    if(header)
    {
        layout->addWidget(header);
        header->show();
    }
    layout->addStretch();
    setWidget(container);
}

void PropertyEditor::Emit(const std::string& key, const Seq::PropValue& v)
{
    if(onEdited) onEdited(key, v);
    RefreshVisibility();
}

void PropertyEditor::RefreshVisibility()
{
    if(!bag) return;
    for(Row& r : rows)
    {
        bool vis = bag->IsVisible(*r.desc);
        if(r.label) r.label->setVisible(vis);
        if(r.editor) r.editor->setVisible(vis);
        if(r.desc->type == Seq::PropType::Info && r.editor && r.desc->info)
        {
            if(QLabel* l = qobject_cast<QLabel*>(r.editor)) l->setText(QString::fromStdString(r.desc->info(*bag)));
        }
    }
    /* hide category boxes whose rows are all hidden */
    for(QGroupBox* g : container->findChildren<QGroupBox*>(QString(), Qt::FindDirectChildrenOnly))
    {
        bool any = false;
        for(Row& r : rows)
        {
            if(r.editor && r.editor->parentWidget() == g && bag->IsVisible(*r.desc)) any = true;
        }
        g->setVisible(any);
    }
}

void PropertyEditor::SetBag(const Seq::PropertyBag* b)
{
    Clear();
    bag = b;
    if(!bag || !bag->schema) return;

    /* categories in first-seen order */
    std::vector<std::string> cats;
    for(const Seq::PropDesc& d : bag->schema->props)
    {
        if(std::find(cats.begin(), cats.end(), d.category) == cats.end()) cats.push_back(d.category);
    }

    int insertAt = header ? 1 : 0;
    for(const std::string& cat : cats)
    {
        QGroupBox* box = new QGroupBox(QString::fromStdString(cat.empty() ? std::string("General") : cat), container);
        QFormLayout* form = new QFormLayout(box);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setLabelAlignment(Qt::AlignLeft);
        for(const Seq::PropDesc& d : bag->schema->props)
        {
            if(d.category != cat) continue;
            QWidget* ed = MakeEditor(d, box);
            QLabel* lab = new QLabel(QString::fromStdString(d.name), box);
            if(!d.description.empty())
            {
                lab->setToolTip(QString::fromStdString(d.description));
                ed->setToolTip(QString::fromStdString(d.description));
            }
            form->addRow(lab, ed);
            rows.push_back({lab, ed, &d});
        }
        layout->insertWidget(insertAt++, box);
    }
    RefreshVisibility();
}

QWidget* PropertyEditor::MakeEditor(const Seq::PropDesc& d, QWidget* parent)
{
    const std::string key = d.key;
    const Seq::PropertyBag* b = bag;

    switch(d.type)
    {
        case Seq::PropType::Bool:
        {
            QCheckBox* cb = new QCheckBox(parent);
            cb->setChecked(b->B(key));
            connect(cb, &QCheckBox::toggled, this, [this, key](bool v) { Emit(key, v); });
            return cb;
        }
        case Seq::PropType::Int:
        {
            QWidget* w = new QWidget(parent);
            QHBoxLayout* h = new QHBoxLayout(w);
            h->setContentsMargins(0, 0, 0, 0);
            QSlider* s = new QSlider(Qt::Horizontal, w);
            QSpinBox* sp = new QSpinBox(w);
            s->setRange((int)d.min, (int)d.max);
            sp->setRange((int)d.min, (int)d.max);
            s->setValue(b->I(key));
            sp->setValue(b->I(key));
            h->addWidget(s, 1);
            h->addWidget(sp);
            connect(s, &QSlider::valueChanged, sp, &QSpinBox::setValue);
            connect(sp, QOverload<int>::of(&QSpinBox::valueChanged), s, &QSlider::setValue);
            connect(s, &QSlider::sliderReleased, this, [this, key, s]() { Emit(key, s->value()); });
            connect(sp, &QSpinBox::editingFinished, this, [this, key, sp]() { Emit(key, sp->value()); });
            connect(s, &QSlider::actionTriggered, this, [this, key, s](int action)
            {
                if(action != QAbstractSlider::SliderMove && !s->isSliderDown())
                {
                    QMetaObject::invokeMethod(this, [this, key, s]() { Emit(key, s->value()); }, Qt::QueuedConnection);
                }
            });
            return w;
        }
        case Seq::PropType::Double:
        {
            QDoubleSpinBox* sp = new QDoubleSpinBox(parent);
            sp->setDecimals(d.decimals);
            sp->setRange(d.min, d.max);
            sp->setSingleStep(d.decimals > 0 ? std::pow(10.0, 1 - d.decimals) : 1.0);
            sp->setValue(b->D(key));
            connect(sp, &QDoubleSpinBox::editingFinished, this, [this, key, sp]() { Emit(key, sp->value()); });
            return sp;
        }
        case Seq::PropType::Enum:
        {
            QComboBox* cb = new QComboBox(parent);
            for(const std::string& n : d.enumNames) cb->addItem(QString::fromStdString(n));
            cb->setCurrentIndex(b->I(key));
            connect(cb, QOverload<int>::of(&QComboBox::activated), this, [this, key](int i) { Emit(key, i); });
            return cb;
        }
        case Seq::PropType::String:
        {
            QLineEdit* le = new QLineEdit(QString::fromStdString(b->S(key)), parent);
            connect(le, &QLineEdit::editingFinished, this, [this, key, le]() { Emit(key, le->text().toStdString()); });
            return le;
        }
        case Seq::PropType::Text:
        {
            QWidget* w = new QWidget(parent);
            QVBoxLayout* v = new QVBoxLayout(w);
            v->setContentsMargins(0, 0, 0, 0);
            QPlainTextEdit* te = new QPlainTextEdit(QString::fromStdString(b->S(key)), w);
            te->setMaximumHeight(80);
            QPushButton* apply = new QPushButton("Apply text", w);
            v->addWidget(te);
            v->addWidget(apply);
            connect(apply, &QPushButton::clicked, this, [this, key, te]() { Emit(key, te->toPlainText().toStdString()); });
            return w;
        }
        case Seq::PropType::File:
        {
            QWidget* w = new QWidget(parent);
            QHBoxLayout* h = new QHBoxLayout(w);
            h->setContentsMargins(0, 0, 0, 0);
            QLineEdit* le = new QLineEdit(QString::fromStdString(b->S(key)), w);
            QPushButton* br = new QPushButton("...", w);
            br->setMaximumWidth(30);
            h->addWidget(le, 1);
            h->addWidget(br);
            QString filter = QString::fromStdString(d.fileFilter);
            connect(le, &QLineEdit::editingFinished, this, [this, key, le]() { Emit(key, le->text().toStdString()); });
            connect(br, &QPushButton::clicked, this, [this, key, le, filter]()
            {
                QString f = QFileDialog::getOpenFileName(this, "Select file", le->text(), filter);
                if(f.isEmpty()) return;
                le->setText(f);
                Emit(key, f.toStdString());
            });
            return w;
        }
        case Seq::PropType::Color:
        {
            ColorButton* cb = new ColorButton(parent);
            cb->SetColor(b->C(key));
            connect(cb, &ColorButton::ColorChanged, this, [this, key](Seq::Color c) { Emit(key, c); });
            return cb;
        }
        case Seq::PropType::Curve:
        {
            CurveButton* cb = new CurveButton(parent);
            cb->SetCurve(b->Cv(key));
            connect(cb, &CurveButton::CurveChanged, this, [this, key](Seq::Curve c) { Emit(key, c); });
            return cb;
        }
        case Seq::PropType::Gradient:
        {
            GradientButton* gb = new GradientButton(parent);
            gb->SetGradient(b->G(key));
            connect(gb, &GradientButton::GradientChanged, this, [this, key](Seq::ColorGradient g) { Emit(key, g); });
            return gb;
        }
        case Seq::PropType::GradientList:
        case Seq::PropType::ColorList:
        {
            bool isGrad = d.type == Seq::PropType::GradientList;
            QWidget* w = new QWidget(parent);
            QVBoxLayout* v = new QVBoxLayout(w);
            v->setContentsMargins(0, 0, 0, 0);
            v->setSpacing(2);

            auto rebuild = std::make_shared<std::function<void()>>();
            *rebuild = [this, w, v, key, isGrad, rebuild]()
            {
                while(QLayoutItem* it = v->takeAt(0))
                {
                    if(it->widget()) it->widget()->deleteLater();
                    delete it;
                }
                if(!bag) return;
                size_t n = isGrad ? bag->GL(key).size() : bag->CL(key).size();
                for(size_t i = 0; i < n; i++)
                {
                    QWidget* row = new QWidget(w);
                    QHBoxLayout* h = new QHBoxLayout(row);
                    h->setContentsMargins(0, 0, 0, 0);
                    if(isGrad)
                    {
                        GradientButton* gb = new GradientButton(row);
                        gb->SetGradient(bag->GL(key)[i]);
                        h->addWidget(gb, 1);
                        connect(gb, &GradientButton::GradientChanged, this, [this, key, i](Seq::ColorGradient g)
                        {
                            std::vector<Seq::ColorGradient> l = bag->GL(key);
                            if(i < l.size()) l[i] = g;
                            Emit(key, l);
                        });
                    }
                    else
                    {
                        ColorButton* cb = new ColorButton(row);
                        cb->SetColor(bag->CL(key)[i]);
                        h->addWidget(cb, 1);
                        connect(cb, &ColorButton::ColorChanged, this, [this, key, i](Seq::Color c)
                        {
                            std::vector<Seq::Color> l = bag->CL(key);
                            if(i < l.size()) l[i] = c;
                            Emit(key, l);
                        });
                    }
                    QPushButton* del = new QPushButton("-", row);
                    del->setMaximumWidth(24);
                    h->addWidget(del);
                    connect(del, &QPushButton::clicked, this, [this, key, i, isGrad, rebuild]()
                    {
                        if(isGrad)
                        {
                            std::vector<Seq::ColorGradient> l = bag->GL(key);
                            if(l.size() <= 1) return;
                            l.erase(l.begin() + i);
                            Emit(key, l);
                        }
                        else
                        {
                            std::vector<Seq::Color> l = bag->CL(key);
                            if(l.size() <= 1) return;
                            l.erase(l.begin() + i);
                            Emit(key, l);
                        }
                        QMetaObject::invokeMethod(this, [rebuild]() { (*rebuild)(); }, Qt::QueuedConnection);
                    });
                    v->addWidget(row);
                }
                QPushButton* add = new QPushButton(isGrad ? "Add gradient" : "Add colour", w);
                v->addWidget(add);
                connect(add, &QPushButton::clicked, this, [this, key, isGrad, rebuild]()
                {
                    if(isGrad)
                    {
                        std::vector<Seq::ColorGradient> l = bag->GL(key);
                        l.push_back(Seq::ColorGradient(Seq::Colors::White));
                        Emit(key, l);
                    }
                    else
                    {
                        std::vector<Seq::Color> l = bag->CL(key);
                        l.push_back(Seq::Colors::White);
                        Emit(key, l);
                    }
                    QMetaObject::invokeMethod(this, [rebuild]() { (*rebuild)(); }, Qt::QueuedConnection);
                });
            };
            (*rebuild)();
            return w;
        }
        case Seq::PropType::Font:
        {
            QPushButton* fb = new QPushButton(parent);
            auto label = [](const Seq::FontSpec& f)
            {
                return QString("%1, %2pt%3%4").arg(QString::fromStdString(f.family)).arg(f.size)
                       .arg(f.bold ? ", bold" : "").arg(f.italic ? ", italic" : "");
            };
            fb->setText(label(b->F(key)));
            connect(fb, &QPushButton::clicked, this, [this, key, fb, label]()
            {
                Seq::FontSpec f = bag->F(key);
                QFont q(QString::fromStdString(f.family));
                q.setPointSizeF(f.size);
                q.setBold(f.bold);
                q.setItalic(f.italic);
                bool ok = false;
                QFont r = QFontDialog::getFont(&ok, q, this, "Select font");
                if(!ok) return;
                f.family = r.family().toStdString();
                f.size = r.pointSizeF() > 0 ? r.pointSizeF() : 12;
                f.bold = r.bold();
                f.italic = r.italic();
                fb->setText(label(f));
                Emit(key, f);
            });
            return fb;
        }
        case Seq::PropType::MarkCollection:
        {
            QComboBox* cb = new QComboBox(parent);
            cb->addItem("(none)", QString());
            MarkList marks = markProvider ? markProvider() : MarkList();
            int sel = 0;
            for(const auto& m : marks)
            {
                cb->addItem(QString::fromStdString(m.second), QString::fromStdString(m.first));
                if(m.first == b->S(key)) sel = cb->count() - 1;
            }
            cb->setCurrentIndex(sel);
            connect(cb, QOverload<int>::of(&QComboBox::activated), this, [this, key, cb](int i)
            {
                Emit(key, cb->itemData(i).toString().toStdString());
            });
            return cb;
        }
        case Seq::PropType::ObjectList:
        {
            QWidget* w = new QWidget(parent);
            QVBoxLayout* v = new QVBoxLayout(w);
            v->setContentsMargins(0, 0, 0, 0);
            QListWidget* list = new QListWidget(w);
            list->setMaximumHeight(110);
            v->addWidget(list);
            QHBoxLayout* h = new QHBoxLayout();
            QPushButton* add = new QPushButton("Add", w);
            QPushButton* edit = new QPushButton("Edit...", w);
            QPushButton* del = new QPushButton("Remove", w);
            QPushButton* up = new QPushButton("Up", w);
            QPushButton* dn = new QPushButton("Down", w);
            for(QPushButton* bt : {add, edit, del, up, dn}) h->addWidget(bt);
            v->addLayout(h);
            QString itemName = QString::fromStdString(d.itemName.empty() ? std::string("Item") : d.itemName);

            auto refill = [list, itemName](const Seq::BagList& l)
            {
                int row = list->currentRow();
                list->clear();
                for(size_t i = 0; i < l.items.size(); i++) list->addItem(QString("%1 %2").arg(itemName).arg(i + 1));
                if(row >= 0 && row < list->count()) list->setCurrentRow(row);
            };
            refill(b->L(key));

            auto cloneList = [](const Seq::BagList& l)
            {
                Seq::BagList out;
                for(const auto& it : l.items) out.items.push_back(std::make_shared<Seq::PropertyBag>(it->Clone()));
                return out;
            };

            connect(add, &QPushButton::clicked, this, [this, key, refill, cloneList]()
            {
                Seq::BagList l = cloneList(bag->L(key));
                l.items.push_back(bag->NewItem(key));
                Emit(key, l);
                refill(bag->L(key));
            });
            auto doEdit = [this, key, list, refill, cloneList, itemName]()
            {
                int row = list->currentRow();
                Seq::BagList l = cloneList(bag->L(key));
                if(row < 0 || row >= (int)l.items.size()) return;
                if(EditBagDialog(this, QString("%1 %2").arg(itemName).arg(row + 1), *l.items[row], markProvider))
                {
                    Emit(key, l);
                    refill(bag->L(key));
                }
            };
            connect(edit, &QPushButton::clicked, this, doEdit);
            connect(list, &QListWidget::itemDoubleClicked, this, doEdit);
            connect(del, &QPushButton::clicked, this, [this, key, list, refill, cloneList]()
            {
                int row = list->currentRow();
                Seq::BagList l = cloneList(bag->L(key));
                if(row < 0 || row >= (int)l.items.size()) return;
                l.items.erase(l.items.begin() + row);
                Emit(key, l);
                refill(bag->L(key));
            });
            auto move = [this, key, list, refill, cloneList](int delta)
            {
                int row = list->currentRow();
                Seq::BagList l = cloneList(bag->L(key));
                int to = row + delta;
                if(row < 0 || to < 0 || to >= (int)l.items.size()) return;
                std::swap(l.items[row], l.items[to]);
                Emit(key, l);
                refill(bag->L(key));
                list->setCurrentRow(to);
            };
            connect(up, &QPushButton::clicked, this, [move]() { move(-1); });
            connect(dn, &QPushButton::clicked, this, [move]() { move(1); });
            return w;
        }
        case Seq::PropType::Info:
        {
            QLabel* l = new QLabel(parent);
            l->setWordWrap(true);
            if(d.info) l->setText(QString::fromStdString(d.info(*b)));
            return l;
        }
        case Seq::PropType::Choice:
        {
            QComboBox* cb = new QComboBox(parent);
            ChoiceList choices = choiceProvider ? choiceProvider(d.choiceSource, *b) : ChoiceList();
            const std::string cur = b->S(key);
            int sel = -1;
            for(const auto& c : choices)
            {
                cb->addItem(QString::fromStdString(c.second), QString::fromStdString(c.first));
                if(c.first == cur) sel = cb->count() - 1;
            }
            if(sel < 0 && !cur.empty())
            {
                /* keep a value whose source has gone (Vixen shows it as missing) */
                cb->addItem(QString("<Missing: %1>").arg(QString::fromStdString(cur).left(8)), QString::fromStdString(cur));
                sel = cb->count() - 1;
            }
            if(cb->count() == 0) cb->addItem("<None available>", QString());
            cb->setCurrentIndex(std::max(0, sel));
            connect(cb, QOverload<int>::of(&QComboBox::activated), this, [this, key, cb](int i)
            {
                Emit(key, cb->itemData(i).toString().toStdString());
            });
            return cb;
        }
    }
    return new QLabel("?", parent);
}

std::function<PropertyEditor::ChoiceList(const std::string&, const Seq::PropertyBag&)> PropertyEditor::choiceProvider;

bool EditBagDialog(QWidget* parent, const QString& title, Seq::PropertyBag& bag, std::function<PropertyEditor::MarkList()> marks)
{
    QDialog d(parent);
    d.setWindowTitle(title);
    QVBoxLayout* v = new QVBoxLayout(&d);
    PropertyEditor* ed = new PropertyEditor(&d);
    ed->markProvider = marks;
    ed->onEdited = [&bag](const std::string& k, const Seq::PropValue& val) { bag.Set(k, val); };
    ed->SetBag(&bag);
    v->addWidget(ed, 1);
    QDialogButtonBox* bb = new QDialogButtonBox(QDialogButtonBox::Ok, &d);
    QObject::connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    v->addWidget(bb);
    d.resize(420, 520);
    d.exec();
    return true;
}

}
