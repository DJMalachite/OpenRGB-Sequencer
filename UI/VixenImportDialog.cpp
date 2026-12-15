/*---------------------------------------------------------*\
| VixenImportDialog.cpp                                     |
\*---------------------------------------------------------*/

#include "VixenImportDialog.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace SeqUi
{

bool RunVixenImportDialog(QWidget* parent,
                          const std::vector<Seq::Vixen::DeviceInfo>& devices,
                          const std::string& defaultDir,
                          const std::string& universeMapPath,
                          const Seq::Vixen::ControllerMap& saved,
                          const std::string& outputDir,
                          Seq::Vixen::System& sys,
                          VixenImportChoice& out)
{
    QDialog dlg(parent);
    dlg.setWindowTitle("Import from Vixen 3");
    dlg.resize(820, 680);
    auto* lay = new QVBoxLayout(&dlg);

    /* folder */
    auto* dirRow = new QHBoxLayout;
    dirRow->addWidget(new QLabel("Vixen folder:"));
    auto* dirEdit = new QLineEdit(QString::fromStdString(defaultDir));
    auto* browse = new QPushButton("Browse...");
    dirRow->addWidget(dirEdit, 1);
    dirRow->addWidget(browse);
    lay->addLayout(dirRow);
    auto* status = new QLabel;
    status->setWordWrap(true);
    lay->addWidget(status);

    /* controllers */
    auto* ctlBox = new QGroupBox("Vixen controllers on OpenRGB devices");
    auto* ctlLay = new QVBoxLayout(ctlBox);
    auto* table = new QTableWidget(0, 5);
    table->setHorizontalHeaderLabels({ "Vixen controller", "Universe", "Pixels", "OpenRGB device", "First LED" });
    table->verticalHeader()->hide();
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    ctlLay->addWidget(table);
    auto* ctlButtons = new QHBoxLayout;
    auto* autoBtn = new QPushButton("Auto-match");
    autoBtn->setToolTip("Suggest devices by name, then by the E1.31 universe map");
    auto* mapBtn = new QPushButton("Auto-match from universe map...");
    mapBtn->setToolTip("Suggest devices using another E131UniverseMap.json, e.g. from a backup");
    ctlButtons->addWidget(autoBtn);
    ctlButtons->addWidget(mapBtn);
    ctlButtons->addStretch(1);
    ctlLay->addLayout(ctlButtons);
    auto* hint = new QLabel("Pixel <i>n</i> of a controller lights LED <i>First LED + n</i> of its device. "
                            "Controllers left unmapped keep their effects; they light once mapped.");
    hint->setWordWrap(true);
    ctlLay->addWidget(hint);
    lay->addWidget(ctlBox, 3);

    /* sequences */
    auto* seqBox = new QGroupBox("Sequences");
    auto* seqLay = new QVBoxLayout(seqBox);
    auto* list = new QListWidget;
    seqLay->addWidget(list);
    auto* selRow = new QHBoxLayout;
    auto* allBtn = new QPushButton("All");
    auto* noneBtn = new QPushButton("None");
    selRow->addWidget(allBtn);
    selRow->addWidget(noneBtn);
    selRow->addStretch(1);
    seqLay->addLayout(selRow);
    auto* note = new QLabel(QString("Sequences are saved to %1. Vixen elements become groups under <b>Groups</b>; "
                                    "import again with no sequences ticked to change only the mapping.")
                                .arg(QString::fromStdString(outputDir).toHtmlEscaped()));
    note->setWordWrap(true);
    seqLay->addWidget(note);
    lay->addWidget(seqBox, 2);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("Import");
    lay->addWidget(buttons);

    auto deviceCombo = [&](int row) { return qobject_cast<QComboBox*>(table->cellWidget(row, 3)); };
    auto ledSpin = [&](int row) { return qobject_cast<QSpinBox*>(table->cellWidget(row, 4)); };

    auto setTarget = [&](int row, const Seq::Vixen::ControllerTarget& t)
    {
        QComboBox* cb = deviceCombo(row);
        QSpinBox* sb = ledSpin(row);
        int idx = cb->findData(QString::fromStdString(t.device));
        cb->setCurrentIndex(idx < 0 ? 0 : idx);
        sb->setValue(idx <= 0 ? 0 : t.firstLed);
    };

    auto autoMatch = [&](const std::string& mapPath)
    {
        auto umap = Seq::Vixen::LoadUniverseMap(mapPath);
        for(int r = 0; r < (int)sys.controllers.size(); r++)
        {
            setTarget(r, Seq::Vixen::AutoMatch(sys.controllers[r], devices, umap));
        }
    };

    auto load = [&]()
    {
        table->setRowCount(0);
        list->clear();
        std::string err;
        std::string dir = dirEdit->text().trimmed().toStdString();
        if(dir.empty() || !sys.Load(dir, err))
        {
            status->setText(dir.empty() ? "Choose the Vixen 3 data folder (the one holding SystemData and Sequence)."
                                        : QString::fromStdString(err));
            buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
            return;
        }
        int leaves = 0, patched = 0;
        for(const auto& kv : sys.nodes)
        {
            if(!kv.second.leaf) continue;
            leaves++;
            patched += kv.second.controller >= 0;
        }
        status->setText(QString("%1 elements, %2 of %3 pixels patched to controllers.")
                            .arg(sys.nodes.size()).arg(patched).arg(leaves));
        buttons->button(QDialogButtonBox::Ok)->setEnabled(true);

        auto umap = Seq::Vixen::LoadUniverseMap(universeMapPath);
        table->setRowCount((int)sys.controllers.size());
        for(int r = 0; r < (int)sys.controllers.size(); r++)
        {
            const Seq::Vixen::Controller& c = sys.controllers[r];
            auto* name = new QTableWidgetItem(QString::fromStdString(c.name) + (c.enabled ? "" : "  (disabled in Vixen)"));
            if(!c.enabled) name->setForeground(table->palette().brush(QPalette::Disabled, QPalette::Text));
            table->setItem(r, 0, name);
            QStringList us;
            for(const Seq::Vixen::Universe& u : c.universes) us << QString::number(u.number);
            table->setItem(r, 1, new QTableWidgetItem(us.join(", ")));
            table->setItem(r, 2, new QTableWidgetItem(QString::number(c.Pixels())));
            auto* cb = new QComboBox;
            cb->addItem("(not mapped)", QString());
            for(const Seq::Vixen::DeviceInfo& d : devices)
            {
                cb->addItem(QString("%1  (%2 LEDs)").arg(QString::fromStdString(d.name)).arg(d.leds), QString::fromStdString(d.key));
            }
            table->setCellWidget(r, 3, cb);
            auto* sb = new QSpinBox;
            sb->setRange(-100000, 100000);
            table->setCellWidget(r, 4, sb);
            auto s = saved.byController.find(c.id);
            setTarget(r, s != saved.byController.end() ? s->second : Seq::Vixen::AutoMatch(c, devices, umap));
        }
        for(const std::string& f : sys.SequenceFiles())
        {
            auto* it = new QListWidgetItem(QFileInfo(QString::fromStdString(f)).completeBaseName());
            it->setData(Qt::UserRole, QString::fromStdString(f));
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(Qt::Checked);
            list->addItem(it);
        }
    };

    QObject::connect(browse, &QPushButton::clicked, &dlg, [&]()
    {
        QString d = QFileDialog::getExistingDirectory(&dlg, "Vixen 3 data folder", dirEdit->text());
        if(d.isEmpty()) return;
        dirEdit->setText(d);
        load();
    });
    QObject::connect(dirEdit, &QLineEdit::editingFinished, &dlg, [&]()
    {
        /* also fires on focus loss: reload only when the path was edited */
        if(!dirEdit->isModified()) return;
        dirEdit->setModified(false);
        load();
    });
    QObject::connect(autoBtn, &QPushButton::clicked, &dlg, [&]() { autoMatch(universeMapPath); });
    QObject::connect(mapBtn, &QPushButton::clicked, &dlg, [&]()
    {
        QString f = QFileDialog::getOpenFileName(&dlg, "E1.31 universe map", QFileInfo(QString::fromStdString(universeMapPath)).absolutePath(),
                                                 "Universe map (*.json);;All files (*)");
        if(!f.isEmpty()) autoMatch(f.toStdString());
    });
    QObject::connect(allBtn, &QPushButton::clicked, &dlg, [&]() { for(int i = 0; i < list->count(); i++) list->item(i)->setCheckState(Qt::Checked); });
    QObject::connect(noneBtn, &QPushButton::clicked, &dlg, [&]() { for(int i = 0; i < list->count(); i++) list->item(i)->setCheckState(Qt::Unchecked); });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    load();
    if(dlg.exec() != QDialog::Accepted || sys.nodes.empty()) return false;

    out.dir = sys.dir;
    out.map.byController.clear();
    for(int r = 0; r < table->rowCount() && r < (int)sys.controllers.size(); r++)
    {
        Seq::Vixen::ControllerTarget t;
        t.device   = deviceCombo(r)->currentData().toString().toStdString();
        t.firstLed = t.device.empty() ? 0 : ledSpin(r)->value();
        out.map.byController[sys.controllers[r].id] = t;
    }
    out.files.clear();
    for(int i = 0; i < list->count(); i++)
    {
        if(list->item(i)->checkState() == Qt::Checked) out.files.push_back(list->item(i)->data(Qt::UserRole).toString().toStdString());
    }
    return true;
}

}
