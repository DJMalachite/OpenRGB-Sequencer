/*---------------------------------------------------------*\
| FxLauncher.cpp                                            |
|                                                           |
|   Port of Vixen 3 Launcher effect (Device group) together |
|   with the behaviour of Vixen's LauncherController: when  |
|   playback reaches the effect, the configured executable  |
|   is started with its arguments. No light output.         |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <QFileInfo>
#include <QProcess>
#include <QString>

namespace Seq
{

class FxLauncher : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        s.String("Description", "Description", "Configuration", std::string()).description = "Sets the description.";
        s.File("Executable", "Executable", "Configuration",
               "Programs (*.exe *.bat *.cmd *.com);;All files (*)").description = "Sets the executable.";
        s.String("Arguments", "Arguments", "Configuration", std::string()).description =
            "Sets the arguments to use on the executable.";
    }

    /*-----------------------------------------------------*\
    | LauncherController.Launch: start the program if the   |
    | file exists; it runs independently of playback.       |
    \*-----------------------------------------------------*/
    void OnPlaybackEnter(const PropertyBag& props) override
    {
        QString exe  = QString::fromStdString(props.S("Executable"));
        QString args = QString::fromStdString(props.S("Arguments"));
        if(exe.isEmpty() || !QFileInfo(exe).isFile()) return;

        QProcess proc;
        proc.setProgram(exe);
#ifdef Q_OS_WIN
        if(!args.trimmed().isEmpty()) proc.setNativeArguments(args);
#else
        if(!args.trimmed().isEmpty()) proc.setArguments(QProcess::splitCommand(args));
#endif
        proc.startDetached();
    }

protected:
    /* Vixen emits a CommandIntent only; nothing reaches RGB outputs */
    void DoRender() override
    {
    }
};

SEQ_REGISTER_EFFECT(FxLauncher, "Launcher", "Launcher", "Device", 0, 0, 139,
                    "Launch external commands.")

}
