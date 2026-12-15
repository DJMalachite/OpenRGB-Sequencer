/*---------------------------------------------------------*\
| Sequence.cpp                                              |
|                                                           |
|   Sequence model and JSON load/save. The layer mixing     |
|   filters are ported from Vixen 3 (Copyright Vixen        |
|   Team, BSD-style licence; see THIRD_PARTY_NOTICES.md).   |
\*---------------------------------------------------------*/

#include "Sequence.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include "EffectBase.h"

namespace Seq
{

std::string NewId()
{
    static std::mt19937_64 eng((uint64_t)std::chrono::high_resolution_clock::now().time_since_epoch().count());
    static std::mutex m;
    std::lock_guard<std::mutex> lk(m);
    uint64_t a = eng();
    uint64_t b = eng();
    char buf[40];
    snprintf(buf, sizeof(buf), "%08x-%04x-%04x-%04x-%012llx",
             (unsigned)(a >> 32), (unsigned)((a >> 16) & 0xFFFF), (unsigned)(a & 0xFFFF),
             (unsigned)(b >> 48), (unsigned long long)(b & 0xFFFFFFFFFFFFull));
    return buf;
}

/*---------------------------------------------------------*\
| Marks                                                     |
\*---------------------------------------------------------*/
static const char* MarkTypeName(MarkCollectionType t)
{
    switch(t)
    {
        case MarkCollectionType::Phoneme: return "Phoneme";
        case MarkCollectionType::Word:    return "Word";
        case MarkCollectionType::Phrase:  return "Phrase";
        default:                          return "Generic";
    }
}

static MarkCollectionType MarkTypeFromName(const std::string& s)
{
    if(s == "Phoneme") return MarkCollectionType::Phoneme;
    if(s == "Word")    return MarkCollectionType::Word;
    if(s == "Phrase")  return MarkCollectionType::Phrase;
    return MarkCollectionType::Generic;
}

void MarkCollection::Sort()
{
    std::stable_sort(marks.begin(), marks.end(), [](const Mark& a, const Mark& b) { return a.startMs < b.startMs; });
}

nlohmann::json MarkCollection::ToJson() const
{
    nlohmann::json j;
    j["id"] = id;
    j["name"] = name;
    j["color"] = color.ToHex();
    j["type"] = MarkTypeName(type);
    j["visible"] = visible;
    j["locked"] = locked;
    j["showGrid"] = showGrid;
    j["level"] = level;
    j["lineWidth"] = lineWidth;
    j["showMarkBar"] = showMarkBar;
    nlohmann::json ms = nlohmann::json::array();
    for(const Mark& m : marks)
    {
        nlohmann::json mj = {{"t", m.startMs}, {"d", m.durationMs}};
        if(!m.text.empty()) mj["text"] = m.text;
        ms.push_back(mj);
    }
    j["marks"] = ms;
    return j;
}

MarkCollection MarkCollection::FromJson(const nlohmann::json& j)
{
    MarkCollection mc;
    mc.id = j.value("id", NewId());
    mc.name = j.value("name", std::string("Marks"));
    mc.color = Color::FromHex(j.value("color", std::string("#FFFFFF00")));
    mc.type = MarkTypeFromName(j.value("type", std::string("Generic")));
    mc.visible = j.value("visible", true);
    mc.locked = j.value("locked", false);
    mc.showGrid = j.value("showGrid", true);
    mc.level = j.value("level", 1);
    mc.lineWidth = j.value("lineWidth", 1);
    mc.showMarkBar = j.value("showMarkBar", true);
    if(j.contains("marks"))
    {
        for(const auto& m : j["marks"])
        {
            Mark mk;
            mk.startMs = m.value("t", 0.0);
            mk.durationMs = m.value("d", 0.0);
            mk.text = m.value("text", std::string());
            mc.marks.push_back(mk);
        }
    }
    mc.Sort();
    return mc;
}

/*---------------------------------------------------------*\
| Layers and mixing filters                                 |
| (ports of Vixen.Modules.LayerMixingFilter.*)              |
\*---------------------------------------------------------*/
const char* MixFilterName(MixFilter f)
{
    switch(f)
    {
        case MixFilter::HighestValue:     return "Highest Value";
        case MixFilter::ProportionalMix:  return "Proportional Mix";
        case MixFilter::Mask:             return "Mask";
        case MixFilter::MaskFill:         return "Mask and Fill";
        case MixFilter::IntensityOverlay: return "Intensity Overlay";
        case MixFilter::MultiplyColor:    return "Multiply Color";
        case MixFilter::ColorChange:      return "Color Change";
        case MixFilter::LumaKey:          return "Luma Key";
        case MixFilter::ChromaKey:        return "Chroma Key";
    }
    return "Highest Value";
}

std::vector<std::string> MixFilterNames()
{
    std::vector<std::string> out;
    for(int i = 0; i <= (int)MixFilter::ChromaKey; i++) out.push_back(MixFilterName((MixFilter)i));
    return out;
}

nlohmann::json Layer::ToJson() const
{
    nlohmann::json j;
    j["id"] = id;
    j["name"] = name;
    j["filter"] = MixFilterName(filter);
    j["enabled"] = enabled;
    j["default"] = isDefault;
    j["params"] = {
        {"lower", params.lowerLimit}, {"upper", params.upperLimit},
        {"keyColor", params.keyColor.ToHex()}, {"keyHue", params.keyHue}, {"keySat", params.keySaturation},
        {"hueTol", params.hueTolerance}, {"satTol", params.saturationTolerance},
        {"transparentOnZero", params.transparentOnZeroBrightness},
        {"excludeZero", params.excludeZeroValues}, {"requiresPartner", params.requiresMixingPartner}
    };
    return j;
}

Layer Layer::FromJson(const nlohmann::json& j)
{
    Layer l;
    l.id = j.value("id", NewId());
    l.name = j.value("name", std::string("Layer"));
    std::string fn = j.value("filter", std::string("Highest Value"));
    for(int i = 0; i <= (int)MixFilter::ChromaKey; i++)
    {
        if(fn == MixFilterName((MixFilter)i)) l.filter = (MixFilter)i;
    }
    l.enabled = j.value("enabled", true);
    l.isDefault = j.value("default", false);
    if(j.contains("params"))
    {
        const auto& p = j["params"];
        l.params.lowerLimit = p.value("lower", 0.0);
        l.params.upperLimit = p.value("upper", 0.0);
        l.params.keyColor = Color::FromHex(p.value("keyColor", std::string("#FF00FF00")));
        l.params.keyHue = p.value("keyHue", 120.0);
        l.params.keySaturation = p.value("keySat", 1.0);
        l.params.hueTolerance = p.value("hueTol", 5.0);
        l.params.saturationTolerance = p.value("satTol", 0.05);
        l.params.transparentOnZeroBrightness = p.value("transparentOnZero", true);
        l.params.excludeZeroValues = p.value("excludeZero", true);
        l.params.requiresMixingPartner = p.value("requiresPartner", false);
    }
    return l;
}

bool MixRequiresPartner(const Layer& layer)
{
    switch(layer.filter)
    {
        case MixFilter::IntensityOverlay:
        case MixFilter::ColorChange:
            return true;
        case MixFilter::MaskFill:
            return layer.params.requiresMixingPartner;
        default:
            return false;
    }
}

static double Round2(double v)
{
    return std::round(v * 100.0) / 100.0;
}

Color MixCombine(const Layer& layer, const Color& high, const Color& low)
{
    const MixParams& p = layer.params;
    switch(layer.filter)
    {
        case MixFilter::HighestValue:
            return Color(255, std::max(high.r, low.r), std::max(high.g, low.g), std::max(high.b, low.b));

        case MixFilter::ProportionalMix:
        {
            HSV hsv = HSV::FromRGB(low);
            hsv.V = hsv.V * (1 - HSV::VFromRgb(high));
            Color l = hsv.ToRGB();
            return Color(255, std::max(high.r, l.r), std::max(high.g, l.g), std::max(high.b, l.b));
        }

        case MixFilter::Mask:
            if(HSV::VFromRgb(high) > 0) return Color(255, 0, 0, 0);
            return low;

        case MixFilter::MaskFill:
            if(HSV::VFromRgb(high) > 0 || !p.excludeZeroValues) return high;
            return low;

        case MixFilter::IntensityOverlay:
        {
            double v = HSV::VFromRgb(high);
            HSV c = HSV::FromRGB(low);
            c.V = c.V * v;
            return c.ToRGB();
        }

        case MixFilter::MultiplyColor:
        {
            auto conv = [](int hv, int lv) -> uint8_t
            {
                double n = hv > 0 ? (lv * (1.0 - (hv / 255.0))) : lv;
                return (uint8_t)n;
            };
            return Color(255, conv(high.r, low.r), conv(high.g, low.g), conv(high.b, low.b));
        }

        case MixFilter::ColorChange:
        {
            double i = HSV::VFromRgb(low);
            HSV c = HSV::FromRGB(high);
            c.V = i * c.V;
            return c.ToRGB();
        }

        case MixFilter::LumaKey:
        {
            double lv = Round2(HSV::VFromRgb(low));
            return (lv >= p.lowerLimit && lv <= p.upperLimit) ? high : low;
        }

        case MixFilter::ChromaKey:
        {
            if(p.transparentOnZeroBrightness && high.GetBrightness() == 0) return low;
            double lv = Round2(HSV::VFromRgb(low));
            if(!(lv >= p.lowerLimit && lv <= p.upperLimit)) return low;
            double ls = Round2(HSV::FromRGB(low).S);
            if(!(ls <= p.keySaturation + p.saturationTolerance && ls >= p.keySaturation - p.saturationTolerance)) return low;
            double lh = low.GetHue();
            if(lh - p.hueTolerance > 0 && lh + p.hueTolerance < 360 &&
               lh >= p.keyHue - p.hueTolerance && lh <= p.keyHue + p.hueTolerance) return high;
            if(p.keyHue - p.hueTolerance <= 0 &&
               (lh >= p.keyHue - p.hueTolerance + 360 || lh <= p.keyHue + p.hueTolerance)) return high;
            if(p.keyHue + p.hueTolerance >= 360 &&
               lh >= p.keyHue - p.hueTolerance && lh <= p.keyHue + p.hueTolerance - 360) return high;
            return low;
        }
    }
    return high;
}

/*---------------------------------------------------------*\
| Effects                                                   |
\*---------------------------------------------------------*/
void EffectFrames::Transform(bool reverse, bool invert)
{
    const size_t cols = leaves.size();
    if(frames <= 0 || cols == 0 || px.size() < (size_t)frames * cols) return;
    if(reverse)
    {
        for(int a = 0, b = frames - 1; a < b; a++, b--)
            std::swap_ranges(px.begin() + (size_t)a * cols, px.begin() + (size_t)(a + 1) * cols, px.begin() + (size_t)b * cols);
    }
    if(invert)
    {
        /* column c drives the LED at the mirrored position along the target */
        std::reverse(leaves.begin(), leaves.end());
    }
}

nlohmann::json EffectInstance::ToJson() const
{
    nlohmann::json j;
    j["id"] = id;
    j["type"] = typeId;
    j["start"] = startMs;
    j["duration"] = durationMs;
    j["target"] = target;
    j["layer"] = layerId;
    j["props"] = props.ToJson();
    if(reverse) j["reverse"] = true;
    if(invert)  j["invert"]  = true;
    return j;
}

EffectPtr Sequence::EffectFromJson(const nlohmann::json& j)
{
    auto e = std::make_shared<EffectInstance>();
    e->id = j.value("id", NewId());
    e->typeId = j.value("type", std::string());
    e->startMs = j.value("start", 0.0);
    e->durationMs = std::max(1.0, j.value("duration", 1000.0));
    e->target = j.value("target", std::string());
    e->layerId = j.value("layer", std::string());
    e->props = EffectRegistry::NewProps(e->typeId);
    if(j.contains("props")) e->props.FromJson(j["props"]);
    e->reverse = j.value("reverse", false);
    e->invert  = j.value("invert", false);
    return e;
}

/*---------------------------------------------------------*\
| Sequence                                                  |
\*---------------------------------------------------------*/
Sequence::Sequence()
{
    Layer def;
    def.id = "default";
    def.name = "Default Layer";
    def.isDefault = true;
    layers.push_back(def);
}

const Layer* Sequence::FindLayer(const std::string& id) const
{
    for(const Layer& l : layers) if(l.id == id) return &l;
    return nullptr;
}

int Sequence::LayerIndex(const std::string& id) const
{
    for(size_t i = 0; i < layers.size(); i++) if(layers[i].id == id) return (int)i;
    return 0;
}

const MarkCollection* Sequence::FindMarks(const std::string& id) const
{
    for(const MarkCollection& m : markCollections) if(m.id == id) return &m;
    return nullptr;
}

MarkCollection* Sequence::FindMarks(const std::string& id)
{
    for(MarkCollection& m : markCollections) if(m.id == id) return &m;
    return nullptr;
}

EffectPtr Sequence::FindEffect(const std::string& id) const
{
    for(const EffectPtr& e : effects) if(e->id == id) return e;
    return nullptr;
}

void Sequence::SortEffects()
{
    std::stable_sort(effects.begin(), effects.end(), [](const EffectPtr& a, const EffectPtr& b) { return a->startMs < b->startMs; });
}

double Sequence::ContentEndMs() const
{
    double end = 0;
    for(const EffectPtr& e : effects) end = std::max(end, e->EndMs());
    return end;
}

nlohmann::json Sequence::ToJson() const
{
    nlohmann::json j;
    j["format"] = "OpenRGBSequencer";
    j["version"] = 1;
    j["name"] = name;
    j["length"] = lengthMs;
    j["frameMs"] = frameMs;
    j["audio"] = audioPath;
    j["zoom"] = zoomPxPerSec;
    if(grid.bpm > 0)
    {
        j["grid"] = { { "bpm", grid.bpm }, { "offset", grid.offsetMs }, { "beatsPerBar", grid.beatsPerBar },
                      { "subdivisions", grid.subdivisions }, { "visible", grid.visible }, { "snap", grid.snap } };
    }
    nlohmann::json ls = nlohmann::json::array();
    for(const Layer& l : layers) ls.push_back(l.ToJson());
    j["layers"] = ls;
    nlohmann::json ms = nlohmann::json::array();
    for(const MarkCollection& m : markCollections) ms.push_back(m.ToJson());
    j["marks"] = ms;
    nlohmann::json mk = nlohmann::json::array();
    for(const Marker& m : markers) mk.push_back({{"t", m.ms}, {"name", m.name}, {"color", m.color.ToHex()}});
    j["markers"] = mk;
    nlohmann::json es = nlohmann::json::array();
    for(const EffectPtr& e : effects) es.push_back(e->ToJson());
    j["effects"] = es;
    nlohmann::json rs = nlohmann::json::object();
    for(const auto& kv : rows)
    {
        if(kv.second.expanded || kv.second.height) rs[kv.first] = {{"expanded", kv.second.expanded}, {"height", kv.second.height}};
    }
    j["rows"] = rs;
    return j;
}

bool Sequence::FromJson(const nlohmann::json& j, std::string& error)
{
    if(!j.is_object() || j.value("format", std::string()) != "OpenRGBSequencer")
    {
        error = "Not an OpenRGB Sequencer file.";
        return false;
    }
    name = j.value("name", std::string("Untitled"));
    lengthMs = std::max(1000.0, j.value("length", 60000.0));
    frameMs = std::clamp(j.value("frameMs", 50), 10, 1000);
    audioPath = j.value("audio", std::string());
    zoomPxPerSec = j.value("zoom", 100.0);
    grid = TempoGrid();
    if(j.contains("grid") && j["grid"].is_object())
    {
        const auto& g = j["grid"];
        grid.bpm          = std::max(0.0, g.value("bpm", 0.0));
        grid.offsetMs     = g.value("offset", 0.0);
        grid.beatsPerBar  = std::clamp(g.value("beatsPerBar", 4), 1, 32);
        grid.subdivisions = std::clamp(g.value("subdivisions", 4), 1, 16);
        grid.visible      = g.value("visible", true);
        grid.snap         = g.value("snap", true);
    }

    layers.clear();
    if(j.contains("layers")) for(const auto& l : j["layers"]) layers.push_back(Layer::FromJson(l));
    bool hasDefault = false;
    for(const Layer& l : layers) if(l.isDefault) hasDefault = true;
    if(!hasDefault)
    {
        Layer def;
        def.id = "default";
        def.name = "Default Layer";
        def.isDefault = true;
        layers.insert(layers.begin(), def);
    }

    markCollections.clear();
    if(j.contains("marks")) for(const auto& m : j["marks"]) markCollections.push_back(MarkCollection::FromJson(m));
    markers.clear();
    if(j.contains("markers"))
    {
        for(const auto& m : j["markers"])
        {
            Marker k;
            k.ms    = std::max(0.0, m.value("t", 0.0));
            k.name  = m.value("name", std::string());
            k.color = Color::FromHex(m.value("color", std::string("#FFFFAA00")));
            markers.push_back(k);
        }
        std::stable_sort(markers.begin(), markers.end(), [](const Marker& a, const Marker& b) { return a.ms < b.ms; });
    }

    effects.clear();
    if(j.contains("effects"))
    {
        for(const auto& e : j["effects"])
        {
            EffectPtr ep = EffectFromJson(e);
            if(!EffectRegistry::Find(ep->typeId)) continue;
            if(!FindLayer(ep->layerId)) ep->layerId = layers[0].id;
            effects.push_back(ep);
        }
    }
    SortEffects();

    rows.clear();
    if(j.contains("rows"))
    {
        for(auto it = j["rows"].begin(); it != j["rows"].end(); ++it)
        {
            RowState rs;
            rs.expanded = it.value().value("expanded", false);
            rs.height = it.value().value("height", 0);
            rows[it.key()] = rs;
        }
    }
    modified = false;
    return true;
}

}
