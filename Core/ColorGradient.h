/*---------------------------------------------------------*\
| ColorGradient.h                                           |
|                                                           |
|   Port of VixenModules.App.ColorGradients.ColorGradient:  |
|   colour stops with focus (mid-point) handles plus alpha  |
|   stops, sampled through a cached linear blend.           |
\*---------------------------------------------------------*/

#pragma once

#include <mutex>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "SeqColor.h"

namespace Seq
{

struct ColorPoint
{
    Color   color    = Colors::White;
    double  position = 0.0;
    double  focus    = 0.5;
};

struct AlphaPoint
{
    double  alpha    = 1.0;     /* 0..1 */
    double  position = 0.0;
    double  focus    = 0.5;
};

class ColorGradient
{
public:
    ColorGradient();                                    /* white, opaque */
    explicit ColorGradient(const Color& staticColor);
    ColorGradient(std::initializer_list<ColorPoint> pts);
    static ColorGradient FromColors(const std::vector<Color>& colors);  /* all at position 0, as Vixen */
    static ColorGradient TwoColor(const Color& a, const Color& b);

    ColorGradient(const ColorGradient& o);
    ColorGradient& operator=(const ColorGradient& o);

    Color           GetColorAt(double pos) const;
    std::set<uint32_t> GetColorsInGradientArgb() const;
    std::vector<Color> GetColorsInGradient() const;
    ColorGradient   GetReverseColorGradient() const;
    ColorGradient   GetSubGradient(double start, double end) const;

    const std::vector<ColorPoint>& ColorsList() const { return colors; }
    const std::vector<AlphaPoint>& AlphasList() const { return alphas; }
    void            SetColors(std::vector<ColorPoint> c);
    void            SetAlphas(std::vector<AlphaPoint> a);
    void            AddColor(const ColorPoint& p);
    void            ClearColors();

    std::string     LibraryReferenceName;
    std::string     Title;

    bool operator==(const ColorGradient& o) const;
    bool operator!=(const ColorGradient& o) const { return !(*this == o); }

    nlohmann::json       ToJson() const;
    static ColorGradient FromJson(const nlohmann::json& j);

private:
    std::vector<ColorPoint> colors;
    std::vector<AlphaPoint> alphas;

    struct Blend
    {
        std::vector<Color>  colors;
        std::vector<float>  positions;
    };

    mutable std::shared_ptr<Blend>  blend;
    mutable std::mutex              blend_mutex;

    std::shared_ptr<Blend>  GetBlend() const;
    std::shared_ptr<Blend>  CreateBlend() const;
    void                    Invalidate();
};

}
