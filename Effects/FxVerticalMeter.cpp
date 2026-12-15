/*---------------------------------------------------------*\
| Vertical Meter                                            |
|   Ported from Vixen 3 VerticalMeter module (Copyright     |
|   Vixen Team, BSD-style licence). The lights of each      |
|   group form a bar graph whose height follows the volume. |
\*---------------------------------------------------------*/

#include "AudioHelper.h"

namespace Seq
{

namespace
{
    constexpr int VerticalMeterSpacing = 30;
}

class FxVerticalMeter : public AudioHelp::AudioPluginEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AudioHelp::AudioSchemaOptions o;
        o.defaultColorStyle = AudioHelp::MeterColorTypes::Linear;
        o.defaultGradient   = AudioHelp::LinearMeterGradient(25, 95);
        o.defaultCurve      = Curve({{0, 100}, {100, 100}});
        o.depthBrowsable    = true;
        o.colorLast = [](PropertySchema& sc)
        {
            sc.Bool("Inverted", "Flip", "Color", false).description = "Fills the meter from the other end";
        };
        BuildAudioSchema(s, o);
    }

protected:
    void RenderNode(const NodeId& node) override
    {
        const int  range    = DataRange();
        const bool inverted = P->B("Inverted");

        std::vector<NodeId> leaves = Tree->LeafNodes(node);
        int currentElement = 0;
        int elementCount   = (int)leaves.size();

        for(const NodeId& elementNode : leaves)
        {
            if(!Audio.AudioLoaded()) return;
            if(Cancelled()) return;

            double lastTime = 0;
            double gradientPosition = (double)currentElement / elementCount;

            /* Audio max is at 0 dB. The threshold is shifted from 0..1 to -1..0 and then scaled. */
            double threshold;
            if(!inverted)
            {
                threshold = (((double)(elementCount - currentElement)) / elementCount - 1) * range;
                gradientPosition = 1 - gradientPosition;
            }
            else
            {
                threshold = (((double)currentElement) / elementCount - 1) * range;
            }

            bool lastValue = Audio.VolumeAtTime(0) >= threshold;

            double start;
            int count = (int)(TimeSpanMs / VerticalMeterSpacing);
            for(int i = 1; i < count; i++)
            {
                /* Current time in ms = i * spacing */
                bool currentValue = Audio.VolumeAtTime(i * VerticalMeterSpacing) >= threshold;

                if(currentValue != lastValue)
                {
                    start = lastTime;

                    if(lastValue)
                    {
                        GenerateEffectIntents(elementNode, WorkingGradient(), MeterIntensityCurve(), gradientPosition,
                                              gradientPosition, (double)i * VerticalMeterSpacing - lastTime, start);
                    }

                    lastTime  = (double)i * VerticalMeterSpacing;
                    lastValue = currentValue;
                }
            }

            if(lastValue)
            {
                start = lastTime;
                GenerateEffectIntents(elementNode, WorkingGradient(), MeterIntensityCurve(), gradientPosition,
                                      gradientPosition, TimeSpanMs - lastTime, start);
            }

            currentElement++;
        }
    }
};

SEQ_REGISTER_EFFECT(FxVerticalMeter, "VerticalMeter", "Vertical Meter", "Pixel Lighting", 230, 210, 90,
                    "Creates a vertical bar corresponding to intensity.")

}
