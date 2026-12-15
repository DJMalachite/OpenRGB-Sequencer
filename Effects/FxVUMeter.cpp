/*---------------------------------------------------------*\
| VU Meter                                                  |
|   Ported from Vixen 3 VUMeter module (Copyright Vixen     |
|   Team, BSD-style licence). Every light shows the meter   |
|   level as a colour from the gradient and a brightness    |
|   from the curve, re-sampled every 30 ms.                 |
\*---------------------------------------------------------*/

#include "AudioHelper.h"

namespace Seq
{

namespace
{
    constexpr int VUMeterSpacing = 30;
}

class FxVUMeter : public AudioHelp::AudioPluginEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AudioHelp::AudioSchemaOptions o;
        o.defaultColorStyle = AudioHelp::MeterColorTypes::Custom;
        o.defaultGradient   = ColorGradient(Colors::White);
        o.defaultCurve      = Curve({{0, 0}, {100, 100}});
        o.depthBrowsable    = false;    /* depth makes no difference here, Vixen hides it */
        BuildAudioSchema(s, o);
    }

protected:
    void RenderNode(const NodeId& node) override
    {
        if(!Audio.AudioLoaded()) return;

        const int range = DataRange();
        const int count = (int)((TimeSpanMs / VUMeterSpacing) - 1);

        for(const NodeId& elementNode : Tree->LeafNodes(node))
        {
            for(int i = 0; i < count; i++)
            {
                if(Cancelled()) return;
                double gradientPosition1 = (Audio.VolumeAtTime(i * VUMeterSpacing) + range) / range;
                double gradientPosition2 = (Audio.VolumeAtTime((i + 1) * VUMeterSpacing) + range) / range;
                if(std::isnan(gradientPosition1)) gradientPosition1 = 0;    /* Zoom 20: 0/0 */
                if(std::isnan(gradientPosition2)) gradientPosition2 = 0;
                if(gradientPosition1 <= 0) gradientPosition1 = 0;
                if(gradientPosition1 >= 1) gradientPosition1 = 1;

                /* Some odd corner cases */
                if(gradientPosition2 <= 0) gradientPosition2 = 0;
                if(gradientPosition2 >= 1) gradientPosition2 = 1;

                double startTime = (double)i * VUMeterSpacing;
                GenerateEffectIntents(elementNode, WorkingGradient(), MeterIntensityCurve(),
                                      gradientPosition1, gradientPosition2, VUMeterSpacing, startTime);
            }
        }
    }
};

SEQ_REGISTER_EFFECT(FxVUMeter, "VUMeter", "VU Meter", "Pixel Lighting", 120, 220, 120,
                    "Modulates light intensity with sound volume.")

}
