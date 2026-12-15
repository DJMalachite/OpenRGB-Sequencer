/*---------------------------------------------------------*\
| AudioHelper.h                                             |
|                                                           |
|   Shared audio analysis for the Vixen 3 audio meter       |
|   effects (VU Meter, Vertical Meter, Waveform).           |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md):                   |
|     Vixen.Modules/Effect/AudioHelper/AudioPluginBase.cs   |
|     Vixen.Modules/Effect/AudioHelper/AudioPluginData.cs   |
|     Vixen.Modules/Media/Audio/AudioUtilities.cs           |
|     Vixen.Modules/Media/Audio/AudioFilters.cs             |
\*---------------------------------------------------------*/

#pragma once

#include <functional>
#include <string>
#include <vector>
#include "EffectBase.h"

namespace Seq
{
namespace AudioHelp
{

/*---------------------------------------------------------*\
| MeterColorTypes                                           |
\*---------------------------------------------------------*/
enum class MeterColorTypes { Linear = 0, Discrete = 1, Custom = 2 };

const std::vector<std::string>& MeterColorTypeNames();

/*---------------------------------------------------------*\
| AudioFilters (dspguide.com chapter 20 Chebyshev filters)  |
\*---------------------------------------------------------*/
struct FilterCoefs
{
    std::vector<double> A;
    std::vector<double> B;
};

struct AudioFilters
{
    static std::vector<double> HighPass(double freq, int sampleRate, const std::vector<double>& data);
    static std::vector<double> LowPass(double freq, int sampleRate, const std::vector<double>& data);
    static FilterCoefs generateCoefficients(double frequencyCutoff, bool highPass, double percentRipple, int numPoles);
};

/*---------------------------------------------------------*\
| AudioUtilities: mono samples -> meter-ballistics volume   |
| in dB, sampled by time relative to the effect start.      |
\*---------------------------------------------------------*/
class AudioUtilities
{
public:
    double  Gain         = 1;
    bool    Normalize    = true;
    int     AttackTime   = 300;
    int     DecayTime    = 1000;
    bool    LowPass      = false;
    double  LowPassFreq  = 100;
    bool    HighPass     = false;
    double  HighPassFreq = 0;
    double  TimeSpanMs   = 0;
    double  StartTimeMs  = 0;

    bool    AudioLoaded() const { return audioLoaded; }
    float   AudioSampleRate() const { return audioSampleRate; }
    double  VolumeFloor() const { return volumeFloor; }
    double  VolumeCeiling() const { return volumeCeiling; }

    /* ReloadAudio: false when the audio has no channels */
    bool    ReloadAudio(const AudioData& audio);
    void    RecalculateVolume();
    int     ClosestSample(int time) const;
    double  VolumeAtTime(int time) const;
    void    FreeMem();

private:
    bool                audioLoaded     = false;
    float               audioSampleRate = 0;
    double              volumeFloor     = 0;
    double              volumeCeiling   = 0;
    std::vector<double> audioChannel;
    std::vector<double> volume;
};

/*---------------------------------------------------------*\
| AudioPluginBase                                           |
\*---------------------------------------------------------*/
struct AudioSchemaOptions
{
    MeterColorTypes     defaultColorStyle = MeterColorTypes::Custom;
    ColorGradient       defaultGradient   = ColorGradient(Colors::White);
    Curve               defaultCurve      = Curve({{0, 0}, {100, 100}});
    bool                depthBrowsable    = true;

    /* hooks for effect specific properties, in Vixen's order */
    std::function<void(PropertySchema&)> responseSpeedFirst;   /* before Attack Time  */
    std::function<void(PropertySchema&)> colorLast;            /* after the gradient  */
};

/* Lime -> Yellow -> Red at 0, green%, red% (VerticalMeterData default) */
ColorGradient LinearMeterGradient(int greenPos, int redPos);

class AudioPluginEffect : public Effect
{
protected:
    void    BuildAudioSchema(PropertySchema& s, const AudioSchemaOptions& o);

    void    DoRender() override;
    virtual void RenderNode(const NodeId& node) = 0;

    /* Data accessors (Vixen Data.* values, not UI values) */
    int     DataRange() const;              /* 20 - Zoom slider */
    int     DataGain() const;               /* slider / 10      */
    int     DepthOfEffect() const;

    const ColorGradient& WorkingGradient() const { return workingGradient; }
    const Curve&         MeterIntensityCurve() const;
    Color   GetColorAt(double pos) const { return workingGradient.GetColorAt(pos); }

    /* Non discrete GenerateEffectIntents */
    void    GenerateEffectIntents(const NodeId& node, const ColorGradient& gradient, const Curve& level,
                                  double startPos, double endPos, double durationMs, double startTimeMs);

    AudioUtilities  Audio;

private:
    ColorGradient   workingGradient;
    void            UpdateColorGradient();
    std::vector<NodeId> GetNodesToRenderOn() const;
};

}
}
