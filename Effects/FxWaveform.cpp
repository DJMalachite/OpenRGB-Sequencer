/*---------------------------------------------------------*\
| Waveform                                                  |
|   Ported from Vixen 3 Waveform module (Copyright Vixen    |
|   Team, BSD-style licence). The volume scrolls along the  |
|   lights of each group, each light lagging the previous   |
|   one by the scroll delay.                                |
\*---------------------------------------------------------*/

#include "AudioHelper.h"

namespace Seq
{

namespace
{
    constexpr int WaveformSpacing = 30;
}

class FxWaveform : public AudioHelp::AudioPluginEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AudioHelp::AudioSchemaOptions o;
        o.defaultColorStyle = AudioHelp::MeterColorTypes::Linear;
        o.defaultGradient   = AudioHelp::LinearMeterGradient(25, 95);
        o.defaultCurve      = Curve({{0, 100}, {100, 100}});
        o.depthBrowsable    = true;
        o.responseSpeedFirst = [](PropertySchema& sc)
        {
            /* UI value; Vixen stores 50 - value (default data 10) */
            sc.Int("ScrollSpeed", "Scroll Speed", "Response Speed", 40, 0, 50).description =
                "How fast the effect goes. Lower is faster";
        };
        o.colorLast = [](PropertySchema& sc)
        {
            sc.Bool("Inverted", "Reverse", "Color", false).description = "Scrolls the waveform the other way";
        };
        BuildAudioSchema(s, o);
    }

protected:
    void RenderNode(const NodeId& node) override
    {
        if(!Audio.AudioLoaded()) return;

        const int  range       = DataRange();
        const bool inverted    = P->B("Inverted");
        const int  scrollSpeed = 50 - P->I("ScrollSpeed");     /* WaveformData.ScrollSpeed */

        std::vector<NodeId> leaves = Tree->LeafNodes(node);
        int currentElement = 0;
        int nodeCount = 0;
        if(inverted) nodeCount = (int)leaves.size();

        const int count = (int)(TimeSpanMs / WaveformSpacing);

        for(const NodeId& elementNode : leaves)
        {
            if(Cancelled()) return;
            for(int i = 1; i < count; i++)
            {
                int startAudioTime;
                int endAudioTime;
                if(inverted)
                {
                    startAudioTime = i * WaveformSpacing - (nodeCount - currentElement) * scrollSpeed + 1;
                    endAudioTime   = (i + 1) * WaveformSpacing - (nodeCount - currentElement) * scrollSpeed;
                }
                else
                {
                    startAudioTime = i * WaveformSpacing - currentElement * scrollSpeed + 1;
                    endAudioTime   = (i + 1) * WaveformSpacing - currentElement * scrollSpeed;
                }
                double startTime = (double)i * WaveformSpacing;

                if(startAudioTime > 0 && startAudioTime < TimeSpanMs && endAudioTime > 0 && endAudioTime < TimeSpanMs)
                {
                    double gradientPosition1 = (Audio.VolumeAtTime(startAudioTime) + range) / range;
                    double gradientPosition2 = (Audio.VolumeAtTime(endAudioTime) + range) / range;
                    if(std::isnan(gradientPosition1)) gradientPosition1 = 0;    /* Zoom 20: 0/0 */
                    if(std::isnan(gradientPosition2)) gradientPosition2 = 0;

                    /* Some odd corner cases */
                    if(gradientPosition1 <= 0) gradientPosition1 = 0;
                    if(gradientPosition1 >= 1) gradientPosition1 = 1;
                    if(gradientPosition2 <= 0) gradientPosition2 = 0;
                    if(gradientPosition2 >= 1) gradientPosition2 = 1;

                    GenerateEffectIntents(elementNode, WorkingGradient(), MeterIntensityCurve(),
                                          gradientPosition1, gradientPosition2, WaveformSpacing, startTime);
                }
            }
            currentElement++;
        }
    }
};

SEQ_REGISTER_EFFECT(FxWaveform, "Waveform", "Waveform", "Pixel Lighting", 90, 170, 230,
                    "Draws a real-time waveform across pixels.")

}
