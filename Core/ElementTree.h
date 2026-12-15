/*---------------------------------------------------------*\
| ElementTree.h                                             |
|                                                           |
|   Vixen's display setup, built from OpenRGB devices:      |
|     All Devices > Device > Zone > (Row/Segment) > LED     |
|   plus user-defined groups that reference any nodes.      |
|   Leaves are individual LEDs ("pixels"); every leaf has   |
|   an output index into the patch table and an optional    |
|   2D location used by location-based pixel rendering.     |
|                                                           |
|   A built tree is immutable and shared between the GUI,  |
|   render workers and the output thread.                   |
\*---------------------------------------------------------*/

#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <nlohmann/json.hpp>

class RGBControllerInterface;

namespace Seq
{

using NodeId = std::string;

enum class NodeOrientation
{
    None,
    Horizontal,
    Vertical
};

struct ElementNode
{
    NodeId              id;
    std::string         name;
    std::vector<NodeId> children;
    bool                isLeaf      = false;    /* an LED                        */
    bool                isUserGroup = false;    /* created in Display Setup      */
    int                 leafIndex   = -1;       /* index into tree leaves/patch  */
    int                 locX        = 0;
    int                 locY        = 0;
    NodeOrientation     orientation = NodeOrientation::None;
};

/*---------------------------------------------------------*\
| One output slot per leaf                                  |
\*---------------------------------------------------------*/
struct PatchEntry
{
    RGBControllerInterface* controller = nullptr;
    unsigned int            led        = 0;
};

/*---------------------------------------------------------*\
| User display configuration (persisted)                    |
\*---------------------------------------------------------*/
struct UserGroup
{
    NodeId              id;
    std::string         name;
    std::vector<NodeId> children;
};

/*---------------------------------------------------------*\
| State definitions (Vixen's State property): named items,  |
| each a colour and a set of elements, owned by an element. |
| The State effect lights the items' elements.              |
\*---------------------------------------------------------*/
struct StateItemDef
{
    std::string         id;
    std::string         name    = "State 1";
    uint32_t            argb    = 0xFFFFFFFF;
    std::vector<NodeId> nodes;
};

struct StateDefinitionDef
{
    std::string         id;
    std::string         name    = "State";
    std::string         description;
    NodeId              owner;              /* element the definition is attached to */
    std::vector<StateItemDef> items;
};

struct DisplayConfig
{
    std::vector<StateDefinitionDef>         states;
    std::vector<UserGroup>                  groups;
    std::map<std::string, std::pair<int,int>> offsets;      /* device/zone key -> x,y */
    std::map<NodeId, NodeOrientation>       orientations;
    std::map<NodeId, std::string>           renames;
    bool                                    autoLayout = true;

    nlohmann::json  ToJson() const;
    void            FromJson(const nlohmann::json& j);
};

class ElementTree
{
public:
    static const char* RootId;          /* "root"        */
    static const char* DevicesId;       /* "devices"     */
    static const char* GroupsId;        /* "groups"      */

    std::unordered_map<NodeId, ElementNode> nodes;
    std::vector<NodeId>                 roots;
    std::vector<NodeId>                 leaves;     /* leafIndex -> node id */
    std::vector<PatchEntry>             patch;      /* leafIndex -> output  */
    std::vector<StateDefinitionDef>     states;     /* copied from the display config */

    const ElementNode*  Find(const NodeId& id) const;
    std::vector<int>    LeafIndices(const NodeId& id) const;            /* distinct, tree order  */
    std::vector<NodeId> LeafNodes(const NodeId& id) const;
    std::vector<NodeId> NonLeafNodes(const NodeId& id) const;           /* node + descendants    */
    std::vector<NodeId> Parents(const NodeId& id) const;
    std::vector<NodeId> LeafParents(const std::vector<NodeId>& targets) const;
    std::vector<NodeId> NodesAtDepth(const NodeId& id, int depth) const;
    int                 MaxChildDepth(const NodeId& id) const;
    int                 LeafCount() const { return (int)leaves.size(); }
    bool                IsAncestor(const NodeId& ancestor, const NodeId& node) const;

    /*-----------------------------------------------------*\
    | Build from the live OpenRGB controller list           |
    \*-----------------------------------------------------*/
    static std::shared_ptr<ElementTree> Build(const std::vector<RGBControllerInterface*>& controllers, const DisplayConfig& config);

    /*-----------------------------------------------------*\
    | Stable keys                                           |
    \*-----------------------------------------------------*/
    static std::string  DeviceKey(RGBControllerInterface* c, int ordinal);

private:
    friend struct ElementTreeTestAccess;    /* headless render test (tools/fxtest) */
    std::unordered_map<NodeId, std::vector<NodeId>> parents;
    void    AddNode(ElementNode n);
    void    LinkParents();
    void    CollectLeaves(const NodeId& id, std::vector<NodeId>& out, std::unordered_map<NodeId, bool>& seen, int depth) const;
};

using TreePtr = std::shared_ptr<const ElementTree>;

}
