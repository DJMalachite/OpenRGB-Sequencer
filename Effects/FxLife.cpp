/*---------------------------------------------------------*\
| FxLife.cpp                                                |
|                                                           |
|   Port of Vixen 3 Life (VixenModules.Effect.Life):        |
|   Conway-style cellular automata with five rule sets.     |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <cmath>
#include <vector>

namespace Seq
{

namespace
{

Curve LifeFlatCurve(double v)
{
    return Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{v, v});
}

/*---------------------------------------------------------*\
| C# Color equality against Color.Transparent: a known      |
| colour only ever equals itself, and every colour the      |
| effect computes is built with FromArgb, so only an        |
| untouched (cleared) pixel compares equal.                 |
\*---------------------------------------------------------*/
inline bool LifeIsTransparent(const Color& c)
{
    return c == Colors::Transparent;
}

}

class FxLife : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, false);

        s.CurveP("SpeedCurve", "Speed", "Configuration", LifeFlatCurve(25.0)).description = "Speed";
        s.Int("CellsToStart", "Cells To Start", "Configuration", 50, 1, 100).description = "Cells To Start";
        s.Int("Type", "Type", "Configuration", 1, 0, 4).description =
            "Rule set: 0 = B3/S23, 1 = B35/S236, 2 = B357/S1358, 3 = B378/S235678, 4 = B25678/S5678.";

        s.GradientList("Colors", "Gradients", "Color",
                       {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)})
            .description = "Color";

        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve(Curve::Type::Flat100)).description =
            "Controls the brightness of the effect.";
    }

protected:
    void SetupRender() override
    {
        lastLifeState = 0;
        tempbuf.assign((size_t)BufferWi * BufferHt, Colors::Transparent);
        colors = P->GL("Colors");
        if(colors.empty()) colors.push_back(ColorGradient(Colors::White));
        speedCurve = P->Cv("SpeedCurve");
        levelCurve = P->Cv("LevelCurve");
        cellsToStart = P->I("CellsToStart");
        type = P->I("Type");
    }

    void CleanUpRender() override
    {
        tempbuf.clear();
        colors.clear();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        double level = levelCurve.GetValue(GetEffectTimeIntervalPosition(frame) * 100) / 100;
        double intervalPos = GetEffectTimeIntervalPosition(frame);
        double intervalPosFactor = intervalPos * 100;
        int x, y;
        Color color;
        double state = frame * CalculateSpeed(intervalPosFactor);
        int count = BufferWi * BufferHt * cellsToStart / 200 + 1;
        if(frame == 0)
        {
            for(int i = 0; i < count; i++)
            {
                x = Rand.Next() % BufferWi;
                y = Rand.Next() % BufferHt;
                color = GetMultiColorBlend(Rand.NextDouble(), frame);
                if(level < 1)
                {
                    HSV hsv = HSV::FromRGB(color);
                    hsv.V = hsv.V * level;
                    color = hsv.ToRGB();
                }
                Temp(x, y) = color;
            }
        }

        long long tempState = (long long)std::fmod(state, 400.0) / 20;
        if(tempState == lastLifeState)
        {
            CopyTempBufToPixels(frameBuffer);
            return;
        }
        lastLifeState = tempState;

        for(x = 0; x < BufferWi; x++)
        {
            for(y = 0; y < BufferHt; y++)
            {
                color = GetTempPixel(x, y);
                /* Vixen: color != Color.Black && color != Color.Transparent; FromArgb */
                /* colours never equal the known Black, so only the second test bites */
                bool isLive = !LifeIsTransparent(color);
                int  cnt    = CountNeighbors(x, y);
                switch(type)
                {
                    case 0:
                        /* B3/S23 */
                        if(isLive && cnt >= 2 && cnt <= 3)
                        {
                            SetFramePixel(frameBuffer, color, level, x, y);
                        }
                        else if(!isLive && cnt == 3)
                        {
                            color = GetMultiColorBlend(Rand.NextDouble(), frame);
                            SetFramePixel(frameBuffer, color, level, x, y);
                        }
                        break;
                    case 1:
                        /* B35/S236 */
                        if(isLive && (cnt == 2 || cnt == 3 || cnt == 6))
                        {
                            color = GetMultiColorBlend(Rand.NextDouble(), frame);
                            SetFramePixel(frameBuffer, color, level, x, y);
                        }
                        else if(!isLive && (cnt == 3 || cnt == 5))
                        {
                            color = GetMultiColorBlend(Rand.NextDouble(), frame);
                            SetFramePixel(frameBuffer, color, level, x, y);
                        }
                        break;
                    case 2:
                        /* B357/S1358 */
                        if(isLive && (cnt == 1 || cnt == 3 || cnt == 5 || cnt == 8))
                        {
                            SetFramePixel(frameBuffer, color, level, x, y);
                        }
                        else if(!isLive && (cnt == 3 || cnt == 5 || cnt == 7))
                        {
                            color = GetMultiColorBlend(Rand.NextDouble(), frame);
                            SetFramePixel(frameBuffer, color, level, x, y);
                        }
                        break;
                    case 3:
                        /* B378/S235678 */
                        if(isLive && (cnt == 2 || cnt == 3 || cnt >= 5))
                        {
                            SetFramePixel(frameBuffer, color, level, x, y);
                        }
                        else if(!isLive && (cnt == 3 || cnt == 7 || cnt == 8))
                        {
                            color = GetMultiColorBlend(Rand.NextDouble(), frame);
                            SetFramePixel(frameBuffer, color, level, x, y);
                        }
                        break;
                    case 4:
                        /* B25678/S5678 */
                        if(isLive && (cnt >= 5))
                        {
                            SetFramePixel(frameBuffer, color, level, x, y);
                        }
                        else if(!isLive && (cnt == 2 || cnt >= 5))
                        {
                            color = GetMultiColorBlend(Rand.NextDouble(), frame);
                            SetFramePixel(frameBuffer, color, level, x, y);
                        }
                        break;
                }
            }
        }

        /* copy the new life state to tempbuf */
        CopyPixelsToTempBuf(frameBuffer);
    }

