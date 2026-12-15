/*---------------------------------------------------------*\
| FxState.cpp                                               |
|                                                           |
|   Port of Vixen 3's State effect (Effect/State): lights   |
|   the elements of State items defined on a prop, chosen   |
|   statically, from a mark collection, or from a custom    |
|   list, optionally cycling through them.                  |
|                                                           |
|   State definitions live in Display Setup (Vixen keeps    |
|   them in the element's State property).                  |
\*---------------------------------------------------------*/

#include <algorithm>
#include <map>
#include <set>
#include "EffectBase.h"

namespace Seq
{
namespace
{

constexpr int MinIterations  = 1;
constexpr int MaxIterations  = 5000;
constexpr int MinCycleOffset = 0;
constexpr int MaxCycleOffset = 100;

enum RenderSourceE { SrcStateItem = 0, SrcMarkCollection = 1, SrcCustom = 2 };
enum PlaybackModeE { PlayDefault = 0, PlayIterate = 1 };

struct Interval
{
    const StateItemDef* item;
    double              startMs;    /* relative to the effect start */
    double              durMs;
    bool                hasOverride = false;
    Color               colorOverride;
};

struct CustomRow
{
    std::string itemId;
    Color       color = Colors::White;
};

int NormalizeIterations(int v) { return std::clamp(v, MinIterations, MaxIterations); }
int NormalizeCycleOffset(int off, int slots) { return off > 0 && slots > 0 ? off % slots : 0; }
long long TotalSlots(int slots, int iterations) { return (long long)slots * NormalizeIterations(iterations); }
int OffsetSlotIndex(long long i, int slots, int off) { return (int)(((i % slots) + off) % slots); }

/* StateRenderPlanner.GetIntervalDuration: equal slots, the last takes the remainder */
double IntervalDuration(double total, long long count, long long index, double startSoFar)
{
    return index == count - 1 ? total - startSoFar : total / (double)count;
}

std::vector<std::string> UniqueNames(const std::vector<StateItemDef>& items)
{
    std::vector<std::string> names;
    std::set<std::string> known;
    for(const auto& it : items) if(known.insert(it.name).second) names.push_back(it.name);
    return names;
}

std::vector<std::string> ParseNames(const std::string& text)
{
    std::vector<std::string> out;
    size_t pos = 0;
    while(true)
    {
        size_t comma = text.find(',', pos);
        std::string seg = text.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        size_t a = seg.find_first_not_of(" \t\r\n");
        size_t b = seg.find_last_not_of(" \t\r\n");
        out.push_back(a == std::string::npos ? std::string() : seg.substr(a, b - a + 1));
        if(comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}

Color ItemColor(const StateItemDef& it)
{
    return Color((uint8_t)(it.argb >> 24), (uint8_t)(it.argb >> 16), (uint8_t)(it.argb >> 8), (uint8_t)it.argb);
}

class FxState : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        auto iterate = [](const PropertyBag& b) { return b.I("PlaybackMode") == PlayIterate; };

        s.Choice("StateDefinition", "State", "Config", "stateDefinitions")
            .description = "The State definition (from Display Setup) to render.";
        s.Enum("PlaybackMode", "Playback Mode", "Config", PlayDefault, {"Default", "Cycle"})
            .description = "Default lights every active State item together; Cycle steps through them in turn.";
        PropDesc& it = s.Int("Iterations", "Iterations", "Config", 1, MinIterations, MaxIterations);
        it.description = "How many times the State item sequence repeats in Cycle mode.";
        it.visible = iterate;
        PropDesc& off = s.Int("CycleOffset", "Cycle Offset", "Config", 0, MinCycleOffset, MaxCycleOffset);
        off.description = "Number of Cycle timing slots to skip before the sequence begins.";
        off.visible = iterate;
        s.Enum("RenderSource", "Render Source", "Config", SrcStateItem, {"State Item", "Mark Collection", "Custom"})
            .description = "Where the active State items come from.";
        PropDesc& si = s.Choice("StateItem", "State Item", "Config", "stateItems");
        si.description = "The State item to render, or all of them.";
        si.visible = [](const PropertyBag& b) { return b.I("RenderSource") == SrcStateItem; };
        PropDesc& mc = s.MarkCollection("MarkCollectionId", "Mark Collection", "Config");
        mc.description = "Marks whose text names the State items to show (comma separated).";
        mc.visible = [](const PropertyBag& b) { return b.I("RenderSource") == SrcMarkCollection; };
        PropDesc& ci = s.Bool("CycleIndividually", "Cycle Individually", "Config", true);
        ci.description = "Cycle each custom row in its own slot; off groups consecutive rows with the same State item name.";
        ci.visible = [](const PropertyBag& b) { return b.I("RenderSource") == SrcCustom && b.I("PlaybackMode") == PlayIterate; };
        PropDesc& cs = s.ObjectList("CustomStateItems", "Custom State Items", "Config", "State Item", [](PropertySchema& sub)
        {
            sub.Choice("StateItem", "State Item", "Config", "stateItems");
            sub.ColorP("Color", "Color", "Config", Colors::White);
        });
        cs.description = "Ordered State items with their own colours.";
        cs.visible = [](const PropertyBag& b) { return b.I("RenderSource") == SrcCustom; };
        s.Bool("ShowEffectVisual", "Effect Visual", "Effect Visual", true)
            .description = "Timeline display option (kept for Vixen compatibility).";
    }

    void InitForTarget(PropertyBag& props, const ElementTree& tree, const NodeId& target) override
    {
        Effect::InitForTarget(props, tree, target);
        /* Vixen selects the first discovered definition */
        for(const StateDefinitionDef& d : tree.states)
        {
            if(d.owner == target || tree.IsAncestor(target, d.owner))
            {
                props.Set("StateDefinition", d.id);
                break;
            }
        }
    }

protected:
    void DoRender() override
    {
        const StateDefinitionDef* def = FindDefinition();
        if(!def || TimeSpanMs <= 0) return;
        std::vector<Interval> intervals = CreateIntervals(*def);
        for(const Interval& iv : intervals)
        {
            if(Cancelled()) return;
            if(iv.durMs <= 0) continue;
            Color c = iv.hasOverride ? iv.colorOverride : ItemColor(*iv.item);
            for(const NodeId& node : iv.item->nodes)
            {
                if(!InScope(node)) continue;
                AddIntent(node, iv.startMs, iv.durMs, c, c, 1.0, 1.0);
            }
        }
    }

private:
    const StateDefinitionDef* FindDefinition() const
    {
        const std::string& id = P->S("StateDefinition");
        for(const StateDefinitionDef& d : Tree->states)
        {
            if(d.id == id && InScope(d.owner)) return &d;
        }
        return nullptr;
    }

    bool InScope(const NodeId& node) const
    {
        for(const NodeId& t : TargetNodes)
        {
            if(node == t || Tree->IsAncestor(t, node)) return true;
        }
        return false;
    }

    std::vector<CustomRow> CustomRows() const
    {
        std::vector<CustomRow> rows;
        for(const auto& bag : P->L("CustomStateItems").items)
        {
            if(!bag) continue;
            rows.push_back({bag->S("StateItem"), bag->C("Color")});
        }
        return rows;
    }

    std::vector<Interval> CreateIntervals(const StateDefinitionDef& def) const
    {
        int mode = P->I("PlaybackMode");
        int iterations = P->I("Iterations");
        int cycleOffset = P->I("CycleOffset");
        switch(P->I("RenderSource"))
        {
            case SrcCustom:         return CustomIntervals(def, CustomRows(), mode, iterations, P->B("CycleIndividually"), cycleOffset);
            case SrcMarkCollection: return MarkIntervals(def, mode, iterations, cycleOffset);
            default:                return StateItemIntervals(def, P->S("StateItem"), mode, iterations, cycleOffset);
        }
    }

    std::vector<Interval> StateItemIntervals(const StateDefinitionDef& def, const std::string& selectedId, int mode, int iterations, int cycleOffset) const
    {
        std::vector<Interval> out;
        const auto& items = def.items;
        if(items.empty()) return out;
        if(!selectedId.empty())
        {
            const StateItemDef* sel = nullptr;
            for(const auto& it : items) if(it.id == selectedId) sel = &it;
            if(!sel) return out;
            for(const auto& it : items) if(it.name == sel->name) out.push_back({&it, 0, TimeSpanMs});
            return out;
        }
        if(mode != PlayIterate)
        {
            for(const auto& it : items) out.push_back({&it, 0, TimeSpanMs});
            return out;
        }
        std::vector<std::string> names = UniqueNames(items);
        if(names.empty()) return out;
        int off = NormalizeCycleOffset(cycleOffset, (int)names.size());
        long long count = TotalSlots((int)names.size(), iterations);
        double start = 0;
        for(long long i = 0; i < count; i++)
        {
            double dur = IntervalDuration(TimeSpanMs, count, i, start);
            const std::string& name = names[OffsetSlotIndex(i, (int)names.size(), off)];
            for(const auto& it : items) if(it.name == name) out.push_back({&it, start, dur});
            start += dur;
        }
        return out;
    }

    std::vector<Interval> MarkIntervals(const StateDefinitionDef& def, int mode, int iterations, int cycleOffset) const
    {
        std::vector<Interval> out;
        if(def.items.empty()) return out;
        const MarkCollection* mc = Ctx->FindMarks(P->S("MarkCollectionId"));
        if(!mc) return out;
        std::map<std::string, std::vector<const StateItemDef*>> groups;
        for(const auto& it : def.items) groups[it.name].push_back(&it);
        double effStart = Ctx->startMs, effEnd = Ctx->startMs + TimeSpanMs;
        for(const Mark& m : mc->marks)
        {
            double mEnd = m.startMs + m.durationMs;
            /* MarksInclusiveOfTime */
            if(m.startMs > effEnd || mEnd < effStart) continue;
            double is = std::max(m.startMs, effStart) - effStart;
            double ie = std::min(mEnd, effEnd) - effStart;
            double idur = ie - is;
            if(idur <= 0) continue;
            std::vector<std::string> names = ParseNames(m.text);
            if(mode == PlayIterate)
            {
                if(names.empty()) continue;
                double segStart = is;
                int off = NormalizeCycleOffset(cycleOffset, (int)names.size());
                long long count = TotalSlots((int)names.size(), iterations);
                for(long long i = 0; i < count; i++)
                {
                    double dur = IntervalDuration(idur, count, i, segStart - is);
                    const std::string& n = names[OffsetSlotIndex(i, (int)names.size(), off)];
                    auto g = groups.find(n);
                    if(!n.empty() && g != groups.end())
                    {
                        for(const StateItemDef* it : g->second) out.push_back({it, segStart, dur});
                    }
                    segStart += dur;
                }
            }
            else
            {
                std::set<std::string> seen;
                for(const std::string& n : names)
                {
                    if(n.empty() || !seen.insert(n).second) continue;
                    auto g = groups.find(n);
                    if(g == groups.end()) continue;
                    for(const StateItemDef* it : g->second) out.push_back({it, is, idur});
                }
            }
        }
        return out;
    }

    std::vector<Interval> CustomIntervals(const StateDefinitionDef& def, const std::vector<CustomRow>& rows, int mode, int iterations,
                                          bool individually, int cycleOffset) const
    {
        std::vector<Interval> out;
        if(rows.empty()) return out;
        std::map<std::string, const StateItemDef*> byId;
        for(const auto& it : def.items) byId.emplace(it.id, &it);
        auto lookup = [&](const std::string& id) -> const StateItemDef*
        {
            if(id.empty()) return nullptr;
            auto f = byId.find(id);
            return f == byId.end() ? nullptr : f->second;
        };

        if(mode != PlayIterate)
        {
            std::set<std::string> rendered;
            for(const CustomRow& r : rows)
            {
                if(r.itemId.empty() || !rendered.insert(r.itemId).second) continue;
                const StateItemDef* it = lookup(r.itemId);
                if(!it) continue;
                out.push_back({it, 0, TimeSpanMs, true, r.color});
            }
            return out;
        }

        if(individually)
        {
            int n = (int)rows.size();
            int off = NormalizeCycleOffset(cycleOffset, n);
            long long count = TotalSlots(n, iterations);
            double start = 0;
            for(long long i = 0; i < count; i++)
            {
                double dur = IntervalDuration(TimeSpanMs, count, i, start);
                const CustomRow& r = rows[OffsetSlotIndex(i, n, off)];
                if(const StateItemDef* it = lookup(r.itemId)) out.push_back({it, start, dur, true, r.color});
                start += dur;
            }
            return out;
        }

        /* grouped: consecutive rows with the same State item name share a slot */
        auto key = [&](const CustomRow& r) -> std::string
        {
            if(r.itemId.empty()) return "None:";
            const StateItemDef* it = lookup(r.itemId);
            return it ? "Name:" + it->name : "Missing:" + r.itemId;
        };
        std::vector<std::vector<CustomRow>> groups;
        std::string currentKey;
        for(const CustomRow& r : rows)
        {
            std::string k = key(r);
            if(!groups.empty() && !groups.back().empty() && k != currentKey) groups.emplace_back();
            if(groups.empty()) groups.emplace_back();
            groups.back().push_back(r);
            currentKey = k;
        }
        int n = (int)groups.size();
        int off = NormalizeCycleOffset(cycleOffset, n);
        long long count = TotalSlots(n, iterations);
        double start = 0;
        for(long long i = 0; i < count; i++)
        {
            double dur = IntervalDuration(TimeSpanMs, count, i, start);
            for(const CustomRow& r : groups[OffsetSlotIndex(i, n, off)])
            {
                if(const StateItemDef* it = lookup(r.itemId)) out.push_back({it, start, dur, true, r.color});
            }
            start += dur;
        }
        return out;
    }
};

}

SEQ_REGISTER_EFFECT(FxState, "State", "State", "Basic Lighting", 169, 169, 169,
                    "Lights the elements of State items defined on a prop (Display Setup > States), statically, from marks or a custom list.")

}
