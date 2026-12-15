/*---------------------------------------------------------*\
| AudioHelper.cpp                                           |
|                                                           |
|   Ported from Vixen 3 AudioPluginBase, AudioUtilities and |
|   AudioFilters (Copyright Vixen Team, BSD-style licence). |
\*---------------------------------------------------------*/

#include "AudioHelper.h"
#include <algorithm>
#include <cmath>
#include "Audio.h"

namespace Seq
{
namespace AudioHelp
{

const std::vector<std::string>& MeterColorTypeNames()
{
    static const std::vector<std::string> n = {"Linear", "Discrete", "Custom"};
    return n;
}

/*---------------------------------------------------------*\
| AudioFilters                                              |
\*---------------------------------------------------------*/
namespace
{
    int PolesFor(double fc)
    {
        if(fc <= .02) return 4;
        if(fc <= .05) return 6;
        if(fc <= .10) return 10;
        if(fc <= .25) return 18;
        if(fc <= .40) return 10;
        if(fc <= .45) return 6;
        return 4;
    }

    std::vector<double> ApplyFilter(const FilterCoefs& coefs, int numOfPoles, const std::vector<double>& data)
    {
        std::vector<double> paddedData(data.size() + 100, 0.0);
        std::vector<double> newData(data.size() + 100, 0.0);
        for(size_t i = 0; i < data.size(); i++)
        {
            paddedData[i + 50] = data[i];
        }

        /* Same (look-ahead) recursion as Vixen: "future" uses the input after i */
        for(int i = 20; i < (int)paddedData.size() - numOfPoles; i++)
        {
            double current = paddedData[i] * coefs.A[0];
            double future  = 0;
            double past    = 0;
            for(size_t x = 1; x < coefs.A.size(); x++)
            {
                future += paddedData[i + x] * coefs.A[x];
                past   += newData[i - x] * coefs.B[x - 1];
            }
            newData[i] = current + future + past;
        }

        std::vector<double> ret(data.size());
        for(size_t i = 0; i < data.size(); i++)
        {
            ret[i] = newData[50 + i];
            if(ret[i] > 1)  ret[i] = 1;
            if(ret[i] < -1) ret[i] = -1;
        }
        return ret;
    }
}

std::vector<double> AudioFilters::HighPass(double freq, int sampleRate, const std::vector<double>& data)
{
    double fc = freq / sampleRate;
    int numOfPoles = PolesFor(fc);
    FilterCoefs coefs = generateCoefficients(fc, true, 2, numOfPoles);
    return ApplyFilter(coefs, numOfPoles, data);
}

std::vector<double> AudioFilters::LowPass(double freq, int sampleRate, const std::vector<double>& data)
{
    double fc = freq / sampleRate;
    int numOfPoles = PolesFor(fc);
    FilterCoefs coefs = generateCoefficients(fc, false, 2, numOfPoles);
    return ApplyFilter(coefs, numOfPoles, data);
}

FilterCoefs AudioFilters::generateCoefficients(double frequencyCutoff, bool highPass, double percentRipple, int numPoles)
{
    double a[22], b[22], ta[22], tb[22];
    double a0, a1, a2, b1, b2;

    for(int i = 0; i < 22; i++) { a[i] = 0; b[i] = 0; ta[i] = 0; tb[i] = 0; }
    a[2] = 1;
    b[2] = 1;

    double k = 0;

    for(int p = 1; p <= (numPoles / 2); p++)
    {
        double rp = -std::cos(PI / (numPoles * 2) + (p - 1) * PI / numPoles);
        double ip =  std::sin(PI / (numPoles * 2) + (p - 1) * PI / numPoles);

        if(percentRipple != 0)
        {
            /* Warp from a circle to an ellipse */
            double es = std::sqrt(std::pow(100 / (100 - percentRipple), 2) - 1);
            double vx = (1.0 / numPoles) * std::log((1.0 / es) + std::sqrt((1.0 / std::pow(es, 2)) + 1));
            double kx = (1.0 / numPoles) * std::log((1.0 / es) + std::sqrt((1.0 / std::pow(es, 2)) - 1));
            kx = (std::exp(kx) + std::exp(-kx)) / 2;
            rp = rp * ((std::exp(vx) - std::exp(-vx)) / 2) / kx;
            ip = ip * ((std::exp(vx) + std::exp(-vx)) / 2) / kx;
        }

        /* s-domain to z-domain conversion */
        double t  = 2 * std::tan(.5);
        double w  = 2 * PI * frequencyCutoff;
        double m  = std::pow(rp, 2) + std::pow(ip, 2);
        double d  = 4 - 4 * rp * t + m * std::pow(t, 2);
        double x0 = std::pow(t, 2) / d;
        double x1 = 2 * std::pow(t, 2) / d;
        double x2 = std::pow(t, 2) / d;
        double y1 = (8 - 2 * m * std::pow(t, 2)) / d;
        double y2 = (-4 - 4 * rp * t - m * std::pow(t, 2)) / d;

        /* lp to lp or lp to hp transform */
        if(highPass)  k = -std::cos(w / 2 + .5) / std::cos(w / 2 - .5);
        if(!highPass) k =  std::sin(.5 - w / 2) / std::sin(.5 + w / 2);
        d  = 1 + y1 * k - y2 * std::pow(k, 2);
        a0 = (x0 - x1 * k + x2 * std::pow(k, 2)) / d;
        a1 = (-2 * x0 * k + x1 + x1 * std::pow(k, 2) - 2 * x2 * k) / d;
        a2 = (x0 * std::pow(k, 2) - x1 * k + x2) / d;
        b1 = (2 * k + y1 + y1 * std::pow(k, 2) - 2 * y2 * k) / d;
        b2 = (-(std::pow(k, 2)) - y1 * k + y2) / d;
        if(highPass) a1 = -a1;
        if(highPass) b1 = -b1;

        for(int i = 0; i < 22; i++)
        {
            ta[i] = a[i];
            tb[i] = b[i];
        }

        for(int i = 2; i < 22; i++)
        {
            a[i] = a0 * ta[i] + a1 * ta[i - 1] + a2 * ta[i - 2];
            b[i] = tb[i] - b1 * tb[i - 1] - b2 * tb[i - 2];
        }
    }

    b[2] = 0;
    for(int i = 0; i < 20; i++)
    {
        a[i] = a[i + 2];
        b[i] = -b[i + 2];
    }

    double sa = 0, sb = 0;
    for(int i = 0; i < 20; i++)
    {
        if(!highPass) sa += a[i];
        if(!highPass) sb += b[i];
        if(highPass)  sa += a[i] * std::pow(-1, i);
        if(highPass)  sb += b[i] * std::pow(-1, i);
    }

    double gain = sa / (1 - sb);
    for(int i = 0; i < 20; i++) a[i] = a[i] / gain;

    FilterCoefs ret;
    ret.A.assign(numPoles + 1, 0.0);
    ret.B.assign(numPoles, 0.0);
    for(int i = 0; i <= numPoles; i++) ret.A[i] = a[i];
    for(int i = 1; i <= numPoles; i++) ret.B[i - 1] = b[i];
    return ret;
}

/*---------------------------------------------------------*\
| AudioUtilities                                            |
\*---------------------------------------------------------*/
bool AudioUtilities::ReloadAudio(const AudioData& audio)
{
    if(audio.channels == 0) return false;
    audioSampleRate = (float)audio.sampleRate;

    /*-----------------------------------------------------*\
    | LoadAudioIntoMemory. Vixen asks the mono provider for |
    | rate * seconds * channels samples starting at the     |
    | interleaved position rate * start * channels, so for  |
    | stereo the buffer holds the effect's audio followed   |
    | by as much again of what comes after it (silence past |
    | the end of the file). Reproduced exactly, as it moves |
    | the normalisation ceiling.                            |
    \*-----------------------------------------------------*/
    int channels     = audio.channels;
    int startSample  = (int)(audioSampleRate * (StartTimeMs / 1000.0) * channels);
    int totalSamples = (int)(audioSampleRate * (TimeSpanMs / 1000.0) * channels);
    if(totalSamples <= 0)
    {
        audioLoaded = false;
        return true;
    }
    size_t startFrame = (size_t)std::max(0, startSample) / (size_t)channels;

    audioChannel.assign((size_t)totalSamples, 0.0);
    for(size_t i = 0; i < audioChannel.size(); i++)
    {
        size_t f = startFrame + i;
        if(f >= audio.mono.size()) break;
        audioChannel[i] = audio.mono[f];
    }

    if(LowPass)  audioChannel = AudioFilters::LowPass(LowPassFreq, audio.sampleRate, audioChannel);
    if(HighPass) audioChannel = AudioFilters::HighPass(HighPassFreq, audio.sampleRate, audioChannel);

    RecalculateVolume();
    audioLoaded = true;
    return true;
}

void AudioUtilities::RecalculateVolume()
{
    volume.assign(audioChannel.size(), 0.0);
    if(volume.empty()) return;

    volume[0] = 20.0 * std::log10(std::fabs(audioChannel[0] == 0 ? .0001 : audioChannel[0]));
    double maxAttack = 30.0 / ((double)AttackTime / 1000 * audioSampleRate);
    double maxDecay  = 30.0 / ((double)DecayTime / 1000 * audioSampleRate);
    double fastDecay = 30.0 / (10.0 / 1000 * audioSampleRate);
    size_t maxVolumeIndex = 0;
    size_t minVolumeIndex = 0;

    for(size_t i = 1; i < volume.size(); i++)
    {
        /* Rectify the signal and convert to dB */
        double newSample = 20.0 * std::log10(std::fabs(audioChannel[i] == 0 ? .0001 : audioChannel[i]));

        /* fastDecay converts the AC signal into a DC representation of the volume */
        if(volume[i - 1] > newSample)
        {
            if((volume[i - 1] - newSample) > fastDecay)
                newSample = volume[i - 1] - fastDecay;
        }
        volume[i] = newSample;

        if(volume[i - 1] < volume[i])
        {
            /* Going up */
            if((volume[i] - volume[i - 1]) > maxAttack)
                volume[i] = volume[i - 1] + maxAttack;
        }
        else
        {
            /* Going down (or nowhere) */
            if((volume[i - 1] - volume[i]) > maxDecay)
                volume[i] = volume[i - 1] - maxDecay;
        }
        if(volume[i] > volume[maxVolumeIndex]) maxVolumeIndex = i;
        if(volume[i] < volume[minVolumeIndex]) minVolumeIndex = i;
    }

    volumeFloor   = volume[minVolumeIndex];
    volumeCeiling = volume[maxVolumeIndex];

    if(Normalize)
    {
        for(double& v : volume) v = v + Gain + std::fabs(volumeCeiling);
    }
    else
    {
        for(double& v : volume) v = v + Gain;
    }
}

int AudioUtilities::ClosestSample(int time) const
{
    if(time < 0) return 0;
    if(time >= TimeSpanMs) return (int)volume.size() - 1;
    /* C#: int * float is a float product, then divided as double */
    float prod = (float)time * audioSampleRate;
    return (int)(prod / 1000.0);
}

double AudioUtilities::VolumeAtTime(int time) const
{
    if(!audioLoaded) return 0;
    int sample = ClosestSample(time);
    if(sample < 0 || sample >= (int)volume.size()) return 0;
    return volume[(size_t)sample];
}

void AudioUtilities::FreeMem()
{
    audioChannel.clear();
    audioChannel.shrink_to_fit();
    volume.clear();
    volume.shrink_to_fit();
    audioLoaded = false;
}

/*---------------------------------------------------------*\
| AudioPluginBase                                           |
\*---------------------------------------------------------*/
ColorGradient LinearMeterGradient(int greenPos, int redPos)
{
    ColorGradient g;
    g.SetColors({
        {Colors::Lime,   0.0,                                  0.5},
        {Colors::Yellow, (double)((float)greenPos / 100.0f),   0.5},
        {Colors::Red,    (double)((float)redPos / 100.0f),     0.5},
    });
    return g;
}

void AudioPluginEffect::BuildAudioSchema(PropertySchema& s, const AudioSchemaOptions& o)
{
    const std::string audioCat = "Audio Sensitivity Range";
    const std::string speedCat = "Response Speed";
    const std::string colorCat = "Color";

    /* Audio Sensitivity Range */
    s.Int("Gain", "Gain", audioCat, 0, 0, 200).description =
        "Boosts the volume (applied in whole decibels: the slider value divided by 10)";
    s.Bool("HighPass", "High Pass Filter", audioCat, false).description =
        "Passes frequencies above a given frequency";
    PropDesc& hpf = s.Int("HighPassFreq", "High Pass Frequency", audioCat, 500, 1, 24000);
    hpf.description = "Passes frequencies above this value";
    hpf.visible = [](const PropertyBag& b) { return b.B("HighPass"); };
    s.Bool("LowPass", "Low Pass Filter", audioCat, false).description =
        "Passes frequencies below a given frequency";
    PropDesc& lpf = s.Int("LowPassFreq", "Low Pass Frequency", audioCat, 100, 1, 24000);
    lpf.description = "Passes frequencies below this value";
    lpf.visible = [](const PropertyBag& b) { return b.B("LowPass"); };
    s.Bool("Normalize", "Normalize", audioCat, true).description =
        "Brings the peak volume of the selected audio range to the top of the meter";
    s.Int("Range", "Zoom", audioCat, 10, 0, 20).description =
        "The range of the volume levels displayed by the meter";

    /* Response Speed */
    if(o.responseSpeedFirst) o.responseSpeedFirst(s);
    s.Int("AttackTime", "Attack Time", speedCat, 50, 0, 300).description =
        "How quickly the meter initially reacts to a volume peak";
    s.Int("DecayTime", "Decay Time", speedCat, 1500, 0, 5000).description =
        "How quickly the meter falls from a volume peak";

    /* Color */
    s.Enum("MeterColorStyle", "Color Handling", colorCat, (int)o.defaultColorStyle, MeterColorTypeNames()).description =
        "Controls how the colour is handled (Linear and Discrete use a green/yellow/red meter gradient; Custom uses your own gradient)";
    PropDesc& gp = s.Int("GreenColorPosition", "Green Gradient Position", colorCat, 25, 1, 99);
    gp.description = "Controls the stop point for the colour in the gradient";
    gp.visible = [](const PropertyBag& b) { return b.I("MeterColorStyle") != (int)MeterColorTypes::Custom; };
    PropDesc& rp = s.Int("RedColorPosition", "Red Gradient Position", colorCat, 95, 1, 99);
    rp.description = "Controls the stop point for the colour in the gradient";
    rp.visible = [](const PropertyBag& b) { return b.I("MeterColorStyle") != (int)MeterColorTypes::Custom; };
    PropDesc& mg = s.Gradient("MeterColorGradient", "Custom Gradient", colorCat, o.defaultGradient);
    mg.description = "Colour";
    mg.visible = [](const PropertyBag& b) { return b.I("MeterColorStyle") == (int)MeterColorTypes::Custom; };
    if(o.colorLast) o.colorLast(s);

    /* Brightness */
    s.CurveP("MeterIntensityCurve", "Intensity", "Brightness", o.defaultCurve).description =
        "Controls the brightness of the effect";

    /* Depth */
    if(o.depthBrowsable)
    {
        s.Int("DepthOfEffect", "Levels Deep", "Depth", 0, 0, 64).description =
            "Indicates how many levels deep the effect should be grouped (0 = the target itself)";
    }
}

int AudioPluginEffect::DataRange() const
{
    return 20 - P->I("Range");
}

int AudioPluginEffect::DataGain() const
{
    return P->I("Gain") / 10;
}

int AudioPluginEffect::DepthOfEffect() const
{
    return P->Has("DepthOfEffect") ? P->I("DepthOfEffect") : 0;
}

const Curve& AudioPluginEffect::MeterIntensityCurve() const
{
    return P->Cv("MeterIntensityCurve");
}

void AudioPluginEffect::UpdateColorGradient()
{
    MeterColorTypes style = (MeterColorTypes)P->I("MeterColorStyle");
    int green = P->I("GreenColorPosition");
    int red   = P->I("RedColorPosition");
    switch(style)
    {
        case MeterColorTypes::Discrete:
        {
            float greenPos  = (float)green / 100;
            float yellowPos = (float)red / 100;
            ColorGradient g;
            g.SetColors({
                {Colors::Lime,   0.0,                0.5},
                {Colors::Lime,   (double)greenPos,   0.5},
                {Colors::Yellow, (double)greenPos,   0.5},
                {Colors::Yellow, (double)yellowPos,  0.5},
                {Colors::Red,    (double)yellowPos,  0.5},
                {Colors::Red,    1.0,                0.5},
            });
            workingGradient = g;
            break;
        }
        case MeterColorTypes::Linear:
            workingGradient = LinearMeterGradient(green, red);
            break;
        case MeterColorTypes::Custom:
        default:
            workingGradient = P->G("MeterColorGradient");
            break;
    }
}

std::vector<NodeId> AudioPluginEffect::GetNodesToRenderOn() const
{
    int depth = DepthOfEffect();

    /* TargetNodesChanged: a depth deeper than the target allows resets to 0 */
    if(!TargetNodes.empty() && depth > Tree->MaxChildDepth(TargetNodes.front())) depth = 0;

    std::vector<NodeId> renderNodes = TargetNodes;
    for(int i = 0; i < depth; i++)
    {
        std::vector<NodeId> next;
        for(const NodeId& n : renderNodes)
        {
            const ElementNode* e = Tree->Find(n);
            if(!e) continue;
            next.insert(next.end(), e->children.begin(), e->children.end());
        }
        renderNodes = next;
    }

    /* Too deep: fall back to the leaf elements */
    if(renderNodes.empty())
    {
        for(const NodeId& t : TargetNodes)
        {
            std::vector<NodeId> leaves = Tree->LeafNodes(t);
            renderNodes.insert(renderNodes.end(), leaves.begin(), leaves.end());
        }
    }
    return renderNodes;
}

void AudioPluginEffect::GenerateEffectIntents(const NodeId& node, const ColorGradient& gradient, const Curve& level,
                                              double startPos, double endPos, double durationMs, double startTimeMs)
{
    double startIntensity = level.GetValue(startPos * 100) / 100;
    double endIntensity   = level.GetValue(endPos * 100) / 100;
    if(startIntensity > 0 && endIntensity > 0)
    {
        AddIntent(node, startTimeMs, durationMs, gradient.GetColorAt(startPos), gradient.GetColorAt(endPos),
                  startIntensity, endIntensity);
    }
}

void AudioPluginEffect::DoRender()
{
    UpdateColorGradient();

    if(!Ctx->audio || Ctx->audio->channels == 0)
    {
        /* Vixen: "No audio available to render effect!" */
        return;
    }

    Audio = AudioUtilities();
    Audio.DecayTime    = P->I("DecayTime");
    Audio.AttackTime   = P->I("AttackTime");
    Audio.Gain         = DataGain();
    Audio.Normalize    = P->B("Normalize");
    Audio.LowPass      = P->B("LowPass");
    Audio.LowPassFreq  = P->I("LowPassFreq");
    Audio.HighPass     = P->B("HighPass");
    Audio.HighPassFreq = P->I("HighPassFreq");
    Audio.TimeSpanMs   = TimeSpanMs;
    Audio.StartTimeMs  = Ctx->startMs;
    Audio.ReloadAudio(*Ctx->audio);

    if(!Audio.AudioLoaded()) return;

    for(const NodeId& node : GetNodesToRenderOn())
    {
        if(Cancelled()) break;
        RenderNode(node);
    }

    Audio.FreeMem();
}

}
}