private:
    std::vector<Color>          tempbuf;
    std::vector<ColorGradient>  colors;
    Curve                       speedCurve;
    Curve                       levelCurve;
    long long                   lastLifeState = 0;
    int                         cellsToStart  = 50;
    int                         type          = 1;

    Color& Temp(int x, int y) { return tempbuf[(size_t)x * BufferHt + y]; }

    /* 0,0 is lower left */
    Color GetTempPixel(int x, int y) const
    {
        if(x >= 0 && x < BufferWi && y >= 0 && y < BufferHt) return tempbuf[(size_t)x * BufferHt + y];
        return Colors::Transparent;
    }

    int CountNeighbors(int x0, int y0) const
    {
        /*     2   3   4
               1   X   5
               0   7   6 */
        static const int n_x[] = {-1, -1, -1, 0, 1, 1, 1, 0};
        static const int n_y[] = {-1, 0, 1, 1, 1, 0, -1, -1};
        int cnt = 0;
        for(int i = 0; i < 8; i++)
        {
            int x = (x0 + n_x[i]) % BufferWi;
            int y = (y0 + n_y[i]) % BufferHt;
            if(x < 0) x += BufferWi;
            if(y < 0) y += BufferHt;
            if(!LifeIsTransparent(GetTempPixel(x, y))) cnt++;
        }
        return cnt;
    }

    void SetFramePixel(PixelFrameBuffer& frameBuffer, Color color, double level, int x, int y)
    {
        if(level < 1)
        {
            HSV hsv = HSV::FromRGB(color);
            hsv.V = hsv.V * level;
            color = hsv.ToRGB();
        }
        frameBuffer.SetPixel(x, y, color);
    }

    double CalculateSpeed(double intervalPos) const
    {
        double value = ScaleCurveToValue(speedCurve.GetValue(intervalPos), 20, 1) * FrameTime / 50.0;
        if(value < 1) value = 1;
        return value;
    }

    Color GetMultiColorBlend(double n, int frame) const
    {
        int colorcnt = (int)colors.size();
        if(colorcnt <= 1) return colors[0].GetColorAt(GetEffectTimeIntervalPosition(frame));
        if(n >= 1.0) n = 0.99999;
        if(n < 0.0) n = 0.0;
        int coloridx1 = (int)std::floor(n * colorcnt);
        int coloridx2 = (coloridx1 + 1) % colorcnt;
        double ratio = n * colorcnt - coloridx1;
        return Get2ColorBlend(coloridx1, coloridx2, ratio, frame);
    }

    Color Get2ColorBlend(int coloridx1, int coloridx2, double ratio, int frame) const
    {
        double pos = GetEffectTimeIntervalPosition(frame);
        Color c1 = colors[coloridx1].GetColorAt(pos);
        Color c2 = colors[coloridx2].GetColorAt(pos);
        return Color::FromRgb(ChannelBlend(c1.r, c2.r, ratio), ChannelBlend(c1.g, c2.g, ratio),
                              ChannelBlend(c1.b, c2.b, ratio));
    }

    static int ChannelBlend(int c1, int c2, double ratio)
    {
        return c1 + (int)std::floor(ratio * (c2 - c1) + 0.5);
    }

    void CopyPixelsToTempBuf(const PixelFrameBuffer& frameBuffer)
    {
        for(int x = 0; x < BufferWi; x++)
        {
            for(int y = 0; y < BufferHt; y++)
            {
                Temp(x, y) = frameBuffer.GetColorAt(x, y);
            }
        }
    }

    void CopyTempBufToPixels(PixelFrameBuffer& frameBuffer) const
    {
        for(int x = 0; x < BufferWi; x++)
        {
            for(int y = 0; y < BufferHt; y++)
            {
                frameBuffer.SetPixel(x, y, tempbuf[(size_t)x * BufferHt + y]);
            }
        }
    }
};

SEQ_REGISTER_EFFECT(FxLife, "Life", "Life", "Pixel Lighting", 90, 220, 120,
                    "Applies a Life-like (cellular automaton) effect to pixel elements.")

}
