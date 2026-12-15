/*---------------------------------------------------------*\
| Curve.h                                                   |
|                                                           |
|   Port of VixenModules.App.Curves.Curve: a piecewise      |
|   linear function over x = 0..100 returning 0..100.       |
\*---------------------------------------------------------*/

#pragma once

#include <string>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>

namespace Seq
{

struct CurvePoint
{
    double x;
    double y;
};

class Curve
{
public:
    enum class Type { RampUp, RampDown, Flat100 };

    Curve();                                    /* RampUp, as Vixen's default ctor */
    explicit Curve(Type type);
    explicit Curve(double flatValue);
    Curve(std::initializer_list<CurvePoint> pts);
    Curve(const std::vector<double>& xs, const std::vector<double>& ys);

    double  GetValue(double x) const;
    int     GetIntValue(double x) const;

    const std::vector<CurvePoint>& Points() const { return points; }
    void    SetPoints(std::vector<CurvePoint> pts);

    /*-----------------------------------------------------*\
    | Library linkage (named curve presets)                 |
    \*-----------------------------------------------------*/
    std::string LibraryReferenceName;

    bool operator==(const Curve& o) const;
    bool operator!=(const Curve& o) const { return !(*this == o); }

    nlohmann::json      ToJson() const;
    static Curve        FromJson(const nlohmann::json& j);

    /* True when the curve is a horizontal line */
    bool    IsFlat() const;

private:
    std::vector<CurvePoint> points;
    void    Sort();
};

}
