/*---------------------------------------------------------*\
| SequencerPlugin.h                                         |
|                                                           |
|   OpenRGB plugin entry point for the Vixen 3 style        |
|   light sequencer.                                        |
\*---------------------------------------------------------*/

#pragma once

#include <QObject>
#include <QWidget>
#include "OpenRGBPluginInterface.h"
#include "ResourceManagerCallback.h"

class SequencerTab;

class SequencerPlugin : public QObject, public OpenRGBPluginInterface
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID OpenRGBPluginInterface_IID FILE "OpenRGBSequencerPlugin.json")
    Q_INTERFACES(OpenRGBPluginInterface)

public:
    ~SequencerPlugin() override {}

    OpenRGBPluginInfo   GetPluginInfo() override;
    unsigned int        GetPluginAPIVersion() override;

    void                Load(OpenRGBPluginAPIInterface* api_interface_ptr) override;
    QWidget*            GetWidget() override;
    QMenu*              GetTrayMenu() override;
    void                Unload() override;
    void                OnProfileAboutToLoad() override;
    void                OnProfileLoad(nlohmann::json profile_data) override;
    nlohmann::json      OnProfileSave() override;
    unsigned char*      OnSDKCommand(unsigned int pkt_id, unsigned char* data, unsigned int* data_size) override;

    void                ProfileManagerUpdated(unsigned int update_reason) override;
    void                ResourceManagerUpdated(unsigned int update_reason) override;
    void                SettingsManagerUpdated(unsigned int update_reason) override;

    static OpenRGBPluginAPIInterface* api;

private:
    SequencerTab*       ui = nullptr;

private slots:
    void                UpdateControllers();
};
