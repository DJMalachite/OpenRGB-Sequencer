#include "ElementTree.h"
#include <algorithm>
#include <functional>
#include <set>
#include "RGBControllerInterface.h"

namespace Seq
{

const char* ElementTree::RootId    = "root";
const char* ElementTree::DevicesId = "devices";
const char* ElementTree::GroupsId  = "groups";

/*---------------------------------------------------------*\
| DisplayConfig                                             |
\*---------------------------------------------------------*/
static const char* OrientationName(NodeOrientation o)
{
    switch(o)
    {
        case NodeOrientation::Horizontal: return "Horizontal";
        case NodeOrientation::Vertical:   return "Vertical";
        default:                          return "None";
    }
}

static NodeOrientation OrientationFromName(const std::string& s)
{
    if(s == "Horizontal") return NodeOrientation::Horizontal;
    if(s == "Vertical")   return NodeOrientation::Vertical;
    return NodeOrientation::None;
}

nlohmann::json DisplayConfig::ToJson() const
{
    nlohmann::json j;
    nlohmann::json g = nlohmann::json::array();
    for(const UserGroup& ug : groups)
    {
        g.push_back({{"id", ug.id}, {"name", ug.name}, {"children", ug.children}});
    }
    j["groups"] = g;
    nlohmann::json off = nlohmann::json::object();
    for(const auto& kv : offsets) off[kv.first] = {kv.second.first, kv.second.second};
    j["offsets"] = off;
    nlohmann::json ori = nlohmann::json::object();
    for(const auto& kv : orientations) ori[kv.first] = OrientationName(kv.second);
    j["orientations"] = ori;
    j["renames"] = renames;
    j["autoLayout"] = autoLayout;
    nlohmann::json st = nlohmann::json::array();
    for(const StateDefinitionDef& d : states)
    {
        nlohmann::json items = nlohmann::json::array();
        for(const StateItemDef& it : d.items)
        {
            items.push_back({{"id", it.id}, {"name", it.name}, {"argb", it.argb}, {"nodes", it.nodes}});
        }
        st.push_back({{"id", d.id}, {"name", d.name}, {"description", d.description}, {"owner", d.owner}, {"items", items}});
    }
    j["states"] = st;
    return j;
}

void DisplayConfig::FromJson(const nlohmann::json& j)
{
    groups.clear();
    offsets.clear();
    orientations.clear();
    renames.clear();
    if(!j.is_object()) return;
    if(j.contains("groups"))
    {
        for(const auto& g : j["groups"])
        {
            UserGroup ug;
            ug.id = g.value("id", std::string());
            ug.name = g.value("name", std::string("Group"));
            if(g.contains("children")) ug.children = g["children"].get<std::vector<std::string>>();
            if(!ug.id.empty()) groups.push_back(ug);
        }
    }
    if(j.contains("offsets"))
    {
        for(auto it = j["offsets"].begin(); it != j["offsets"].end(); ++it)
        {
            if(it.value().is_array() && it.value().size() == 2)
                offsets[it.key()] = {it.value()[0].get<int>(), it.value()[1].get<int>()};
        }
    }
    if(j.contains("orientations"))
    {
        for(auto it = j["orientations"].begin(); it != j["orientations"].end(); ++it)
        {
            orientations[it.key()] = OrientationFromName(it.value().get<std::string>());
        }
    }
    if(j.contains("renames")) renames = j["renames"].get<std::map<NodeId, std::string>>();
    autoLayout = j.value("autoLayout", true);
    states.clear();
    if(j.contains("states") && j["states"].is_array())
    {
        for(const auto& dj : j["states"])
        {
            StateDefinitionDef d;
            d.id = dj.value("id", std::string());
            d.name = dj.value("name", std::string("State"));
            d.description = dj.value("description", std::string());
            d.owner = dj.value("owner", std::string());
            if(dj.contains("items"))
            {
                for(const auto& ij : dj["items"])
                {
                    StateItemDef it;
                    it.id = ij.value("id", std::string());
                    it.name = ij.value("name", std::string());
                    it.argb = ij.value("argb", 0xFFFFFFFFu);
                    if(ij.contains("nodes")) it.nodes = ij["nodes"].get<std::vector<std::string>>();
                    d.items.push_back(it);
                }
            }
            if(!d.id.empty()) states.push_back(d);
        }
    }
}

/*---------------------------------------------------------*\
| Queries                                                   |
\*---------------------------------------------------------*/
const ElementNode* ElementTree::Find(const NodeId& id) const
{
    auto it = nodes.find(id);
    return it == nodes.end() ? nullptr : &it->second;
}

void ElementTree::CollectLeaves(const NodeId& id, std::vector<NodeId>& out, std::unordered_map<NodeId, bool>& seen, int depth) const
{
    if(depth > 64) return;
    const ElementNode* n = Find(id);
    if(!n) return;
    if(n->isLeaf)
    {
        if(!seen[id])
        {
            seen[id] = true;
            out.push_back(id);
        }
        return;
    }
    for(const NodeId& c : n->children) CollectLeaves(c, out, seen, depth + 1);
}

std::vector<NodeId> ElementTree::LeafNodes(const NodeId& id) const
{
    std::vector<NodeId> out;
    std::unordered_map<NodeId, bool> seen;
    CollectLeaves(id, out, seen, 0);
    return out;
}

std::vector<int> ElementTree::LeafIndices(const NodeId& id) const
{
    std::vector<int> out;
    for(const NodeId& l : LeafNodes(id))
    {
        const ElementNode* n = Find(l);
        if(n && n->leafIndex >= 0) out.push_back(n->leafIndex);
    }
    return out;
}

std::vector<NodeId> ElementTree::NonLeafNodes(const NodeId& id) const
{
    std::vector<NodeId> out;
    std::set<NodeId> seen;
    std::function<void(const NodeId&, int)> walk = [&](const NodeId& n, int d)
    {
        if(d > 64) return;
        const ElementNode* e = Find(n);
        if(!e || e->isLeaf || !seen.insert(n).second) return;
        out.push_back(n);
        for(const NodeId& c : e->children) walk(c, d + 1);
    };
    walk(id, 0);
    return out;
}

std::vector<NodeId> ElementTree::Parents(const NodeId& id) const
{
    auto it = parents.find(id);
    return it == parents.end() ? std::vector<NodeId>() : it->second;
}

/*---------------------------------------------------------*\
| PixelEffectBase.FindLeafParents: the parents of every     |
| leaf under the targets that are themselves part of the    |
| targets' lineage. Each becomes one "string".              |
\*---------------------------------------------------------*/
std::vector<NodeId> ElementTree::LeafParents(const std::vector<NodeId>& targets) const
{
    std::set<NodeId> lineage;
    for(const NodeId& t : targets)
    {
        for(const NodeId& n : NonLeafNodes(t)) lineage.insert(n);
    }
    std::vector<NodeId> out;
    std::set<NodeId> added;
    for(const NodeId& t : targets)
    {
        for(const NodeId& leaf : LeafNodes(t))
        {
            for(const NodeId& p : Parents(leaf))
            {
                if(lineage.count(p) && added.insert(p).second) out.push_back(p);
            }
        }
    }
    return out;
}

/*---------------------------------------------------------*\
| BaseEffect.GetNodesAtEffectDepth                          |
\*---------------------------------------------------------*/
std::vector<NodeId> ElementTree::NodesAtDepth(const NodeId& id, int depth) const
{
    std::vector<NodeId> render;
    if(depth == 0)
    {
        render = LeafNodes(id);
    }
    else
    {
        render = {id};
        for(int i = 0; i < depth; i++)
        {
            std::vector<NodeId> next;
            std::set<NodeId> seen;
            for(const NodeId& n : render)
            {
                const ElementNode* e = Find(n);
                if(!e) continue;
                for(const NodeId& c : e->children)
                {
                    if(seen.insert(c).second) next.push_back(c);
                }
            }
            render = next;
        }
    }
    if(render.empty()) render = LeafNodes(id);
    return render;
}

int ElementTree::MaxChildDepth(const NodeId& id) const
{
    std::function<int(const NodeId&, int)> walk = [&](const NodeId& n, int d) -> int
    {
        const ElementNode* e = Find(n);
        if(!e || e->isLeaf || e->children.empty() || d > 64) return 0;
        int best = 0;
        for(const NodeId& c : e->children) best = std::max(best, walk(c, d + 1));
        return best + 1;
    };
    return walk(id, 0);
}

bool ElementTree::IsAncestor(const NodeId& ancestor, const NodeId& node) const
{
    std::function<bool(const NodeId&, int)> walk = [&](const NodeId& n, int d) -> bool
    {
        if(d > 64) return false;
        for(const NodeId& p : Parents(n))
        {
            if(p == ancestor || walk(p, d + 1)) return true;
        }
        return false;
    };
    return walk(node, 0);
}

void ElementTree::AddNode(ElementNode n)
{
    NodeId id = n.id;
    nodes[id] = std::move(n);
}

void ElementTree::LinkParents()
{
    parents.clear();
    for(const auto& kv : nodes)
    {
        for(const NodeId& c : kv.second.children)
        {
            parents[c].push_back(kv.first);
        }
    }
}

/*---------------------------------------------------------*\
| Keys                                                      |
\*---------------------------------------------------------*/
static uint32_t Fnv1a(const std::string& s)
{
    uint32_t h = 2166136261u;
    for(unsigned char ch : s)
    {
        h ^= ch;
        h *= 16777619u;
    }
    return h;
}

std::string ElementTree::DeviceKey(RGBControllerInterface* c, int ordinal)
{
    std::string ident = c->GetName() + "|" + c->GetVendor() + "|" + c->GetSerial() + "|" + c->GetLocation();
    char buf[32];
    snprintf(buf, sizeof(buf), "dev-%08x-%d", Fnv1a(ident), ordinal);
    return buf;
}

/*---------------------------------------------------------*\
| Build                                                     |
\*---------------------------------------------------------*/
std::shared_ptr<ElementTree> ElementTree::Build(const std::vector<RGBControllerInterface*>& controllers, const DisplayConfig& config)
{
    auto tree = std::make_shared<ElementTree>();

    ElementNode devicesRoot;
    devicesRoot.id   = DevicesId;
    devicesRoot.name = "All Devices";

    std::map<std::string, int> seenKeys;
    int layoutY = 0;

    auto applyRename = [&](ElementNode& n)
    {
        auto it = config.renames.find(n.id);
        if(it != config.renames.end() && !it->second.empty()) n.name = it->second;
    };

    for(RGBControllerInterface* c : controllers)
    {
        if(!c) continue;

        std::string baseKey = DeviceKey(c, 0);
        int ordinal = seenKeys[baseKey]++;
        std::string devKey = ordinal == 0 ? baseKey : DeviceKey(c, ordinal);

        ElementNode dev;
        dev.id   = devKey;
        dev.name = c->GetDisplayName();     /* the name set in OpenRGB, if any */
        applyRename(dev);

        int devX = 0, devY = layoutY;
        auto devOff = config.offsets.find(devKey);
        if(devOff != config.offsets.end())
        {
            devX = devOff->second.first;
            devY = devOff->second.second;
        }
        int devExtentY = 0;
        int zoneY = 0;

        for(unsigned int z = 0; z < c->GetZoneCount(); z++)
        {
            unsigned int count = c->GetZoneLEDsCount(z);
            if(count == 0) continue;

            unsigned int start = c->GetZoneStartIndex(z);
            std::string zoneKey = devKey + "/z" + std::to_string(z);

            ElementNode zone;
            zone.id   = zoneKey;
            zone.name = c->GetZoneDisplayName(z);   /* e.g. "CPU Block" for "Addressable RGB Header 1" */
            applyRename(zone);

            int zx = devX, zy = devY + zoneY;
            auto zOff = config.offsets.find(zoneKey);
            if(zOff != config.offsets.end())
            {
                zx = devX + zOff->second.first;
                zy = devY + zOff->second.second;
            }

            auto makeLeaf = [&](unsigned int localIdx, int x, int y) -> NodeId
            {
                ElementNode leaf;
                leaf.id     = zoneKey + "/l" + std::to_string(localIdx);
                leaf.isLeaf = true;
                std::string ledName = c->GetLEDDisplayName(start + localIdx);
                leaf.name   = ledName.empty() ? ("LED " + std::to_string(localIdx + 1)) : ledName;
                applyRename(leaf);
                leaf.locX   = x;
                leaf.locY   = y;
                leaf.leafIndex = (int)tree->leaves.size();
                tree->leaves.push_back(leaf.id);
                tree->patch.push_back({c, start + localIdx});
                NodeId id = leaf.id;
                tree->AddNode(std::move(leaf));
                return id;
            };

            zone_type zt = c->GetZoneType(z);
            unsigned int mw = c->GetZoneMatrixMapWidth(z);
            unsigned int mh = c->GetZoneMatrixMapHeight(z);
            const unsigned int* map = c->GetZoneMatrixMapData(z);
            unsigned int segCount = c->GetZoneSegmentCount(z);

            int zoneHeight = 1;

            if(zt == ZONE_TYPE_MATRIX && map && mw > 0 && mh > 0)
            {
                /*-----------------------------------------*\
                | Rows become strings, top row first.       |
                \*-----------------------------------------*/
                std::set<unsigned int> used;
                for(unsigned int row = 0; row < mh; row++)
                {
                    ElementNode rowNode;
                    rowNode.id   = zoneKey + "/r" + std::to_string(row);
                    rowNode.name = "Row " + std::to_string(row + 1);
                    applyRename(rowNode);
                    for(unsigned int col = 0; col < mw; col++)
                    {
                        unsigned int v = map[row * mw + col];
                        if(v == 0xFFFFFFFF || v >= count || used.count(v)) continue;
                        used.insert(v);
                        rowNode.children.push_back(makeLeaf(v, zx + (int)col, zy + (int)row));
                    }
                    if(!rowNode.children.empty())
                    {
                        zone.children.push_back(rowNode.id);
                        tree->AddNode(std::move(rowNode));
                    }
                }
                /* LEDs not referenced by the map still get a home */
                ElementNode extra;
                extra.id   = zoneKey + "/unmapped";
                extra.name = "Unmapped";
                for(unsigned int i = 0; i < count; i++)
                {
                    if(!used.count(i)) extra.children.push_back(makeLeaf(i, zx + (int)i, zy + (int)mh));
                }
                if(!extra.children.empty())
                {
                    zone.children.push_back(extra.id);
                    tree->AddNode(std::move(extra));
                }
                zoneHeight = (int)mh + 1;
                zone.orientation = NodeOrientation::Horizontal;
            }
            else if(segCount > 0)
            {
                std::set<unsigned int> used;
                for(unsigned int s = 0; s < segCount; s++)
                {
                    ElementNode seg;
                    seg.id   = zoneKey + "/s" + std::to_string(s);
                    seg.name = c->GetZoneSegmentName(z, s);
                    applyRename(seg);
                    unsigned int sstart = c->GetZoneSegmentStartIndex(z, s);
                    unsigned int scount = c->GetZoneSegmentLEDsCount(z, s);
                    for(unsigned int i = 0; i < scount; i++)
                    {
                        unsigned int li = sstart + i;
                        if(li >= count || used.count(li)) continue;
                        used.insert(li);
                        seg.children.push_back(makeLeaf(li, zx + (int)li, zy));
                    }
                    if(!seg.children.empty())
                    {
                        zone.children.push_back(seg.id);
                        tree->AddNode(std::move(seg));
                    }
                }
                for(unsigned int i = 0; i < count; i++)
                {
                    if(!used.count(i)) zone.children.push_back(makeLeaf(i, zx + (int)i, zy));
                }
            }
            else
            {
                for(unsigned int i = 0; i < count; i++)
                {
                    zone.children.push_back(makeLeaf(i, zx + (int)i, zy));
                }
            }

            auto ori = config.orientations.find(zone.id);
            if(ori != config.orientations.end()) zone.orientation = ori->second;

            zoneY += zoneHeight + 1;
            devExtentY = zoneY;
            dev.children.push_back(zone.id);
            tree->AddNode(std::move(zone));
        }

        if(dev.children.empty()) continue;

        auto ori = config.orientations.find(dev.id);
        if(ori != config.orientations.end()) dev.orientation = ori->second;

        layoutY += devExtentY + 1;
        devicesRoot.children.push_back(dev.id);
        tree->AddNode(std::move(dev));
    }

    /*-----------------------------------------------------*\
    | User groups. A group may reference devices, zones,    |
    | rows, LEDs or other groups; missing ids are dropped.  |
    \*-----------------------------------------------------*/
    ElementNode groupsRoot;
    groupsRoot.id   = GroupsId;
    groupsRoot.name = "Groups";
    std::set<NodeId> groupIds;
    for(const UserGroup& ug : config.groups) groupIds.insert(ug.id);
    std::set<NodeId> nested;
    for(const UserGroup& ug : config.groups)
    {
        for(const NodeId& c : ug.children) if(groupIds.count(c)) nested.insert(c);
    }

    for(const UserGroup& ug : config.groups)
    {
        ElementNode g;
        g.id = ug.id;
        g.name = ug.name;
        g.isUserGroup = true;
        for(const NodeId& c : ug.children)
        {
            if(c == ug.id) continue;
            if(tree->nodes.count(c) || groupIds.count(c)) g.children.push_back(c);
        }
        auto ori = config.orientations.find(g.id);
        if(ori != config.orientations.end()) g.orientation = ori->second;
        if(!nested.count(ug.id)) groupsRoot.children.push_back(g.id);
        tree->AddNode(std::move(g));
    }

    tree->AddNode(devicesRoot);
    tree->roots.push_back(DevicesId);
    tree->AddNode(groupsRoot);
    tree->roots.push_back(GroupsId);

    tree->LinkParents();
    tree->states = config.states;
    return tree;
}

}
