/*---------------------------------------------------------*\
| SeqColor.h                                                |
|                                                           |
|   ARGB colour and HSV model matching the semantics of     |
|   System.Drawing.Color and Vixen's HSV class, so ported   |
|   effect maths behaves the same.                          |
\*---------------------------------------------------------*/

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace Seq
{

struct Color
{
    uint8_t a = 0;
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    constexpr Color() = default;
    constexpr Color(uint8_t A, uint8_t R, uint8_t G, uint8_t B) : a(A), r(R), g(G), b(B) {}

    static constexpr Color FromRgb(int R, int G, int B)
    {
        return Color(255, (uint8_t)R, (uint8_t)G, (uint8_t)B);
    }

    static Color FromArgb(int A, int R, int G, int B)
    {
        return Color((uint8_t)std::clamp(A, 0, 255), (uint8_t)std::clamp(R, 0, 255),
                     (uint8_t)std::clamp(G, 0, 255), (uint8_t)std::clamp(B, 0, 255));
    }

    static Color FromArgb(int A, const Color& c)
    {
        return Color((uint8_t)std::clamp(A, 0, 255), c.r, c.g, c.b);
    }

    static Color FromArgbUnchecked(uint32_t argb)
    {
        return Color((argb >> 24) & 0xFF, (argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF);
    }

    uint32_t ToArgb() const
    {
        return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }

    bool operator==(const Color& o) const { return a == o.a && r == o.r && g == o.g && b == o.b; }
    bool operator!=(const Color& o) const { return !(*this == o); }

    bool IsEmpty() const { return a == 0 && r == 0 && g == 0 && b == 0; }

    /*-----------------------------------------------------*\
    | System.Drawing.Color HSL accessors                    |
    \*-----------------------------------------------------*/
    float GetBrightness() const
    {
        float rf = r / 255.0f, gf = g / 255.0f, bf = b / 255.0f;
        float mx = std::max({rf, gf, bf});
        float mn = std::min({rf, gf, bf});
        return (mx + mn) / 2.0f;
    }

    float GetHue() const
    {
        if(r == g && g == b) return 0.0f;
        float rf = r / 255.0f, gf = g / 255.0f, bf = b / 255.0f;
        float mx = std::max({rf, gf, bf});
        float mn = std::min({rf, gf, bf});
        float delta = mx - mn;
        float hue;
        if(rf == mx)      hue = (gf - bf) / delta;
        else if(gf == mx) hue = 2 + (bf - rf) / delta;
        else              hue = 4 + (rf - gf) / delta;
        hue *= 60;
        if(hue < 0.0f) hue += 360.0f;
        return hue;
    }

    float GetSaturation() const
    {
        float rf = r / 255.0f, gf = g / 255.0f, bf = b / 255.0f;
        float mx = std::max({rf, gf, bf});
        float mn = std::min({rf, gf, bf});
        if(mx == mn) return 0.0f;
        float l = (mx + mn) / 2;
        if(l <= 0.5f) return (mx - mn) / (mx + mn);
        return (mx - mn) / (2 - mx - mn);
    }

    /*-----------------------------------------------------*\
    | Vixen's Color.Combine extension: per-channel max      |
    \*-----------------------------------------------------*/
    Color Combine(const Color& o) const
    {
        return Color(std::max(a, o.a), std::max(r, o.r), std::max(g, o.g), std::max(b, o.b));
    }

    std::string ToHex() const;
    static Color FromHex(const std::string& s);
};

namespace Colors
{
    constexpr Color Transparent = Color(0, 255, 255, 255);
    constexpr Color Empty       = Color(0, 0, 0, 0);
    constexpr Color Black       = Color(255, 0, 0, 0);
    constexpr Color White       = Color(255, 255, 255, 255);
    constexpr Color Red         = Color(255, 255, 0, 0);
    constexpr Color Lime        = Color(255, 0, 255, 0);
    constexpr Color Green       = Color(255, 0, 128, 0);
    constexpr Color Blue        = Color(255, 0, 0, 255);
    constexpr Color Yellow      = Color(255, 255, 255, 0);
    constexpr Color Cyan        = Color(255, 0, 255, 255);
    constexpr Color Magenta     = Color(255, 255, 0, 255);
    constexpr Color Orange      = Color(255, 255, 165, 0);
    constexpr Color Purple      = Color(255, 128, 0, 128);
    constexpr Color Gold        = Color(255, 255, 215, 0);
    constexpr Color Silver      = Color(255, 192, 192, 192);
    constexpr Color Gray        = Color(255, 128, 128, 128);
    constexpr Color DarkGreen   = Color(255, 0, 100, 0);
    constexpr Color Navy        = Color(255, 0, 0, 128);
    constexpr Color Pink        = Color(255, 255, 192, 203);
    constexpr Color Brown       = Color(255, 165, 42, 42);
    constexpr Color DarkOrange  = Color(255, 255, 140, 0);
    constexpr Color OrangeRed   = Color(255, 255, 69, 0);
    constexpr Color LightBlue   = Color(255, 173, 216, 230);
    constexpr Color Violet      = Color(255, 238, 130, 238);
    constexpr Color DodgerBlue  = Color(255, 30, 144, 255);
}

/*---------------------------------------------------------*\
| HSV with H, S, V in 0..1 (Vixen ColorModels.HSV)           |
\*---------------------------------------------------------*/
struct HSV
{
    double H = 0;
    double S = 0;
    double V = 0;

    HSV() = default;
    HSV(double h, double s, double v) : H(h), S(s), V(v) {}

    static double Clamp(double v, double lo, double hi)
    {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    static double VFromRgb(int r, int g, int b)
    {
        return std::max({r, g, b}) / 255.0;
    }

    static double VFromRgb(const Color& c)
    {
        return VFromRgb(c.r, c.g, c.b);
    }

    static HSV FromRGB(const Color& c)
    {
        return FromRGB(c.r, c.g, c.b);
    }

    static HSV FromRGB(int ri, int gi, int bi)
    {
        double r = ri / 255.0, g = gi / 255.0, b = bi / 255.0;
        double mx = std::max({r, g, b});
        double mn = std::min({r, g, b});
        double d  = mx - mn;
        HSV out;
        out.V = mx;
        out.S = (mx == 0) ? 0 : d / mx;
        if(d == 0)
        {
            out.H = 0;
        }
        else
        {
            double h;
            if(mx == r)      h = (g - b) / d + (g < b ? 6 : 0);
            else if(mx == g) h = (b - r) / d + 2;
            else             h = (r - g) / d + 4;
            out.H = h / 6.0;
        }
        return out;
    }

    Color ToRGB() const
    {
        double h = H - std::floor(H);
        double s = Clamp(S, 0, 1);
        double v = Clamp(V, 0, 1);
        double r, g, b;
        if(s == 0)
        {
            r = g = b = v;
        }
        else
        {
            double hh = h * 6.0;
            int    i  = (int)std::floor(hh) % 6;
            double f  = hh - std::floor(hh);
            double p  = v * (1 - s);
            double q  = v * (1 - s * f);
            double t  = v * (1 - s * (1 - f));
            switch(i)
            {
                case 0:  r = v; g = t; b = p; break;
                case 1:  r = q; g = v; b = p; break;
                case 2:  r = p; g = v; b = t; break;
                case 3:  r = p; g = q; b = v; break;
                case 4:  r = t; g = p; b = v; break;
                default: r = v; g = p; b = q; break;
            }
        }
        return Color(255, (uint8_t)std::lround(r * 255), (uint8_t)std::lround(g * 255), (uint8_t)std::lround(b * 255));
    }
};

/*---------------------------------------------------------*\
| Scale a colour's brightness the way Vixen's LightingValue |
| does (FullColor = channel * intensity)                    |
\*---------------------------------------------------------*/
inline Color ApplyIntensity(const Color& c, double intensity)
{
    intensity = HSV::Clamp(intensity, 0, 1);
    return Color(255, (uint8_t)(c.r * intensity), (uint8_t)(c.g * intensity), (uint8_t)(c.b * intensity));
}

/*---------------------------------------------------------*\
| Equivalent of RGBValue(Color): transparent -> black       |
\*---------------------------------------------------------*/
inline Color ToRgbValue(const Color& c)
{
    if(c.a == 0) return Color(255, 0, 0, 0);
    return Color(255, c.r, c.g, c.b);
}

/*---------------------------------------------------------*\
| A pixel colour with alpha applied as intensity, as used   |
| by pixel effects that write semi-transparent colours.     |
\*---------------------------------------------------------*/
inline Color FlattenAlpha(const Color& c)
{
    if(c.a == 255) return c;
    double i = c.a / 255.0;
    return Color(255, (uint8_t)(c.r * i), (uint8_t)(c.g * i), (uint8_t)(c.b * i));
}

}
