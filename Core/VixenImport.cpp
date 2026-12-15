/*---------------------------------------------------------*\
| VixenImport.cpp                                           |
|                                                           |
|   Vixen 3 stores its setup and sequences as .NET          |
|   DataContract XML. Effect data members are matched to    |
|   the plugin's property keys by name (the ports keep      |
|   Vixen's names), converting curves, gradients, colours   |
|   and enums, with the renames and OnDeserialized          |
|   migrations the ports need.                              |
\*---------------------------------------------------------*/

#include "VixenImport.h"
#include "EffectBase.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <memory>

namespace Seq
{
namespace Vixen
{

#include "VixenImportTables.inc"

/*---------------------------------------------------------*\
| Minimal DOM over QXmlStreamReader (local names only)      |
\*---------------------------------------------------------*/
struct XNode
{
    std::string         name;
    std::string         type;       /* xsi:type, prefix dropped */
    std::string         text;
    bool                nil = false;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<XNode>  kids;

    const XNode* Child(const std::string& n) const
    {
        for(const XNode& k : kids) if(k.name == n) return &k;
        return nullptr;
    }
    std::string Text(const std::string& n, const std::string& def = std::string()) const
    {
        const XNode* c = Child(n);
        return c && !c->nil ? c->Value() : def;
    }
    std::string Value() const
    {
        size_t a = text.find_first_not_of(" \t\r\n");
        if(a == std::string::npos) return std::string();
        size_t b = text.find_last_not_of(" \t\r\n");
        return text.substr(a, b - a + 1);
    }
    std::string Attr(const std::string& n) const
    {
        for(const auto& kv : attrs) if(kv.first == n) return kv.second;
        return std::string();
    }
};

static bool ParseXml(const std::string& path, XNode& root, std::string& error)
{
    QFile f(QString::fromStdString(path));
    if(!f.open(QIODevice::ReadOnly))
    {
        error = "Cannot open " + path;
        return false;
    }
    static const QString xsi = "http://www.w3.org/2001/XMLSchema-instance";
    QXmlStreamReader r(&f);
    std::vector<XNode*> stack{ &root };
    while(!r.atEnd())
    {
        QXmlStreamReader::TokenType t = r.readNext();
        if(t == QXmlStreamReader::StartElement)
        {
            XNode n;
            n.name = r.name().toString().toStdString();
            for(const QXmlStreamAttribute& a : r.attributes())
            {
                if(a.namespaceUri() == xsi)
                {
                    if(a.name() == QLatin1String("type"))
                    {
                        QString v = a.value().toString();
                        n.type = v.mid(v.indexOf(':') + 1).toStdString();
                    }
                    else if(a.name() == QLatin1String("nil"))
                    {
                        n.nil = a.value() == QLatin1String("true");
                    }
                    continue;
                }
                n.attrs.emplace_back(a.name().toString().toStdString(), a.value().toString().toStdString());
            }
            XNode* parent = stack.back();
            parent->kids.push_back(std::move(n));
            stack.push_back(&parent->kids.back());
        }
        else if(t == QXmlStreamReader::EndElement)
        {
            if(stack.size() > 1) stack.pop_back();
        }
        else if(t == QXmlStreamReader::Characters)
        {
            stack.back()->text += r.text().toString().toStdString();
        }
    }
    if(r.hasError())
    {
        error = path + ": " + r.errorString().toStdString();
        return false;
    }
    return true;
}

static const XNode* FirstElement(const XNode& doc)
{
    return doc.kids.empty() ? nullptr : &doc.kids.front();
}

/*---------------------------------------------------------*\
| Scalars                                                   |
\*---------------------------------------------------------*/
static double ToD(const std::string& s, double def = 0)
{
    if(s.empty()) return def;
    try { return std::stod(s); } catch(...) { return def; }
}

static std::string Lower(std::string s)
{
    for(char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

static std::string Norm(const std::string& s)
{
    std::string o;
    for(char c : s) if(std::isalnum((unsigned char)c)) o += (char)std::tolower((unsigned char)c);
    return o;
}

/* xs:duration, as .NET TimeSpan writes it: [-]P[nD][T[nH][nM][n.nS]] */
static double DurationMs(const std::string& s)
{
    if(s.empty()) return 0;
    double sign = 1, total = 0, num = 0;
    size_t i = 0;
    if(s[i] == '-') { sign = -1; i++; }
    bool time = false;
    std::string buf;
    for(; i < s.size(); i++)
    {
        char c = s[i];
        if(c == 'P') continue;
        if(c == 'T') { time = true; continue; }
        if(std::isdigit((unsigned char)c) || c == '.') { buf += c; continue; }
        num = ToD(buf);
        buf.clear();
        switch(c)
        {
            case 'D': total += num * 86400000.0; break;
            case 'H': total += num * 3600000.0; break;
            case 'M': total += time ? num * 60000.0 : num * 30.0 * 86400000.0; break;
            case 'S': total += num * 1000.0; break;
            default: break;
        }
    }
    return sign * total;
}

static bool IsZeroGuid(const std::string& s)
{
    return s.empty() || s.find_first_not_of("0-") == std::string::npos;
}

/*---------------------------------------------------------*\
| Colours                                                   |
\*---------------------------------------------------------*/
static double InvGamma(double v)
{
    return v > 0.0031308 ? 1.055 * std::pow(v, 1.0 / 2.4) - 0.055 : 12.92 * v;
}

static uint8_t Byte01(double v)
{
    if(std::isnan(v) || v < 0) v = 0;
    if(v > 1) v = 1;
    return (uint8_t)std::nearbyint(255.0 * v);     /* Math.Round: half to even */
}

/* VixenModules XYZ.ToRGB (D65, scaled by 100) */
static Color FromXyz(double x, double y, double z)
{
    x = std::clamp(x, 0.0, 95.047);
    y = std::clamp(y, 0.0, 100.0);
    z = std::clamp(z, 0.0, 108.883);
    double r = InvGamma(x * +0.032406 + y * -0.015372 + z * -0.004986);
    double g = InvGamma(x * -0.009689 + y * +0.018758 + z * +0.000415);
    double b = InvGamma(x * +0.000557 + y * -0.002040 + z * +0.010570);
    return Color(255, Byte01(r), Byte01(g), Byte01(b));
}

/* System.Drawing.Color (knownColor/name/state/value) or Vixen's RGB (_r/_g/_b) */
static bool ToColor(const XNode& n, Color& out, bool& empty)
{
    empty = false;
    if(n.Child("_r"))
    {
        out = Color(255, Byte01(ToD(n.Text("_r"))), Byte01(ToD(n.Text("_g"))), Byte01(ToD(n.Text("_b"))));
        return true;
    }
    if(n.Child("_x"))
    {
        out = FromXyz(ToD(n.Text("_x")), ToD(n.Text("_y")), ToD(n.Text("_z")));
        return true;
    }
    if(!n.Child("state")) return false;
    int state = (int)ToD(n.Text("state"));
    if(state & 2)
    {
        out = Color::FromArgbUnchecked((uint32_t)(int64_t)ToD(n.Text("value")));
        return true;
    }
    if(state & 1)
    {
        int k = (int)ToD(n.Text("knownColor"));
        out = Color::FromArgbUnchecked(k > 0 && k < (int)(sizeof(kKnownColors) / sizeof(kKnownColors[0])) ? kKnownColors[k] : 0xFFFFFFFF);
        return true;
    }
    empty = true;
    out = Color(0, 0, 0, 0);
    return true;
}

static Curve ToCurve(const XNode& n)
{
    std::vector<double> xs, ys;
    if(const XNode* pts = n.Child("Points"))
    {
        for(const XNode& p : pts->kids)
        {
            xs.push_back(ToD(p.Text("X")));
            ys.push_back(ToD(p.Text("Y")));
        }
    }
    if(xs.empty()) return Curve();
    return Curve(xs, ys);
}

static ColorGradient ToGradient(const XNode& n)
{
    ColorGradient g;
    std::vector<ColorPoint> cps;
    if(const XNode* cs = n.Child("_colors"))
    {
        for(const XNode& p : cs->kids)
        {
            ColorPoint cp;
            cp.focus    = ToD(p.Text("_focus"), 0.5);
            cp.position = ToD(p.Text("_position"));
            if(const XNode* c = p.Child("_color"))
            {
                bool empty;
                ToColor(*c, cp.color, empty);
            }
            cps.push_back(cp);
        }
    }
    std::vector<AlphaPoint> aps;
    if(const XNode* as = n.Child("_alphas"))
    {
        for(const XNode& p : as->kids)
        {
            AlphaPoint ap;
            ap.focus    = ToD(p.Text("_focus"), 0.5);
            ap.position = ToD(p.Text("_position"));
            ap.alpha    = ToD(p.Text("_alpha"), 1.0);
            aps.push_back(ap);
        }
    }
    if(!cps.empty()) g.SetColors(cps);
    if(!aps.empty()) g.SetAlphas(aps);
    g.Title = n.Text("_title");
    return g;
}

/*---------------------------------------------------------*\
| Effect data members -> properties                         |
\*---------------------------------------------------------*/
static std::string VixenName(const std::string& effect, const std::string& key)
{
    static const std::map<std::string, std::string> perEffect = {
        { "Shockwave.Color",     "Gradient" },
        { "SetLevel.Color",      "color" },
        { "SetLevel.Level",      "level" },
        { "Morph.FillType",      "PolygonFillType" },
        { "Morph.MorphPolygons", "MorphPolygonData" },
        { "Wave.Waves",          "WaveformData" },
    };
    static const std::map<std::string, std::string> global = {
        { "TargetNodeHandling",  "TargetNodeSelection" },
        { "IndividualElements",  "IndividualChannels" },
        { "MeterIntensityCurve", "IntensityCurve" },
    };
    auto p = perEffect.find(effect + "." + key);
    if(p != perEffect.end()) return p->second;
    auto g = global.find(key);
    return g != global.end() ? g->second : key;
}

static int EnumIndex(const std::string& path, const PropDesc& d, const std::string& text)
{
    auto it = kVixenEnums.find(path);
    if(it != kVixenEnums.end() && it->second.size() == d.enumNames.size())
    {
        for(size_t i = 0; i < it->second.size(); i++) if(it->second[i] == text) return (int)i;
    }
    if(!text.empty() && (std::isdigit((unsigned char)text[0]) || text[0] == '-'))
    {
        int v = (int)ToD(text);
        if(v >= 0 && v < (int)d.enumNames.size()) return v;
    }
    std::string t = Norm(text);
    for(size_t i = 0; i < d.enumNames.size(); i++) if(Norm(d.enumNames[i]) == t) return (int)i;
    if(it != kVixenEnums.end())
    {
        /* list lengths differ: match the Vixen name to a display name */
        for(size_t i = 0; i < d.enumNames.size(); i++)
        {
            std::string n = Norm(d.enumNames[i]);
            if(!t.empty() && (n.find(t) != std::string::npos || t.find(n) != std::string::npos)) return (int)i;
        }
    }
    return -1;
}

static void ConvertBag(const std::string& effect, const std::string& prefix, const XNode& data, PropertyBag& bag, SequenceReport& report);

static void FixListItem(const std::string& path, const XNode& v, PropertyBag& item)
{
    if(path != "Morph.MorphPolygons.") return;
    /* MorphPolygonData holds one of Polygon / Line / Ellipse */
    auto points = [](const XNode& shape)
    {
        std::string s;
        if(const XNode* pts = shape.Child("Points"))
        {
            for(const XNode& p : pts->kids)
            {
                char buf[64];
                snprintf(buf, sizeof(buf), "%s%g,%g", s.empty() ? "" : " ", ToD(p.Text("X")), ToD(p.Text("Y")));
                s += buf;
            }
        }
        return s;
    };
    const XNode* poly = v.Child("Polygon");
    const XNode* line = v.Child("Line");
    const XNode* ell  = v.Child("Ellipse");
    if(poly && !poly->nil)
    {
        item.Set("ShapeType", 0);
        item.Set("Points", points(*poly));
    }
    else if(line && !line->nil)
    {
        item.Set("ShapeType", 1);
        item.Set("Points", points(*line));
    }
    else if(ell && !ell->nil)
    {
        item.Set("ShapeType", 2);
        if(const XNode* c = ell->Child("Center"))
        {
            item.Set("CenterX", ToD(c->Text("X")));
            item.Set("CenterY", ToD(c->Text("Y")));
        }
        item.Set("Width", ToD(ell->Text("Width")));
        item.Set("Height", ToD(ell->Text("Height")));
        item.Set("Angle", ToD(ell->Text("Angle")));
        item.Set("StartSideRotation", (int)std::lround(ToD(ell->Text("StartSideRotation"))));
    }
}

static bool ConvertValue(const std::string& effect, const std::string& path, const PropDesc& d, const XNode& v,
                         PropertyBag& bag, PropValue& out, SequenceReport& report)
{
    const std::string txt = v.Value();
    switch(d.type)
    {
        case PropType::Bool:
            out = Lower(txt) == "true";
            return true;
        case PropType::Int:
            out = (int)std::lround(ToD(txt));
            return true;
        case PropType::Double:
            out = ToD(txt);
            return true;
        case PropType::Enum:
        {
            int idx = EnumIndex(path, d, txt);
            if(idx < 0)
            {
                report.warnings.push_back(path + ": unknown value '" + txt + "'");
                return false;
            }
            out = idx;
            return true;
        }
        case PropType::String:
        case PropType::Text:
        case PropType::File:
        case PropType::Choice:
            out = v.text;
            return true;
        case PropType::MarkCollection:
            out = IsZeroGuid(txt) ? std::string() : txt;
            return true;
        case PropType::Color:
        {
            Color c;
            bool empty;
            if(!ToColor(v, c, empty)) return false;
            if(empty && (effect == "Spin" || effect == "Twinkle")) c = Colors::White;    /* their OnDeserialized */
            out = c;
            return true;
        }
        case PropType::Curve:
            out = ToCurve(v);
            return true;
        case PropType::Gradient:
            out = ToGradient(v);
            return true;
        case PropType::GradientList:
        {
            std::vector<ColorGradient> l;
            for(const XNode& k : v.kids) l.push_back(ToGradient(k));
            out = l;
            return true;
        }
        case PropType::ColorList:
        {
            std::vector<Color> l;
            for(const XNode& k : v.kids)
            {
                Color c;
                bool empty;
                if(ToColor(k, c, empty)) l.push_back(c);
            }
            out = l;
            return true;
        }
        case PropType::ObjectList:
        {
            BagList list;
            for(const XNode& k : v.kids)
            {
                BagPtr item = bag.NewItem(d.key);
                ConvertBag(effect, path + ".", k, *item, report);
                FixListItem(path + ".", k, *item);
                list.items.push_back(item);
            }
            out = list;
            return true;
        }
        case PropType::Font:
        {
            FontSpec f;
            if(!d.def.valueless_by_exception() && std::holds_alternative<FontSpec>(d.def)) f = std::get<FontSpec>(d.def);
            /* SerializableFont: FontFamilyName / Size / Style */
            std::string fam = v.Text("FontFamilyName", v.Text("Name"));
            if(!fam.empty()) f.family = fam;
            if(v.Child("Size")) f.size = ToD(v.Text("Size"), f.size);
            std::string style = Lower(v.Text("Style"));
            f.bold   = style.find("bold") != std::string::npos;
            f.italic = style.find("italic") != std::string::npos;
            out = f;
            return true;
        }
        default:
            return false;
    }
}

static void ConvertBag(const std::string& effect, const std::string& prefix, const XNode& data, PropertyBag& bag, SequenceReport& report)
{
    if(!bag.schema) return;
    const bool top = prefix == effect + ".";
    for(const PropDesc& d : bag.schema->props)
    {
        if(d.type == PropType::Info) continue;
        std::string vname = top ? VixenName(effect, d.key) : d.key;
        const XNode* v = data.Child(vname);
        if(!v)
        {
            /* DataContract leaves a member missing from older files at its CLR default */
            if(top && kVixenMembers.count(effect + "." + vname))
            {
                switch(d.type)
                {
                    case PropType::Bool:   bag.Set(d.key, false); break;
                    case PropType::Int:
                    case PropType::Enum:   bag.Set(d.key, 0); break;
                    case PropType::Double: bag.Set(d.key, 0.0); break;
                    default: break;
                }
            }
            continue;
        }
        if(v->nil) continue;
        PropValue val;
        if(ConvertValue(effect, prefix + d.key, d, *v, bag, val, report)) bag.Set(d.key, std::move(val));
    }
}

/* OnDeserialized migrations for members the plugin no longer has */
static void Migrate(const std::string& effect, const XNode& data, PropertyBag& bag)
{
    auto flat = [](double v) { return Curve(std::vector<double>{ 0.0, 100.0 }, std::vector<double>{ v, v }); };
    auto has = [&](const char* k) { return bag.schema && bag.schema->Find(k); };

    if(effect == "PinWheel" && !data.Child("RotationCurve") && has("RotationCurve"))
    {
        std::string rot = data.Text("Rotation", "Forward");
        bag.Set("RotationCurve", flat(rot == "Forward" ? 100.0 : 0.0));
    }
    if((effect == "Bars") && has("SpeedCurve") && !data.Child("SpeedCurve")) bag.Set("SpeedCurve", flat(50));
    if((effect == "Bars") && has("RotationAngle") && !data.Child("RotationAngle")) bag.Set("RotationAngle", flat(50));
    if(effect == "Spiral" && has("SpeedCurve") && !data.Child("SpeedCurve")) bag.Set("SpeedCurve", flat(70));
    if(effect == "Twinkle" && has("MaximumLevel") && bag.D("MaximumLevel") > 1) bag.Set("MaximumLevel", 1.0);
    if((effect == "Fire" || effect == "Wipe") && has("DepthOfEffect") && bag.I("DepthOfEffect") < 0) bag.Set("DepthOfEffect", 0);
}

/*---------------------------------------------------------*\
| System                                                    |
\*---------------------------------------------------------*/
int Controller::UniverseOf(int output, int* dmxChannel) const
{
    for(const Universe& u : universes)
    {
        if(output >= u.start && output < u.start + u.size)
        {
            if(dmxChannel) *dmxChannel = output - u.start + 1;
            return u.number;
        }
    }
    return -1;
}

bool System::Load(const std::string& vixenDir, std::string& error)
{
    dir = vixenDir;
    controllers.clear();
    nodes.clear();
    roots.clear();

    XNode cfgDoc;
    if(!ParseXml(vixenDir + "/SystemData/SystemConfig.xml", cfgDoc, error)) return false;
    const XNode* cfg = FirstElement(cfgDoc);
    if(!cfg)
    {
        error = "SystemConfig.xml is empty";
        return false;
    }

    updateIntervalMs = std::clamp((int)ToD(cfg->Text("DefaultUpdateInterval"), 50), 10, 1000);

    /* controllers and their outputs */
    std::set<std::string> disabled;
    if(const XNode* dd = cfg->Child("DisabledDevices")) for(const XNode& d : dd->kids) disabled.insert(d.Attr("id"));
    std::map<std::string, std::pair<int,int>> outputs;     /* output id -> controller, index */
    std::map<std::string, int> byHardwareInstance;
    if(const XNode* cs = cfg->Child("Controllers"))
    {
        for(const XNode& c : cs->kids)
        {
            Controller ctl;
            ctl.id      = c.Attr("id");
            ctl.name    = c.Attr("name");
            ctl.enabled = !disabled.count(ctl.id);
            int ci = (int)controllers.size();
            if(const XNode* os = c.Child("Outputs"))
            {
                for(const XNode& o : os->kids) outputs[o.Attr("id")] = { ci, ctl.outputs++ };
            }
            byHardwareInstance[c.Attr("hardwareInstanceId")] = ci;
            controllers.push_back(ctl);
        }
    }

    /* universes, from the E1.31 module data */
    XNode storeDoc;
    std::string storeErr;
    if(ParseXml(vixenDir + "/SystemData/ModuleStore.xml", storeDoc, storeErr))
    {
        std::function<void(const XNode&)> scan = [&](const XNode& n)
        {
            if(n.name == "E131ModuleDataModel")
            {
                auto it = byHardwareInstance.find(n.Text("ModuleInstanceId"));
                const XNode* us = n.Child("Universes");
                if(it != byHardwareInstance.end() && us)
                {
                    for(const XNode& u : us->kids)
                    {
                        if(Lower(u.Text("Active", "true")) != "true") continue;
                        Universe uv;
                        uv.number = (int)ToD(u.Text("Universe"));
                        uv.start  = (int)ToD(u.Text("Start"));
                        uv.size   = (int)ToD(u.Text("Size"));
                        controllers[it->second].universes.push_back(uv);
                    }
                }
                return;
            }
            for(const XNode& k : n.kids) scan(k);
        };
        scan(storeDoc);
    }

    /* patching: channel -> filters -> controller outputs */
    std::multimap<std::string, std::string> edges;     /* source -> component */
    if(const XNode* ps = cfg->Child("Patches"))
    {
        for(const XNode& p : ps->kids) edges.emplace(p.Attr("sourceId"), p.Attr("componentId"));
    }
    auto resolve = [&](const std::string& channel, int& ctl, int& pixel)
    {
        ctl = -1;
        pixel = -1;
        int lowest = INT32_MAX;
        std::vector<std::string> todo{ channel };
        std::set<std::string> seen;
        while(!todo.empty())
        {
            std::string cur = todo.back();
            todo.pop_back();
            if(!seen.insert(cur).second) continue;
            auto range = edges.equal_range(cur);
            for(auto it = range.first; it != range.second; ++it)
            {
                auto o = outputs.find(it->second);
                if(o != outputs.end())
                {
                    if(o->second.second < lowest)
                    {
                        lowest = o->second.second;
                        ctl = o->second.first;
                    }
                }
                else
                {
                    todo.push_back(it->second);
                }
            }
        }
        if(ctl >= 0) pixel = lowest / 3;
    };

    /* element tree */
    std::function<void(const XNode&, std::vector<std::string>&)> walk = [&](const XNode& parent, std::vector<std::string>& into)
    {
        for(const XNode& k : parent.kids)
        {
            if(k.name != "Node") continue;
            std::string id = k.Attr("id");
            into.push_back(id);
            if(nodes.count(id)) continue;       /* an element under several groups */
            Node n;
            n.id   = id;
            n.name = k.Attr("name");
            bool hasChildren = false;
            for(const XNode& c : k.kids) if(c.name == "Node") hasChildren = true;
            n.leaf = !hasChildren;
            std::string channel = k.Attr("channelId");
            if(n.leaf && !channel.empty()) resolve(channel, n.controller, n.pixel);
            nodes[id] = n;
            std::vector<std::string> kids;
            walk(k, kids);
            nodes[id].children = kids;
        }
    };
    if(const XNode* ns = cfg->Child("Nodes")) walk(*ns, roots);
    if(nodes.empty())
    {
        error = "No elements found in SystemConfig.xml";
        return false;
    }
    return true;
}

std::vector<std::string> System::SequenceFiles() const
{
    std::vector<std::string> out;
    QDir d(QString::fromStdString(dir) + "/Sequence");
    for(const QFileInfo& fi : d.entryInfoList({ "*.tim" }, QDir::Files, QDir::Name | QDir::IgnoreCase))
    {
        out.push_back(fi.absoluteFilePath().toStdString());
    }
    return out;
}

/*---------------------------------------------------------*\
| Mapping                                                   |
\*---------------------------------------------------------*/
nlohmann::json ControllerMap::ToJson() const
{
    nlohmann::json j = nlohmann::json::object();
    for(const auto& kv : byController) j[kv.first] = { { "device", kv.second.device }, { "firstLed", kv.second.firstLed } };
    return j;
}

void ControllerMap::FromJson(const nlohmann::json& j)
{
    byController.clear();
    if(!j.is_object()) return;
    for(auto it = j.begin(); it != j.end(); ++it)
    {
        ControllerTarget t;
        t.device   = it.value().value("device", std::string());
        t.firstLed = it.value().value("firstLed", 0);
        byController[it.key()] = t;
    }
}

DeviceLeds DeviceLedsFromTree(const ElementTree& tree)
{
    DeviceLeds out;
    for(size_t i = 0; i < tree.leaves.size() && i < tree.patch.size(); i++)
    {
        const NodeId& id = tree.leaves[i];
        size_t z = id.find("/z");
        if(z == std::string::npos) continue;
        std::vector<NodeId>& v = out[id.substr(0, z)];
        unsigned int led = tree.patch[i].led;
        if(v.size() <= led) v.resize(led + 1);
        v[led] = id;
    }
    return out;
}

std::string GroupId(const std::string& vixenId)
{
    return "vx-" + vixenId;
}

bool IsImportedGroup(const std::string& id)
{
    return id.rfind("vx-", 0) == 0;
}

static const char* kLeafContainer = "vx-elements";

GroupReport BuildGroups(const System& sys, const ControllerMap& map, const DeviceLeds& leds,
                        const std::set<std::string>& targetLeaves, DisplayConfig& cfg)
{
    GroupReport rep;
    std::set<std::string> leafGroups = targetLeaves;
    for(const UserGroup& g : cfg.groups)
    {
        if(!IsImportedGroup(g.id) || g.id == kLeafContainer) continue;
        auto n = sys.nodes.find(g.id.substr(3));
        if(n != sys.nodes.end() && n->second.leaf) leafGroups.insert(n->first);
    }
    cfg.groups.erase(std::remove_if(cfg.groups.begin(), cfg.groups.end(),
                                    [](const UserGroup& g) { return IsImportedGroup(g.id); }), cfg.groups.end());

    auto ledOf = [&](const Node& n) -> NodeId
    {
        if(n.controller < 0 || n.controller >= (int)sys.controllers.size()) return NodeId();
        auto t = map.byController.find(sys.controllers[n.controller].id);
        if(t == map.byController.end() || t->second.device.empty()) return NodeId();
        auto d = leds.find(t->second.device);
        if(d == leds.end()) return NodeId();
        int idx = t->second.firstLed + n.pixel;
        if(idx < 0 || idx >= (int)d->second.size()) return NodeId();
        return d->second[idx];
    };

    std::set<std::string> done;
    std::function<void(const std::string&)> add = [&](const std::string& id)
    {
        auto it = sys.nodes.find(id);
        if(it == sys.nodes.end() || it->second.leaf || !done.insert(id).second) return;
        UserGroup g;
        g.id   = GroupId(id);
        g.name = it->second.name;
        for(const std::string& c : it->second.children)
        {
            auto cn = sys.nodes.find(c);
            if(cn == sys.nodes.end()) continue;
            if(cn->second.leaf)
            {
                NodeId led = ledOf(cn->second);
                if(!led.empty()) g.children.push_back(led);
            }
            else
            {
                g.children.push_back(GroupId(c));
            }
        }
        cfg.groups.push_back(g);
        rep.groups++;
        for(const std::string& c : it->second.children) add(c);
    };
    for(const std::string& r : sys.roots) add(r);

    for(const auto& kv : sys.nodes)
    {
        if(!kv.second.leaf) continue;
        if(ledOf(kv.second).empty()) rep.leavesUnmapped++;
        else rep.ledsMapped++;
    }

    if(!leafGroups.empty())
    {
        UserGroup box;
        box.id   = kLeafContainer;
        box.name = "Vixen single elements";
        for(const std::string& id : leafGroups)
        {
            auto it = sys.nodes.find(id);
            if(it == sys.nodes.end()) continue;
            UserGroup g;
            g.id   = GroupId(id);
            g.name = it->second.name;
            NodeId led = ledOf(it->second);
            if(!led.empty()) g.children.push_back(led);
            cfg.groups.push_back(g);
            box.children.push_back(g.id);
        }
        cfg.groups.push_back(box);
    }
    return rep;
}

/*---------------------------------------------------------*\
| Sequences                                                 |
\*---------------------------------------------------------*/
static MixFilter FilterFromType(const std::string& typeId)
{
    static const std::map<std::string, MixFilter> types = {
        { "2d467733-1a64-45ad-bcdc-84bf074747e6", MixFilter::ChromaKey },
        { "93d4169e-5138-403a-b71c-a5a1ab089801", MixFilter::ColorChange },
        { "01d6d526-9586-44bb-82f4-10abacf58b61", MixFilter::HighestValue },
        { "43f48bf5-4088-403f-ad7a-d0ff2114ca31", MixFilter::IntensityOverlay },
        { "7583f7d4-df99-4492-8d10-257c2677ff7b", MixFilter::LumaKey },
        { "ace0f097-7982-4edc-b5dd-8989dce60e1d", MixFilter::Mask },
        { "24878b18-14f8-458e-abaa-3a9c9a34931c", MixFilter::MaskFill },
        { "0c9dfc0b-8e39-4167-8036-79408c6b0b35", MixFilter::MultiplyColor },
        { "1f16d67a-1fff-485c-8e76-27ff7e7d072b", MixFilter::ProportionalMix },
    };
    auto it = types.find(Lower(typeId));
    return it != types.end() ? it->second : MixFilter::HighestValue;
}

static void ReadFilterParams(const XNode& d, MixParams& p)
{
    if(d.Child("LowerLimit")) p.lowerLimit = ToD(d.Text("LowerLimit"));
    if(d.Child("UpperLimit")) p.upperLimit = ToD(d.Text("UpperLimit"));
    if(d.Child("HueTolerance")) p.hueTolerance = ToD(d.Text("HueTolerance"));
    if(d.Child("SaturationTolerance")) p.saturationTolerance = ToD(d.Text("SaturationTolerance"));
    if(d.Child("KeyHue")) p.keyHue = ToD(d.Text("KeyHue"));
    if(d.Child("KeySaturation")) p.keySaturation = ToD(d.Text("KeySaturation"));
    if(d.Child("ExcludeZeroValues")) p.excludeZeroValues = Lower(d.Text("ExcludeZeroValues")) == "true";
    if(d.Child("RequiresMixingPartner")) p.requiresMixingPartner = Lower(d.Text("RequiresMixingPartner")) == "true";
    if(const XNode* k = d.Child("KeyColor"))
    {
        bool empty;
        ToColor(*k, p.keyColor, empty);
    }
}

static MarkCollectionType MarkType(const std::string& s)
{
    if(s == "Phoneme") return MarkCollectionType::Phoneme;
    if(s == "Word")    return MarkCollectionType::Word;
    if(s == "Phrase")  return MarkCollectionType::Phrase;
    return MarkCollectionType::Generic;
}

SequencePtr ImportSequence(const std::string& timPath, const System& sys, SequenceReport& report, std::string& error)
{
    XNode doc;
    if(!ParseXml(timPath, doc, error)) return nullptr;
    const XNode* root = FirstElement(doc);
    if(!root)
    {
        error = timPath + ": empty file";
        return nullptr;
    }

    auto seq = std::make_shared<Sequence>();
    seq->name     = QFileInfo(QString::fromStdString(timPath)).completeBaseName().toStdString();
    seq->lengthMs = std::max(1000.0, DurationMs(root->Text("Length")));
    seq->frameMs  = sys.updateIntervalMs;

    /* data models by instance id */
    std::map<std::string, const XNode*> models;
    if(const XNode* dm = root->Child("_dataModels"))
    {
        for(const XNode& m : dm->kids) models[m.Text("ModuleInstanceId")] = &m;
    }

    /* audio */
    for(const auto& kv : models)
    {
        if(kv.second->type != "AudioData") continue;
        std::string path = kv.second->Text("FilePath");
        if(!path.empty() && !QFileInfo::exists(QString::fromStdString(path)))
        {
            QString alt = QString::fromStdString(sys.dir) + "/Media/" + QFileInfo(QString::fromStdString(path)).fileName();
            if(QFileInfo::exists(alt)) path = alt.toStdString();
            else report.warnings.push_back("Audio not found: " + path);
        }
        seq->audioPath = path;
        break;
    }

    /* layers: the default layer stays first (bottom), the rest by level */
    std::map<std::string, std::string> layerIds;        /* vixen id -> plugin id */
    std::map<std::string, std::string> effectLayer;     /* effect id -> vixen layer id */
    if(const XNode* sl = root->Child("SequenceLayers"))
    {
        std::vector<std::pair<double, Layer>> extra;
        if(const XNode* ls = sl->Child("Layers"))
        {
            for(const XNode& l : ls->kids)
            {
                std::string vid = l.Text("Id");
                if(l.type == "DefaultLayer" || l.Text("Type") == "Default")
                {
                    layerIds[vid] = seq->layers[0].id;
                    continue;
                }
                Layer layer;
                layer.id   = vid;
                layer.name = l.Text("LayerName", "Layer");
                layerIds[vid] = vid;
                extra.push_back({ ToD(l.Text("LayerLevel")), layer });
            }
        }
        std::stable_sort(extra.begin(), extra.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for(auto& e : extra) seq->layers.push_back(e.second);
        if(const XNode* em = sl->Child("_effectLayerMap"))
        {
            for(const XNode& kv : em->kids) effectLayer[kv.Text("Key")] = kv.Text("Value");
        }
    }
    {
        std::map<std::string, const XNode*> filterData;
        if(const XNode* fd = root->Child("_layerMixingFilterDataModels"))
        {
            for(const XNode& m : fd->kids) filterData[m.Text("ModuleInstanceId")] = &m;
        }
        if(const XNode* fs = root->Child("_layerMixingFilterSurrogates"))
        {
            for(const XNode& s : fs->kids)
            {
                auto li = layerIds.find(s.Text("LayerReferenceId"));
                if(li == layerIds.end()) continue;
                for(Layer& l : seq->layers)
                {
                    if(l.id != li->second || l.isDefault) continue;
                    l.filter = FilterFromType(s.Text("TypeId"));
                    auto d = filterData.find(s.Text("InstanceId"));
                    if(d != filterData.end()) ReadFilterParams(*d->second, l.params);
                }
            }
        }
    }

    /* marks */
    if(const XNode* mcs = root->Child("LabeledMarkCollections"))
    {
        for(const XNode& m : mcs->kids)
        {
            MarkCollection mc;
            mc.id          = m.Text("Id", NewId());
            mc.name        = m.Text("Name", "Marks");
            mc.type        = MarkType(m.Text("CollectionType"));
            mc.level       = (int)ToD(m.Text("Level"), 1);
            mc.showGrid    = Lower(m.Text("ShowGridLines", "true")) == "true";
            mc.showMarkBar = Lower(m.Text("ShowMarkBar", "false")) == "true";
            if(const XNode* dec = m.Child("Decorator"))
            {
                if(const XNode* c = dec->Child("Color"))
                {
                    bool empty;
                    ToColor(*c, mc.color, empty);
                }
                mc.lineWidth = Lower(dec->Text("IsBold")) == "true" ? 2 : 1;
            }
            if(const XNode* ms = m.Child("Marks"))
            {
                for(const XNode& k : ms->kids)
                {
                    Mark mk;
                    mk.startMs    = DurationMs(k.Text("StartTime"));
                    mk.durationMs = DurationMs(k.Text("Duration"));
                    mk.text       = k.Text("Text");
                    mc.marks.push_back(mk);
                }
            }
            mc.Sort();
            seq->markCollections.push_back(mc);
        }
    }

    /* effects */
    if(const XNode* es = root->Child("_effectNodeSurrogates"))
    {
        for(const XNode& e : es->kids)
        {
            std::string iid = e.Text("InstanceId");
            auto m = models.find(iid);
            if(m == models.end())
            {
                report.warnings.push_back("Effect " + iid + " has no data");
                continue;
            }
            std::string type = m->second->type;
            if(type.size() > 4 && type.compare(type.size() - 4, 4, "Data") == 0) type.resize(type.size() - 4);

            std::vector<std::string> targets;
            if(const XNode* tn = e.Child("TargetNodes"))
            {
                for(const XNode& t : tn->kids) targets.push_back(t.Text("NodeId"));
            }
            bool known = EffectRegistry::Find(type) != nullptr;
            int made = 0;
            for(size_t ti = 0; ti < targets.size(); ti++)
            {
                auto node = sys.nodes.find(targets[ti]);
                if(node == sys.nodes.end()) continue;
                if(node->second.leaf) report.targetLeaves.insert(node->first);

                auto inst = std::make_shared<EffectInstance>();
                inst->id         = ti == 0 ? iid : NewId();
                inst->typeId     = type;
                inst->startMs    = DurationMs(e.Text("StartTime"));
                inst->durationMs = std::max(1.0, DurationMs(e.Text("TimeSpan")));
                inst->target     = GroupId(node->first);
                auto lm = effectLayer.find(iid);
                auto li = lm != effectLayer.end() ? layerIds.find(lm->second) : layerIds.end();
                inst->layerId    = li != layerIds.end() ? li->second : seq->layers[0].id;
                inst->props      = EffectRegistry::NewProps(type);
                if(known)
                {
                    ConvertBag(type, type + ".", *m->second, inst->props, report);
                    Migrate(type, *m->second, inst->props);
                }
                seq->effects.push_back(inst);
                made++;
            }
            if(made == 0)
            {
                report.noTarget++;
                continue;
            }
            report.effects += made;
            if(!known)
            {
                report.unknownType += made;
                report.unknownTypes.insert(type);
            }
        }
    }
    seq->SortEffects();
    seq->modified = true;
    return seq;
}

/*---------------------------------------------------------*\
| Universe maps and matching                                |
\*---------------------------------------------------------*/
std::map<int, std::vector<UniverseMember>> LoadUniverseMap(const std::string& path)
{
    std::map<int, std::vector<UniverseMember>> out;
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if(!in) return out;
    nlohmann::json j;
    try
    {
        in >> j;
    }
    catch(...)
    {
        return out;
    }
    if(!j.contains("universes") || !j["universes"].is_array()) return out;
    for(const auto& u : j["universes"])
    {
        int num = u.value("universe", 0);
        if(!u.contains("members")) continue;
        for(const auto& m : u["members"])
        {
            UniverseMember um;
            um.name         = m.value("controller_name", std::string());
            um.location     = m.value("controller_location", std::string());
            um.numLeds      = m.value("num_leds", 0);
            um.startChannel = std::max(1, m.value("start_channel", 1));
            um.startLed     = m.value("start_led", 0);
            out[num].push_back(um);
        }
    }
    return out;
}

ControllerTarget AutoMatch(const Controller& c, const std::vector<DeviceInfo>& devices,
                           const std::map<int, std::vector<UniverseMember>>& universeMap)
{
    ControllerTarget t;

    /* a device named like the controller */
    /* exact first; containment only for names long enough not to match by accident ("Mic", "RAM") */
    std::string cn = Norm(c.name);
    for(int pass = 0; pass < 2 && !cn.empty(); pass++)
    {
        for(const DeviceInfo& d : devices)
        {
            std::string dn = Norm(d.name);
            bool hit = pass == 0 ? dn == cn
                                 : cn.size() >= 6 && dn.size() >= 6 && (dn.find(cn) != std::string::npos || cn.find(dn) != std::string::npos);
            if(hit)
            {
                t.device = d.key;
                return t;
            }
        }
    }

    /* the universe map's device for the controller's first universe */
    if(!c.enabled || c.universes.empty()) return t;
    const Universe& u = c.universes.front();
    auto um = universeMap.find(u.number);
    if(um == universeMap.end()) return t;
    for(const UniverseMember& m : um->second)
    {
        const DeviceInfo* found = nullptr;
        for(const DeviceInfo& d : devices)
        {
            if(d.name == m.name && d.location == m.location) { found = &d; break; }
        }
        if(!found)
        {
            for(const DeviceInfo& d : devices) if(d.name == m.name) { found = &d; break; }
        }
        if(!found) continue;
        /* pixel p is DMX channel 3p + 1 (u.start = 0); LED = startLed + (dmx - startChannel) / 3 */
        t.device   = found->key;
        t.firstLed = m.startLed - (m.startChannel - 1) / 3 - u.start / 3;
        return t;
    }
    return t;
}

}
}
