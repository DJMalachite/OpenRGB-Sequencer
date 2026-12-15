#include "SequencerPlugin.h"
#include <QMenu>
#include <QThread>
#include "SequencerTab.h"

OpenRGBPluginAPIInterface* SequencerPlugin::api = nullptr;

OpenRGBPluginInfo SequencerPlugin::GetPluginInfo()
{
    OpenRGBPluginInfo info;
    info.Name            = "OpenRGB Sequencer Plugin";
    info.Description     = "Vixen 3 style timeline light sequencer";
    info.Version         = SEQ_VERSION_STRING;
    info.Commit          = "local";
    info.URL             = "https://github.com/DJMalachite/OpenRGB-Sequencer";
    info.Label           = "Sequencer";
    info.Location        = OPENRGB_PLUGIN_LOCATION_TOP;
    info.Icon.load(":/OpenRGBSequencerPlugin.png");
    info.ProtocolVersion = 2;
    return info;
}

unsigned int SequencerPlugin::GetPluginAPIVersion()
{
    return OPENRGB_PLUGIN_API_VERSION;
}

void SequencerPlugin::Load(OpenRGBPluginAPIInterface* api_interface_ptr)
{
    api = api_interface_ptr;
    ui = new SequencerTab(api);
    UpdateControllers();
}

QWidget* SequencerPlugin::GetWidget()
{
    return ui;
}

QMenu* SequencerPlugin::GetTrayMenu()
{
    QMenu* menu = new QMenu("Sequencer", ui);

    QAction* play = new QAction("Play / Pause", menu);
    connect(play, &QAction::triggered, [=]() { QMetaObject::invokeMethod(ui, "TogglePlay", Qt::QueuedConnection); });
    menu->addAction(play);

    QAction* stop = new QAction("Stop", menu);
    connect(stop, &QAction::triggered, [=]() { QMetaObject::invokeMethod(ui, "StopPlayback", Qt::QueuedConnection); });
    menu->addAction(stop);

    return menu;
}

void SequencerPlugin::Unload()
{
    if(ui) ui->Shutdown();
}

void SequencerPlugin::OnProfileAboutToLoad()
{
}

void SequencerPlugin::OnProfileLoad(nlohmann::json)
{
}

nlohmann::json SequencerPlugin::OnProfileSave()
{
    return nlohmann::json();
}

unsigned char* SequencerPlugin::OnSDKCommand(unsigned int, unsigned char*, unsigned int*)
{
    return nullptr;
}

void SequencerPlugin::ProfileManagerUpdated(unsigned int)
{
}

void SequencerPlugin::ResourceManagerUpdated(unsigned int update_reason)
{
    switch(update_reason)
    {
        case RESOURCEMANAGER_UPDATE_REASON_DETECTION_STARTED:
            /* controllers are about to be torn down: stop writing to them now */
            if(ui) ui->DetachDevices();
            break;
        case RESOURCEMANAGER_UPDATE_REASON_DEVICE_LIST_UPDATED:
            if(ui) ui->DetachDevices();
            QMetaObject::invokeMethod(this, "UpdateControllers", Qt::QueuedConnection);
            break;
        default:
            break;
    }
}

void SequencerPlugin::SettingsManagerUpdated(unsigned int)
{
}

void SequencerPlugin::UpdateControllers()
{
    if(ui) ui->UpdateControllers();
}
