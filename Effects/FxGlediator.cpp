/*---------------------------------------------------------*\
| FxGlediator.cpp                                           |
|                                                           |
|   Plays back a Glediator recording (.gled: raw RGB        |
|   frames, BufferWi * BufferHt * 3 bytes each, rows top to |
|   bottom) on a pixel grid.                                |
|                                                           |
|   Ported from Vixen 3 Glediator module (Copyright Vixen   |
|   Team, BSD-style licence; see THIRD_PARTY_NOTICES.md).   |
\*---------------------------------------------------------*/

#include "EffectBase.h"

#include <QByteArray>
#include <QFile>
#include <QString>

namespace Seq
{

namespace
{
enum class GledMovementType { Iterations = 0, Speed = 1 };
}

class FxGlediator : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        s.Enum("MovementType", "Movement Type", "Movement", (int)GledMovementType::Iterations, {"Iterations", "Speed"})
            .description = "Movement type: Iterations repeats the recording a set number of times over the effect; Speed steps through it at a fixed rate.";

        PropDesc& sp = s.Int("Speed", "Speed", "Movement", 2, 1, 100);
        sp.description = "Number of recording frames to advance per effect frame.";
        sp.visible = [](const PropertyBag& b) { return b.I("MovementType") == (int)GledMovementType::Speed; };

        PropDesc& it = s.Int("Iterations", "Iterations", "Movement", 1, 1, 20);
        it.description = "Controls the number of times the pattern repeats over the timespan.";
        it.visible = [](const PropertyBag& b) { return b.I("MovementType") != (int)GledMovementType::Speed; };

        /*-------------------------------------------------*\
        | Config                                            |
        \*-------------------------------------------------*/
        s.File("FileName", "Filename", "Config", "Glediator recordings (*.gled);;All files (*.*)")
            .description = "Recorder file from Glediator. Configure Glediator with the same matrix size as the target.";

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("LevelCurve", "Brightness", "Brightness", Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{100.0, 100.0}))
            .description = "Controls the brightness of the effect.";

        /* Glediator does not enable location positioning in Vixen */
        AddSetupProperties(s, StringOrientation::Vertical, false);
    }

protected:
    void SetupRender() override
    {
        data.clear();
        hasFile = false;
        speed = 1;
        position = 0;

        const std::string& fileName = P->S("FileName");
        if(fileName.empty()) return;

        QFile f(QString::fromStdString(fileName));
        if(f.exists() && f.open(QIODevice::ReadOnly))
        {
            data = f.readAll();
            hasFile = true;
        }
        seqNumChannels = BufferWi * 3 * BufferHt;
        frameBuf.assign((size_t)std::max(0, seqNumChannels), 0);
    }

    void CleanUpRender() override
    {
        data.clear();
        frameBuf.clear();
        hasFile = false;
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        if(!hasFile || seqNumChannels <= 0) return;

        long long fileLength = data.size();
        double level = P->Cv("LevelCurve").GetValue(GetEffectTimeIntervalPosition(frame) * 100) / 100;

        int seqNumPeriods = (int)(fileLength / seqNumChannels);

        /* Vixen throws DivideByZero here for a file shorter than one frame */
        if(seqNumPeriods <= 0) return;

        if(frame == 0)
        {
            if(P->I("MovementType") == (int)GledMovementType::Iterations)
                position = seqNumPeriods / (TimeSpanMs / FrameTime) * P->I("Iterations");
            else
                position = P->I("Speed");
        }

        speed += position;
        int period = (int)speed % seqNumPeriods;
        long long offset = (long long)seqNumChannels * period;

        long long readcnt = std::min<long long>(seqNumChannels, fileLength - offset);
        if(readcnt <= 0) return;
        const unsigned char* src = reinterpret_cast<const unsigned char*>(data.constData()) + offset;
        std::copy(src, src + readcnt, frameBuf.begin());

        for(int j = 0; j + 2 < readcnt; j += 3)
        {
            Color color = Color::FromArgb(255, frameBuf[j], frameBuf[j + 1], frameBuf[j + 2]);
            int x = (j % (BufferWi * 3)) / 3;
            int y = (BufferHt - 1) - (j / (BufferWi * 3));
            if(level < 1)
            {
                HSV hsv = HSV::FromRGB(color);
                hsv.V *= level;
                color = hsv.ToRGB();
            }
            if(x < BufferWi && y < BufferHt && y >= 0)
            {
                frameBuffer.SetPixel(x, y, color);
            }
        }
    }

private:
    QByteArray                  data;
    std::vector<unsigned char>  frameBuf;
    bool                        hasFile = false;
    double                      speed = 1;
    double                      position = 0;
    int                         seqNumChannels = 0;
};

SEQ_REGISTER_EFFECT(FxGlediator, "Glediator", "Glediator", "Pixel Lighting", 120, 200, 255,
                    "Applies an effect based on a Glediator file to pixel elements.")

}
