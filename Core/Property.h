/*---------------------------------------------------------*\
| Property.h                                                |
|                                                           |
|   Typed, self-describing effect properties. Plays the     |
|   role of Vixen's attributed C# properties: the editor    |
|   builds its form from the descriptors, and the values    |
|   serialise to JSON generically.                          |
\*---------------------------------------------------------*/

#pragma once

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <variant>
#include <vector>
#include <nlohmann/json.hpp>
#include "ColorGradient.h"
#include "Curve.h"
#include "SeqColor.h"

namespace Seq
{

struct FontSpec
{
    std::string family = "Arial";
    double      size   = 12.0;     /* points */
    bool        bold   = false;
    bool        italic = false;

    bool operator==(const FontSpec& o) const
    {
        return family == o.family && size == o.size && bold == o.bold && italic == o.italic;
    }
};

class PropertyBag;
using BagPtr  = std::shared_ptr<PropertyBag>;

struct BagList
{
    std::vector<BagPtr> items;
    bool operator==(const BagList& o) const;
};

using PropValue = std::variant<
    bool,
    int,
    double,
    std::string,
    Color,
    Curve,
    ColorGradient,
    std::vector<ColorGradient>,
    std::vector<Color>,
    FontSpec,
    BagList
>;

enum class PropType
{
    Bool,
    Int,
    Double,
    Enum,
    String,
    Text,           /* multi-line string                   */
    File,           /* path; filter in fileFilter           */
    Color,
    Curve,
    Gradient,
    GradientList,
    ColorList,
    Font,
    MarkCollection, /* string: mark collection id           */
    ObjectList,     /* list of sub property bags            */
    Info,           /* read-only text from a getter         */
    Choice          /* string chosen from a list supplied at edit time (choiceSource) */
};

class PropertySchema;

struct PropDesc
{
    std::string                         key;
    std::string                         name;
    std::string                         category;
    std::string                         description;
    PropType                            type      = PropType::Int;
    PropValue                           def;
    double                              min       = 0;
    double                              max       = 100;
    int                                 decimals  = 0;
    std::vector<std::string>            enumNames;
    std::string                         fileFilter;
    std::function<bool(const PropertyBag&)>       visible;
    std::function<std::string(const PropertyBag&)> info;
    std::function<void(PropertySchema&)>          subSchema;   /* ObjectList item schema */
    std::string                         itemName;              /* ObjectList item label  */
    std::string                         choiceSource;          /* Choice: list provider key */
    /* Runs after the user edits this property (Vixen's property setters that  */
    /* adjust other properties, e.g. Bars resetting Speed on a type change).    */
    /* Not run when loading files or presets, as in Vixen's deserialisation.   */
    std::function<void(PropertyBag& bag, const PropValue& oldValue)> onChanged;
    bool                                curveIsSpeed = false;   /* hint for editor      */
};

/*---------------------------------------------------------*\
| What the effect editor is showing, for visibility rules   |
| that depend on the target (Vixen's UpdateTargeting-       |
| Attributes). GUI thread only. Depth counts a leaf as 1,   |
| as Vixen's DetermineDepth does; -1 when unknown.          |
\*---------------------------------------------------------*/
struct EditContext
{
    static int  targetDepth;
    /* Vixen: TargetNodes.Length > 1 || depth > 2 (one target here) */
    static bool DeepTarget() { return targetDepth < 0 || targetDepth > 2; }
};

class PropertySchema
{
public:
    std::deque<PropDesc>    props;      /* deque: PropDesc& stays valid as properties are added */

    PropDesc&   Add(PropDesc d);
    const PropDesc* Find(const std::string& key) const;

    /*-----------------------------------------------------*\
    | Builder helpers                                       |
    \*-----------------------------------------------------*/
    PropDesc&   Bool(const std::string& key, const std::string& name, const std::string& cat, bool def);
    PropDesc&   Int(const std::string& key, const std::string& name, const std::string& cat, int def, int mn, int mx);
    PropDesc&   Double(const std::string& key, const std::string& name, const std::string& cat, double def, double mn, double mx, int decimals = 2);
    PropDesc&   Enum(const std::string& key, const std::string& name, const std::string& cat, int def, std::vector<std::string> names);
    PropDesc&   String(const std::string& key, const std::string& name, const std::string& cat, const std::string& def);
    PropDesc&   Text(const std::string& key, const std::string& name, const std::string& cat, const std::string& def);
    PropDesc&   File(const std::string& key, const std::string& name, const std::string& cat, const std::string& filter);
    PropDesc&   ColorP(const std::string& key, const std::string& name, const std::string& cat, const Color& def);
    PropDesc&   CurveP(const std::string& key, const std::string& name, const std::string& cat, const Curve& def);
    PropDesc&   Gradient(const std::string& key, const std::string& name, const std::string& cat, const ColorGradient& def);
    PropDesc&   GradientList(const std::string& key, const std::string& name, const std::string& cat, const std::vector<ColorGradient>& def);
    PropDesc&   ColorList(const std::string& key, const std::string& name, const std::string& cat, const std::vector<Color>& def);
    PropDesc&   Font(const std::string& key, const std::string& name, const std::string& cat, const FontSpec& def);
    PropDesc&   MarkCollection(const std::string& key, const std::string& name, const std::string& cat);
    PropDesc&   ObjectList(const std::string& key, const std::string& name, const std::string& cat, const std::string& itemName, std::function<void(PropertySchema&)> sub);
    PropDesc&   Info(const std::string& key, const std::string& name, const std::string& cat, std::function<std::string(const PropertyBag&)> getter);
    PropDesc&   Choice(const std::string& key, const std::string& name, const std::string& cat, const std::string& source, const std::string& def = std::string());
};

class PropertyBag
{
public:
    PropertyBag() = default;
    explicit PropertyBag(std::shared_ptr<PropertySchema> schema);

    std::shared_ptr<PropertySchema> schema;
    std::map<std::string, PropValue> values;

    void        ResetToDefaults();
    BagPtr      NewItem(const std::string& listKey) const;  /* default ObjectList item */

    bool        Has(const std::string& key) const { return values.count(key) != 0; }
    const PropValue& Get(const std::string& key) const;
    void        Set(const std::string& key, PropValue v);
    bool        IsVisible(const PropDesc& d) const;

    /*-----------------------------------------------------*\
    | Typed accessors                                       |
    \*-----------------------------------------------------*/
    bool                        B(const std::string& k) const;
    int                         I(const std::string& k) const;
    double                      D(const std::string& k) const;
    const std::string&          S(const std::string& k) const;
    Color                       C(const std::string& k) const;
    const Curve&                Cv(const std::string& k) const;
    const ColorGradient&        G(const std::string& k) const;
    const std::vector<ColorGradient>& GL(const std::string& k) const;
    const std::vector<Color>&   CL(const std::string& k) const;
    const FontSpec&             F(const std::string& k) const;
    const BagList&              L(const std::string& k) const;

    nlohmann::json  ToJson() const;
    void            FromJson(const nlohmann::json& j);

    PropertyBag     Clone() const;
};

nlohmann::json  PropValueToJson(const PropDesc& d, const PropValue& v);
PropValue       PropValueFromJson(const PropDesc& d, const nlohmann::json& j);

}
