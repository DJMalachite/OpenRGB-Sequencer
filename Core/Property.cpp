#include "Property.h"

namespace Seq
{

bool BagList::operator==(const BagList& o) const
{
    if(items.size() != o.items.size()) return false;
    for(size_t i = 0; i < items.size(); i++)
    {
        if(!items[i] || !o.items[i]) return false;
        if(items[i]->ToJson() != o.items[i]->ToJson()) return false;
    }
    return true;
}

/*---------------------------------------------------------*\
| Schema builders                                           |
\*---------------------------------------------------------*/
PropDesc& PropertySchema::Add(PropDesc d)
{
    props.push_back(std::move(d));
    return props.back();
}

const PropDesc* PropertySchema::Find(const std::string& key) const
{
    for(const PropDesc& d : props)
    {
        if(d.key == key) return &d;
    }
    return nullptr;
}

static PropDesc Base(const std::string& key, const std::string& name, const std::string& cat, PropType t)
{
    PropDesc d;
    d.key = key;
    d.name = name;
    d.category = cat;
    d.type = t;
    return d;
}

PropDesc& PropertySchema::Bool(const std::string& key, const std::string& name, const std::string& cat, bool def)
{
    PropDesc d = Base(key, name, cat, PropType::Bool);
    d.def = def;
    return Add(d);
}

PropDesc& PropertySchema::Int(const std::string& key, const std::string& name, const std::string& cat, int def, int mn, int mx)
{
    PropDesc d = Base(key, name, cat, PropType::Int);
    d.def = def; d.min = mn; d.max = mx;
    return Add(d);
}

PropDesc& PropertySchema::Double(const std::string& key, const std::string& name, const std::string& cat, double def, double mn, double mx, int decimals)
{
    PropDesc d = Base(key, name, cat, PropType::Double);
    d.def = def; d.min = mn; d.max = mx; d.decimals = decimals;
    return Add(d);
}

PropDesc& PropertySchema::Enum(const std::string& key, const std::string& name, const std::string& cat, int def, std::vector<std::string> names)
{
    PropDesc d = Base(key, name, cat, PropType::Enum);
    d.def = def; d.enumNames = std::move(names);
    return Add(d);
}

PropDesc& PropertySchema::String(const std::string& key, const std::string& name, const std::string& cat, const std::string& def)
{
    PropDesc d = Base(key, name, cat, PropType::String);
    d.def = def;
    return Add(d);
}

PropDesc& PropertySchema::Text(const std::string& key, const std::string& name, const std::string& cat, const std::string& def)
{
    PropDesc d = Base(key, name, cat, PropType::Text);
    d.def = def;
    return Add(d);
}

PropDesc& PropertySchema::File(const std::string& key, const std::string& name, const std::string& cat, const std::string& filter)
{
    PropDesc d = Base(key, name, cat, PropType::File);
    d.def = std::string();
    d.fileFilter = filter;
    return Add(d);
}

PropDesc& PropertySchema::ColorP(const std::string& key, const std::string& name, const std::string& cat, const Color& def)
{
    PropDesc d = Base(key, name, cat, PropType::Color);
    d.def = def;
    return Add(d);
}

PropDesc& PropertySchema::CurveP(const std::string& key, const std::string& name, const std::string& cat, const Curve& def)
{
    PropDesc d = Base(key, name, cat, PropType::Curve);
    d.def = def;
    return Add(d);
}

PropDesc& PropertySchema::Gradient(const std::string& key, const std::string& name, const std::string& cat, const ColorGradient& def)
{
    PropDesc d = Base(key, name, cat, PropType::Gradient);
    d.def = def;
    return Add(d);
}

PropDesc& PropertySchema::GradientList(const std::string& key, const std::string& name, const std::string& cat, const std::vector<ColorGradient>& def)
{
    PropDesc d = Base(key, name, cat, PropType::GradientList);
    d.def = def;
    return Add(d);
}

PropDesc& PropertySchema::ColorList(const std::string& key, const std::string& name, const std::string& cat, const std::vector<Color>& def)
{
    PropDesc d = Base(key, name, cat, PropType::ColorList);
    d.def = def;
    return Add(d);
}

PropDesc& PropertySchema::Font(const std::string& key, const std::string& name, const std::string& cat, const FontSpec& def)
{
    PropDesc d = Base(key, name, cat, PropType::Font);
    d.def = def;
    return Add(d);
}

PropDesc& PropertySchema::MarkCollection(const std::string& key, const std::string& name, const std::string& cat)
{
    PropDesc d = Base(key, name, cat, PropType::MarkCollection);
    d.def = std::string();
    return Add(d);
}

PropDesc& PropertySchema::ObjectList(const std::string& key, const std::string& name, const std::string& cat, const std::string& itemName, std::function<void(PropertySchema&)> sub)
{
    PropDesc d = Base(key, name, cat, PropType::ObjectList);
    d.def = BagList();
    d.itemName = itemName;
    d.subSchema = std::move(sub);
    return Add(d);
}

PropDesc& PropertySchema::Info(const std::string& key, const std::string& name, const std::string& cat, std::function<std::string(const PropertyBag&)> getter)
{
    PropDesc d = Base(key, name, cat, PropType::Info);
    d.def = std::string();
    d.info = std::move(getter);
    return Add(d);
}

PropDesc& PropertySchema::Choice(const std::string& key, const std::string& name, const std::string& cat, const std::string& source, const std::string& def)
{
    PropDesc d = Base(key, name, cat, PropType::Choice);
    d.def = def;
    d.choiceSource = source;
    return Add(d);
}

/*---------------------------------------------------------*\
| Bag                                                       |
\*---------------------------------------------------------*/
PropertyBag::PropertyBag(std::shared_ptr<PropertySchema> s) : schema(std::move(s))
{
    ResetToDefaults();
}

void PropertyBag::ResetToDefaults()
{
    values.clear();
    if(!schema) return;
    for(const PropDesc& d : schema->props)
    {
        values[d.key] = d.def;
    }
}

BagPtr PropertyBag::NewItem(const std::string& listKey) const
{
    const PropDesc* d = schema ? schema->Find(listKey) : nullptr;
    auto sub = std::make_shared<PropertySchema>();
    if(d && d->subSchema) d->subSchema(*sub);
    return std::make_shared<PropertyBag>(sub);
}

const PropValue& PropertyBag::Get(const std::string& key) const
{
    static const PropValue empty = 0;
    auto it = values.find(key);
    if(it != values.end()) return it->second;
    return empty;
}

void PropertyBag::Set(const std::string& key, PropValue v)
{
    values[key] = std::move(v);
}

bool PropertyBag::IsVisible(const PropDesc& d) const
{
    return !d.visible || d.visible(*this);
}

template<typename T>
static const T& GetOr(const PropertyBag& bag, const std::string& k)
{
    static const T fallback{};
    const PropValue& v = bag.Get(k);
    if(const T* p = std::get_if<T>(&v)) return *p;
    return fallback;
}

bool PropertyBag::B(const std::string& k) const
{
    const PropValue& v = Get(k);
    if(const bool* p = std::get_if<bool>(&v)) return *p;
    if(const int* p = std::get_if<int>(&v)) return *p != 0;
    return false;
}

int PropertyBag::I(const std::string& k) const
{
    const PropValue& v = Get(k);
    if(const int* p = std::get_if<int>(&v)) return *p;
    if(const double* p = std::get_if<double>(&v)) return (int)*p;
    if(const bool* p = std::get_if<bool>(&v)) return *p ? 1 : 0;
    return 0;
}

double PropertyBag::D(const std::string& k) const
{
    const PropValue& v = Get(k);
    if(const double* p = std::get_if<double>(&v)) return *p;
    if(const int* p = std::get_if<int>(&v)) return *p;
    return 0.0;
}

const std::string& PropertyBag::S(const std::string& k) const                  { return GetOr<std::string>(*this, k); }
Color PropertyBag::C(const std::string& k) const                               { return GetOr<Color>(*this, k); }
const Curve& PropertyBag::Cv(const std::string& k) const                       { return GetOr<Curve>(*this, k); }
const ColorGradient& PropertyBag::G(const std::string& k) const                { return GetOr<ColorGradient>(*this, k); }
const std::vector<ColorGradient>& PropertyBag::GL(const std::string& k) const  { return GetOr<std::vector<ColorGradient>>(*this, k); }
const std::vector<Color>& PropertyBag::CL(const std::string& k) const          { return GetOr<std::vector<Color>>(*this, k); }
const FontSpec& PropertyBag::F(const std::string& k) const                     { return GetOr<FontSpec>(*this, k); }
const BagList& PropertyBag::L(const std::string& k) const                      { return GetOr<BagList>(*this, k); }

/*---------------------------------------------------------*\
| JSON                                                      |
\*---------------------------------------------------------*/
nlohmann::json PropValueToJson(const PropDesc& d, const PropValue& v)
{
    switch(d.type)
    {
        case PropType::Bool:    return std::holds_alternative<bool>(v) ? std::get<bool>(v) : false;
        case PropType::Int:     return std::holds_alternative<int>(v) ? std::get<int>(v) : 0;
        case PropType::Double:  return std::holds_alternative<double>(v) ? std::get<double>(v) : 0.0;
        case PropType::Enum:
        {
            int idx = std::holds_alternative<int>(v) ? std::get<int>(v) : 0;
            if(idx >= 0 && idx < (int)d.enumNames.size()) return d.enumNames[idx];
            return idx;
        }
        case PropType::String:
        case PropType::Text:
        case PropType::File:
        case PropType::MarkCollection:
        case PropType::Choice:
            return std::holds_alternative<std::string>(v) ? std::get<std::string>(v) : std::string();
        case PropType::Color:
            return std::holds_alternative<Color>(v) ? std::get<Color>(v).ToHex() : std::string("#FFFFFFFF");
        case PropType::Curve:
            return std::holds_alternative<Curve>(v) ? std::get<Curve>(v).ToJson() : Curve().ToJson();
        case PropType::Gradient:
            return std::holds_alternative<ColorGradient>(v) ? std::get<ColorGradient>(v).ToJson() : ColorGradient().ToJson();
        case PropType::GradientList:
        {
            nlohmann::json a = nlohmann::json::array();
            if(auto p = std::get_if<std::vector<ColorGradient>>(&v)) for(const auto& g : *p) a.push_back(g.ToJson());
            return a;
        }
        case PropType::ColorList:
        {
            nlohmann::json a = nlohmann::json::array();
            if(auto p = std::get_if<std::vector<Color>>(&v)) for(const auto& c : *p) a.push_back(c.ToHex());
            return a;
        }
        case PropType::Font:
        {
            FontSpec f = std::holds_alternative<FontSpec>(v) ? std::get<FontSpec>(v) : FontSpec();
            return {{"family", f.family}, {"size", f.size}, {"bold", f.bold}, {"italic", f.italic}};
        }
        case PropType::ObjectList:
        {
            nlohmann::json a = nlohmann::json::array();
            if(auto p = std::get_if<BagList>(&v)) for(const auto& b : p->items) if(b) a.push_back(b->ToJson());
            return a;
        }
        case PropType::Info:
            return nullptr;
    }
    return nullptr;
}

PropValue PropValueFromJson(const PropDesc& d, const nlohmann::json& j)
{
    try
    {
        switch(d.type)
        {
            case PropType::Bool:    return j.is_boolean() ? j.get<bool>() : (j.is_number() ? j.get<int>() != 0 : std::get<bool>(d.def));
            case PropType::Int:     return j.is_number() ? (int)j.get<double>() : d.def;
            case PropType::Double:  return j.is_number() ? j.get<double>() : d.def;
            case PropType::Enum:
            {
                if(j.is_string())
                {
                    std::string s = j.get<std::string>();
                    for(size_t i = 0; i < d.enumNames.size(); i++)
                    {
                        if(d.enumNames[i] == s) return (int)i;
                    }
                    return d.def;
                }
                if(j.is_number()) return j.get<int>();
                return d.def;
            }
            case PropType::String:
            case PropType::Text:
            case PropType::File:
            case PropType::MarkCollection:
            case PropType::Choice:
                return j.is_string() ? j.get<std::string>() : std::string();
            case PropType::Color:
                return j.is_string() ? Color::FromHex(j.get<std::string>()) : d.def;
            case PropType::Curve:
                return Curve::FromJson(j);
            case PropType::Gradient:
                return ColorGradient::FromJson(j);
            case PropType::GradientList:
            {
                std::vector<ColorGradient> out;
                if(j.is_array()) for(const auto& e : j) out.push_back(ColorGradient::FromJson(e));
                return out;
            }
            case PropType::ColorList:
            {
                std::vector<Color> out;
                if(j.is_array()) for(const auto& e : j) if(e.is_string()) out.push_back(Color::FromHex(e.get<std::string>()));
                return out;
            }
            case PropType::Font:
            {
                FontSpec f;
                f.family = j.value("family", f.family);
                f.size   = j.value("size", f.size);
                f.bold   = j.value("bold", f.bold);
                f.italic = j.value("italic", f.italic);
                return f;
            }
            case PropType::ObjectList:
            {
                BagList list;
                if(j.is_array())
                {
                    for(const auto& e : j)
                    {
                        auto sub = std::make_shared<PropertySchema>();
                        if(d.subSchema) d.subSchema(*sub);
                        auto bag = std::make_shared<PropertyBag>(sub);
                        bag->FromJson(e);
                        list.items.push_back(bag);
                    }
                }
                return list;
            }
            case PropType::Info:
                return std::string();
        }
    }
    catch(...)
    {
    }
    return d.def;
}

nlohmann::json PropertyBag::ToJson() const
{
    nlohmann::json j = nlohmann::json::object();
    if(!schema) return j;
    for(const PropDesc& d : schema->props)
    {
        if(d.type == PropType::Info) continue;
        auto it = values.find(d.key);
        j[d.key] = PropValueToJson(d, it != values.end() ? it->second : d.def);
    }
    return j;
}

void PropertyBag::FromJson(const nlohmann::json& j)
{
    ResetToDefaults();
    if(!schema || !j.is_object()) return;
    for(const PropDesc& d : schema->props)
    {
        if(j.contains(d.key)) values[d.key] = PropValueFromJson(d, j[d.key]);
    }
}

int EditContext::targetDepth = -1;

PropertyBag PropertyBag::Clone() const
{
    PropertyBag b(schema);
    b.FromJson(ToJson());
    return b;
}

}
