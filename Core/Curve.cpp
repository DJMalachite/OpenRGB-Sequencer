/*---------------------------------------------------------*\
| Curve.cpp                                                 |
|                                                           |
|   Curve maths, ported from Vixen 3                        |
|   VixenModules.App.Curves (Copyright Vixen Team,          |
|   BSD-style licence; see THIRD_PARTY_NOTICES.md).         |
\*---------------------------------------------------------*/

#include "Curve.h"
#include <algorithm>
#include <cmath>

namespace Seq
{

Curve::Curve() : Curve(Type::RampUp) {}

Curve::Curve(Type type)
{
    switch(type)
    {
        case Type::RampUp:   points = {{0, 0}, {100, 100}};     break;
        case Type::RampDown: points = {{0, 100}, {100, 0}};     break;
        case Type::Flat100:  points = {{0, 100}, {100, 100}};   break;
    }
}

Curve::Curve(double flatValue)
{
    points = {{0, flatValue}, {100, flatValue}};
}

Curve::Curve(std::initializer_list<CurvePoint> pts) : points(pts)
{
    Sort();
}

Curve::Curve(const std::vector<double>& xs, const std::vector<double>& ys)
{
    for(size_t i = 0; i < xs.size() && i < ys.size(); i++)
    {
        points.push_back({xs[i], ys[i]});
    }
    Sort();
}

void Curve::SetPoints(std::vector<CurvePoint> pts)
{
    points = std::move(pts);
    Sort();
}

void Curve::Sort()
{
    std::stable_sort(points.begin(), points.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
}

/*---------------------------------------------------------*\
| ZedGraph PointPairList.InterpolateX semantics: linear     |
| between the bracketing points; outside the range the      |
| first/last segment is extrapolated.                       |
\*---------------------------------------------------------*/
double Curve::GetValue(double x) const
{
    if(x > 100.0) x = 100.0;
    if(x < 0.0)   x = 0.0;

    double result;

    if(points.empty())
    {
        result = NAN;
    }
    else if(points.size() == 1)
    {
        result = points[0].y;
    }
    else
    {
        size_t lo = 0;
        size_t hi = points.size() - 1;

        if(x <= points.front().x)
        {
            lo = 0; hi = 1;
        }
        else if(x >= points.back().x)
        {
            lo = points.size() - 2; hi = points.size() - 1;
        }
        else
        {
            for(size_t i = 1; i < points.size(); i++)
            {
                if(points[i].x >= x)
                {
                    lo = i - 1;
                    hi = i;
                    break;
                }
            }
        }

        double dx = points[hi].x - points[lo].x;
        if(dx == 0)
        {
            result = points[hi].y;
        }
        else
        {
            result = points[lo].y + (x - points[lo].x) * (points[hi].y - points[lo].y) / dx;
        }
    }

    if(std::isnan(result)) return 100.0;
    if(result > 100.0) result = 100.0;
    if(result < 0.0)   result = 0.0;
    return result;
}

int Curve::GetIntValue(double x) const
{
    return (int)std::lround(GetValue(x));
}

bool Curve::IsFlat() const
{
    for(const CurvePoint& p : points)
    {
        if(p.y != points.front().y) return false;
    }
    return true;
}

bool Curve::operator==(const Curve& o) const
{
    if(points.size() != o.points.size()) return false;
    for(size_t i = 0; i < points.size(); i++)
    {
        if(points[i].x != o.points[i].x || points[i].y != o.points[i].y) return false;
    }
    return LibraryReferenceName == o.LibraryReferenceName;
}

nlohmann::json Curve::ToJson() const
{
    nlohmann::json j;
    nlohmann::json pts = nlohmann::json::array();
    for(const CurvePoint& p : points)
    {
        pts.push_back({p.x, p.y});
    }
    j["points"] = pts;
    if(!LibraryReferenceName.empty()) j["library"] = LibraryReferenceName;
    return j;
}

Curve Curve::FromJson(const nlohmann::json& j)
{
    Curve c;
    std::vector<CurvePoint> pts;
    if(j.contains("points") && j["points"].is_array())
    {
        for(const auto& p : j["points"])
        {
            if(p.is_array() && p.size() >= 2)
            {
                pts.push_back({p[0].get<double>(), p[1].get<double>()});
            }
        }
    }
    if(pts.empty()) pts = {{0, 100}, {100, 100}};
    c.SetPoints(pts);
    if(j.contains("library")) c.LibraryReferenceName = j["library"].get<std::string>();
    return c;
}

}
