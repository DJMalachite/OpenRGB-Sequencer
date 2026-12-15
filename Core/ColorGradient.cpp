/*---------------------------------------------------------*\
| ColorGradient.cpp                                         |
|                                                           |
|   Colour gradient maths, ported from Vixen 3              |
|   VixenModules.App.ColorGradients (Copyright Vixen        |
|   Team, BSD-style licence; see                            |
|   THIRD_PARTY_NOTICES.md).                                |
\*---------------------------------------------------------*/

#include "ColorGradient.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace Seq
{

ColorGradient::ColorGradient()
{
    alphas = {{1.0, 0.0, 0.5}, {1.0, 1.0, 0.5}};
    colors = {{Colors::White, 0.0, 0.5}};
}

ColorGradient::ColorGradient(const Color& staticColor) : ColorGradient()
{
    colors = {{staticColor, 0.0, 0.5}};
}

ColorGradient::ColorGradient(std::initializer_list<ColorPoint> pts) : ColorGradient()
{
    colors = pts;
}

ColorGradient ColorGradient::FromColors(const std::vector<Color>& cs)
{
    ColorGradient g;
    g.colors.clear();
    for(const Color& c : cs) g.colors.push_back({c, 0.0, 0.5});
    if(g.colors.empty()) g.colors.push_back({Colors::White, 0.0, 0.5});
    return g;
}

ColorGradient ColorGradient::TwoColor(const Color& a, const Color& b)
{
    ColorGradient g;
    g.colors = {{a, 0.0, 0.5}, {b, 1.0, 0.5}};
    return g;
}

ColorGradient::ColorGradient(const ColorGradient& o)
{
    colors = o.colors;
    alphas = o.alphas;
    LibraryReferenceName = o.LibraryReferenceName;
    Title = o.Title;
}

ColorGradient& ColorGradient::operator=(const ColorGradient& o)
{
    if(this != &o)
    {
        colors = o.colors;
        alphas = o.alphas;
        LibraryReferenceName = o.LibraryReferenceName;
        Title = o.Title;
        Invalidate();
    }
    return *this;
}

void ColorGradient::Invalidate()
{
    std::lock_guard<std::mutex> lk(blend_mutex);
    blend.reset();
}

void ColorGradient::SetColors(std::vector<ColorPoint> c) { colors = std::move(c); Invalidate(); }
void ColorGradient::SetAlphas(std::vector<AlphaPoint> a) { alphas = std::move(a); Invalidate(); }
void ColorGradient::AddColor(const ColorPoint& p)        { colors.push_back(p); Invalidate(); }
void ColorGradient::ClearColors()                        { colors.clear(); Invalidate(); }

/*---------------------------------------------------------*\
| Helpers mirroring the C# private methods                  |
\*---------------------------------------------------------*/
namespace
{
    double FocusToBalance(double a, double b, double focus, double pos)
    {
        if(a >= b || pos <= a) return 0.0;
        double ret = (pos - a) / (b - a);
        if(focus != 0.5)
        {
            if(ret == focus)     return 0.5;
            else if(ret < focus) return 0.5 * ret / focus;
            else                 return 0.5 * (1.0 + (ret - focus) / (1.0 - focus));
        }
        return ret;
    }

    template<typename T>
    void SearchPos(const std::vector<T>& list, double pos, int& a, int& b)
    {
        /* Mirrors ColorGradient.SearchPos: a = last index with position <= pos,
           b = first index with position >= pos. */
        int n = (int)list.size();
        a = -1;
        b = n;
        for(int i = 0; i < n; i++)
        {
            if(list[i].position == pos)
            {
                a = b = i;
                return;
            }
            if(list[i].position < pos) a = i;
            if(list[i].position > pos && b == n) b = i;
        }
        if(a < 0) a = b;
        if(b >= n) b = a;
    }

    uint8_t InterpolateAlpha(const std::vector<AlphaPoint>& list, int a, int b, double pos)
    {
        if(list.empty() || b < a) return 0;
        if(a == b) return (uint8_t)(list[a].alpha * 255.0);
        double v = (list[a].alpha + FocusToBalance(list[a].position, list[b].position, list[b].focus, pos) * (list[b].alpha - list[a].alpha)) * 255.0;
        return (uint8_t)std::clamp(v, 0.0, 255.0);
    }

    Color InterpolateColor(const std::vector<ColorPoint>& list, int a, int b, double pos)
    {
        if(list.empty() || b < a) return Colors::Black;
        if(a == b) return list[a].color;
        double bal = FocusToBalance(list[a].position, list[b].position, list[b].focus, pos);
        const Color& ca = list[a].color;
        const Color& cb = list[b].color;
        return Color(255,
                     (uint8_t)std::clamp(ca.r + bal * (cb.r - ca.r), 0.0, 255.0),
                     (uint8_t)std::clamp(ca.g + bal * (cb.g - ca.g), 0.0, 255.0),
                     (uint8_t)std::clamp(ca.b + bal * (cb.b - ca.b), 0.0, 255.0));
    }
}

std::shared_ptr<ColorGradient::Blend> ColorGradient::CreateBlend() const
{
    std::vector<ColorPoint> colpoints = colors;
    std::vector<AlphaPoint> alphapoints = alphas;
    std::stable_sort(colpoints.begin(), colpoints.end(), [](const ColorPoint& x, const ColorPoint& y) { return x.position < y.position; });
    std::stable_sort(alphapoints.begin(), alphapoints.end(), [](const AlphaPoint& x, const AlphaPoint& y) { return x.position < y.position; });

    std::map<float, Color> positions;

    auto addPosition = [&](double pos)
    {
        float key = (float)pos;
        auto it = positions.find(key);
        if(it != positions.end())
        {
            if((it->second.ToArgb() & 0xFFFFFF) == 0 && it->second.a == 255)
            {
                positions.erase(it);
            }
            else
            {
                return;
            }
        }
        int alpha_a, alpha_b, color_a, color_b;
        SearchPos(alphapoints, pos, alpha_a, alpha_b);
        SearchPos(colpoints, pos, color_a, color_b);
        Color c = InterpolateColor(colpoints, color_a, color_b, pos);
        c.a = alphapoints.empty() ? 255 : InterpolateAlpha(alphapoints, alpha_a, alpha_b, pos);
        positions[key] = c;
    };

    for(size_t c = 0; c < colpoints.size(); c++)
    {
        if(c > 0 && colpoints[c].focus != 0.5)
        {
            addPosition(colpoints[c - 1].position + (colpoints[c].position - colpoints[c - 1].position) * colpoints[c].focus);
        }
        addPosition(colpoints[c].position);
    }

    if(positions.empty())
    {
        positions[0.0f] = Colors::Transparent;
    }
    if(positions.find(0.0f) == positions.end())
    {
        positions[0.0f] = positions.begin()->second;
    }
    if(positions.size() < 2)
    {
        positions[1.0f] = positions.begin()->second;
    }
    if(positions.find(1.0f) == positions.end())
    {
        positions[1.0f] = positions.rbegin()->second;
    }

    auto out = std::make_shared<Blend>();
    for(const auto& kv : positions)
    {
        out->positions.push_back(kv.first);
        out->colors.push_back(kv.second);
    }
    return out;
}

std::shared_ptr<ColorGradient::Blend> ColorGradient::GetBlend() const
{
    std::lock_guard<std::mutex> lk(blend_mutex);
    if(!blend) blend = CreateBlend();
    return blend;
}

Color ColorGradient::GetColorAt(double posd) const
{
    float pos = (float)posd;
    std::shared_ptr<Blend> bl = GetBlend();
    const std::vector<float>& P = bl->positions;
    const std::vector<Color>& C = bl->colors;
    int n = (int)P.size();
    if(n == 0) return Colors::Black;

    if(pos < 0) pos = 0;
    if(pos > 1) pos = 1;

    int a = -1, b = n;
    for(int i = 0; i < n; i++)
    {
        if(P[i] == pos) { a = b = i; break; }
        if(P[i] < pos) a = i;
        if(P[i] > pos && b == n) b = i;
    }
    if(a < 0) a = b;
    if(b >= n) b = a;

    if(a == b) return C[a];
    if(P[a] >= P[b]) return C[a];

    double bal = (pos - P[a]) / (double)(P[b] - P[a]);
    const Color& ca = C[a];
    const Color& cb = C[b];
    return Color((uint8_t)std::clamp(ca.a + bal * (cb.a - ca.a), 0.0, 255.0),
                 (uint8_t)std::clamp(ca.r + bal * (cb.r - ca.r), 0.0, 255.0),
                 (uint8_t)std::clamp(ca.g + bal * (cb.g - ca.g), 0.0, 255.0),
                 (uint8_t)std::clamp(ca.b + bal * (cb.b - ca.b), 0.0, 255.0));
}

std::set<uint32_t> ColorGradient::GetColorsInGradientArgb() const
{
    std::set<uint32_t> out;
    for(const ColorPoint& p : colors) out.insert(p.color.ToArgb());
    return out;
}

std::vector<Color> ColorGradient::GetColorsInGradient() const
{
    std::vector<Color> out;
    std::set<uint32_t> seen;
    for(const ColorPoint& p : colors)
    {
        if(seen.insert(p.color.ToArgb()).second) out.push_back(p.color);
    }
    return out;
}

ColorGradient ColorGradient::GetReverseColorGradient() const
{
    /*-----------------------------------------------------*\
    | Vixen sorts by position, then mirrors; each point's   |
    | focus (which governs the segment before it) becomes   |
    | 1 - the focus of the point that followed it. Alphas   |
    | are reset to the default opaque pair.                 |
    \*-----------------------------------------------------*/
    std::vector<ColorPoint> sorted = colors;
    std::stable_sort(sorted.begin(), sorted.end(), [](const ColorPoint& x, const ColorPoint& y) { return x.position < y.position; });
    int n = (int)sorted.size();
    std::vector<ColorPoint> out(n);
    for(int i = n - 1; i >= 0; i--)
    {
        ColorPoint p = sorted[i];
        p.position = 1.0 - sorted[i].position;
        if(i < n - 1) p.focus = 1.0 - sorted[i + 1].focus;
        out[n - 1 - i] = p;
    }
    ColorGradient g;
    g.SetColors(out);
    return g;
}

ColorGradient ColorGradient::GetSubGradient(double start, double end) const
{
    ColorGradient result;
    double range = end - start;
    if(range < 0) return result;
    std::vector<ColorPoint> pts;
    pts.push_back({GetColorAt(start), 0.0, 0.5});
    for(const ColorPoint& cp : colors)
    {
        if(cp.position > start && cp.position < end && range > 0)
        {
            double scaledPos = (cp.position - start) / range;
            if(scaledPos <= 1.0 && scaledPos >= 0.0) pts.push_back({cp.color, scaledPos, 0.5});
        }
    }
    for(double d = start + 0.2; d < end; d += 0.2)
    {
        if(range > 0)
        {
            double scaledPos = (d - start) / range;
            if(scaledPos <= 1.0 && scaledPos >= 0.0) pts.push_back({GetColorAt(d), scaledPos, 0.5});
        }
    }
    pts.push_back({GetColorAt(end), 1.0, 0.5});
    result.SetColors(pts);
    return result;
}

bool ColorGradient::operator==(const ColorGradient& o) const
{
    if(colors.size() != o.colors.size() || alphas.size() != o.alphas.size()) return false;
    for(size_t i = 0; i < colors.size(); i++)
    {
        if(colors[i].color != o.colors[i].color || colors[i].position != o.colors[i].position || colors[i].focus != o.colors[i].focus) return false;
    }
    for(size_t i = 0; i < alphas.size(); i++)
    {
        if(alphas[i].alpha != o.alphas[i].alpha || alphas[i].position != o.alphas[i].position || alphas[i].focus != o.alphas[i].focus) return false;
    }
    return LibraryReferenceName == o.LibraryReferenceName;
}

nlohmann::json ColorGradient::ToJson() const
{
    nlohmann::json j;
    nlohmann::json cs = nlohmann::json::array();
    for(const ColorPoint& p : colors) cs.push_back({{"c", p.color.ToHex()}, {"p", p.position}, {"f", p.focus}});
    nlohmann::json as = nlohmann::json::array();
    for(const AlphaPoint& p : alphas) as.push_back({{"a", p.alpha}, {"p", p.position}, {"f", p.focus}});
    j["colors"] = cs;
    j["alphas"] = as;
    if(!LibraryReferenceName.empty()) j["library"] = LibraryReferenceName;
    if(!Title.empty()) j["title"] = Title;
    return j;
}

ColorGradient ColorGradient::FromJson(const nlohmann::json& j)
{
    ColorGradient g;
    std::vector<ColorPoint> cs;
    std::vector<AlphaPoint> as;
    if(j.contains("colors"))
    {
        for(const auto& p : j["colors"])
        {
            cs.push_back({Color::FromHex(p.value("c", std::string("#FFFFFFFF"))), p.value("p", 0.0), p.value("f", 0.5)});
        }
    }
    if(j.contains("alphas"))
    {
        for(const auto& p : j["alphas"])
        {
            as.push_back({p.value("a", 1.0), p.value("p", 0.0), p.value("f", 0.5)});
        }
    }
    if(cs.empty()) cs.push_back({Colors::White, 0.0, 0.5});
    if(as.empty()) as = {{1.0, 0.0, 0.5}, {1.0, 1.0, 0.5}};
    g.SetColors(cs);
    g.SetAlphas(as);
    g.LibraryReferenceName = j.value("library", std::string());
    g.Title = j.value("title", std::string());
    return g;
}

/*---------------------------------------------------------*\
| Color hex helpers                                         |
\*---------------------------------------------------------*/
std::string Color::ToHex() const
{
    char buf[16];
    snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", a, r, g, b);
    return buf;
}

Color Color::FromHex(const std::string& s)
{
    std::string h = s;
    if(!h.empty() && h[0] == '#') h = h.substr(1);
    unsigned int v = 0;
    try { v = (unsigned int)std::stoul(h, nullptr, 16); } catch(...) { v = 0xFFFFFFFF; }
    if(h.size() <= 6) v |= 0xFF000000;
    return FromArgbUnchecked(v);
}

}
