/*---------------------------------------------------------*\
| VixenImportDialog.h                                       |
|                                                           |
|   Import from Vixen 3: pick the Vixen folder, place each  |
|   Vixen controller on an OpenRGB device (suggested from   |
|   names and the E1.31 universe map), choose sequences.    |
\*---------------------------------------------------------*/

#pragma once

#include <QWidget>
#include <string>
#include <vector>
#include "VixenImport.h"

namespace SeqUi
{

struct VixenImportChoice
{
    std::string                 dir;
    Seq::Vixen::ControllerMap   map;
    std::vector<std::string>    files;
};

/* sys is loaded from the chosen folder; false when cancelled */
bool RunVixenImportDialog(QWidget* parent,
                          const std::vector<Seq::Vixen::DeviceInfo>& devices,
                          const std::string& defaultDir,
                          const std::string& universeMapPath,
                          const Seq::Vixen::ControllerMap& saved,
                          const std::string& outputDir,
                          Seq::Vixen::System& sys,
                          VixenImportChoice& out);

}
