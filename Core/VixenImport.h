/*---------------------------------------------------------*\
| VixenImport.h                                             |
|                                                           |
|   Imports a Vixen 3 setup: the element tree and patching  |
|   (SystemData/SystemConfig.xml + ModuleStore.xml) and its |
|   timed sequences (.tim).                                 |
|                                                           |
|   Vixen elements become user groups "vx-<guid>"; their    |
|   leaves are resolved through Vixen's patching            |
|   (element > channel > colour filter > controller output) |
|   to a controller pixel, which a ControllerMap places on  |
|   an OpenRGB LED. Sequences target the groups, so the     |
|   mapping can be changed later without re-importing them. |
\*---------------------------------------------------------*/

#pragma once

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "ElementTree.h"
#include "Sequence.h"

namespace Seq
{
namespace Vixen
{

struct Universe
{
    int number  = 0;
    int start   = 0;        /* first controller output of the universe */
    int size    = 0;
};

struct Controller
{
    std::string             id;
    std::string             name;
    int                     outputs = 0;
    bool                    enabled = true;
    std::vector<Universe>   universes;

    int     Pixels() const { return outputs / 3; }
    int     UniverseOf(int output, int* dmxChannel) const;   /* 1-based DMX channel */
};

struct Node
{
    std::string                 id;
    std::string                 name;
    std::vector<std::string>    children;
    bool                        leaf        = false;
    int                         controller  = -1;      /* index into System::controllers */
    int                         pixel       = -1;      /* controller output / 3          */
};

class System
{
public:
    std::string                 dir;            /* Vixen data folder (holds SystemData, Sequence, Media) */
    std::vector<Controller>     controllers;
    std::map<std::string, Node> nodes;          /* by Vixen guid */
    std::vector<std::string>    roots;
    int                         updateIntervalMs = 50;  /* Vixen's DefaultUpdateInterval */

    bool    Load(const std::string& vixenDir, std::string& error);
    std::vector<std::string> SequenceFiles() const;
};

/*---------------------------------------------------------*\
| Where each Vixen controller's pixels go: an OpenRGB       |
| device's LEDs by LED index, from a first LED.             |
\*---------------------------------------------------------*/
struct ControllerTarget
{
    std::string             device;         /* device key, empty = not mapped */
    int                     firstLed = 0;
};

struct ControllerMap
{
    std::map<std::string, ControllerTarget> byController;   /* Vixen controller id -> target */

    nlohmann::json  ToJson() const;
    void            FromJson(const nlohmann::json& j);
};

/* device key -> its LED node ids by LED index */
using DeviceLeds = std::map<std::string, std::vector<NodeId>>;

DeviceLeds  DeviceLedsFromTree(const ElementTree& tree);

/*---------------------------------------------------------*\
| Groups                                                    |
\*---------------------------------------------------------*/
std::string GroupId(const std::string& vixenId);       /* "vx-<guid>" */
bool        IsImportedGroup(const std::string& id);

struct GroupReport
{
    int groups      = 0;
    int ledsMapped  = 0;
    int leavesUnmapped = 0;
};

/* Replaces the imported groups in cfg. Leaves in targetLeaves (Vixen ids, */
/* targeted directly by effects) also get a one-element group. Leaf groups */
/* already in cfg are kept.                                               */
GroupReport BuildGroups(const System& sys, const ControllerMap& map, const DeviceLeds& leds,
                        const std::set<std::string>& targetLeaves, DisplayConfig& cfg);

/*---------------------------------------------------------*\
| Sequences                                                 |
\*---------------------------------------------------------*/
struct SequenceReport
{
    int                         effects     = 0;
    int                         unknownType = 0;
    int                         noTarget    = 0;
    std::set<std::string>       unknownTypes;
    std::set<std::string>       targetLeaves;   /* Vixen leaf ids targeted directly */
    std::vector<std::string>    warnings;
};

SequencePtr ImportSequence(const std::string& timPath, const System& sys, SequenceReport& report, std::string& error);

/*---------------------------------------------------------*\
| Universe maps (E131UniverseMap.json): universe -> device  |
\*---------------------------------------------------------*/
struct UniverseMember
{
    std::string name;
    std::string location;
    int         numLeds     = 0;
    int         startChannel = 1;
    int         startLed    = 0;
};

std::map<int, std::vector<UniverseMember>> LoadUniverseMap(const std::string& path);

/*---------------------------------------------------------*\
| Suggested target for a Vixen controller: a device whose   |
| name matches, else (enabled controllers only) the device  |
| the universe map routes the controller's universe to.     |
\*---------------------------------------------------------*/
struct DeviceInfo
{
    std::string key;
    std::string name;
    std::string location;
    int         leds = 0;
};

ControllerTarget AutoMatch(const Controller& c, const std::vector<DeviceInfo>& devices,
                           const std::map<int, std::vector<UniverseMember>>& universeMap);

}
}
