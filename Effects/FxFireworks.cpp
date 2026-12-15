/*---------------------------------------------------------*\
| Fireworks                                                 |
|   Ported from Vixen 3 Fireworks module (Fireworks.cs,     |
|   FireworksData.cs, RgbFireworks.cs) together with the    |
|   AudioUtilities / AudioFilters volume follower it uses   |
|   for audio-triggered explosions.                         |
|                                                           |
|   Copyright Vixen Team, BSD-style licence; see            |
|   THIRD_PARTY_NOTICES.md.                                 |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include "Audio.h"
#include <algorithm>
#include <climits>
#include <cmath>

namespace Seq
{

namespace
{

enum class FireworksSource { None = 0, MarkCollection = 1, Audio = 2 };
enum class FireworksColorType { Standard = 0, RainBow = 1, Range = 2, Palette = 3, Random = 4 };

/*---------------------------------------------------------*\
| RgbFireworks particle                                     |
\*---------------------------------------------------------*/
struct RgbFirework
{
    float   X = 0;
    float   Y = 0;
    float   Dx = 0;
    float   Dy = 0;
    float   Vel = 0;
    float   Angle = 0;
    bool    Active = false;
    int     Cycles = 0;
    int     ColorLocation = 0;
    int     StartPeriod = -1;
    HSV     Hsv;

    void Reset(Random& rnd, int x, int y, bool active, float velocity, const HSV& hsv, int start, int colorLocation)
    {
        X = (float)x;
        Y = (float)y;
        /* (Rand() - int.MaxValue / 2) is int; * float velocity; / int */
        const int half = INT_MAX / 2;
        Vel   = (float)(rnd.Next() - half) * velocity / (float)half;
        Angle = (float)(2 * PI * rnd.Next() / INT_MAX);
        /* C# Math.Cos/Sin take double: keep double precision */
        Dx    = (float)(Vel * std::cos((double)Angle));
        Dy    = (float)(Vel * std::sin((double)Angle));
        Active = active;
        Cycles = 0;
        Hsv = hsv;
        ColorLocation = colorLocation;
        StartPeriod = start;
    }
};

/*---------------------------------------------------------*\
| AudioFilters (dspguide.com chapter 20 Chebyshev)          |
\*---------------------------------------------------------*/
struct FilterCoefs
{
    std::vector<double> A;
    std::vector<double> B;
};

FilterCoefs GenerateCoefficients(double frequencyCutoff, bool highPass, double percentRipple, int numPoles)
{
    double a[22] = {0}, b[22] = {0}, ta[22], tb[22];
    double a0, a1, a2, b1, b2;
    a[2] = 1;
    b[2] = 1;
    double k = 0;

    for(int p = 1; p <= numPoles / 2; p++)
    {
        double rp = -std::cos(PI / (numPoles * 2) + (p - 1) * PI / numPoles);
        double ip =  std::sin(PI / (numPoles * 2) + (p - 1) * PI / numPoles);

        if(percentRipple != 0)
        {
            double es = std::sqrt(std::pow(100 / (100 - percentRipple), 2) - 1);
            double vx = (1.0 / numPoles) * std::log((1.0 / es) + std::sqrt((1.0 / std::pow(es, 2)) + 1));
            double kx = (1.0 / numPoles) * std::log((1.0 / es) + std::sqrt((1.0 / std::pow(es, 2)) - 1));
            kx = (std::exp(kx) + std::exp(-kx)) / 2;
            rp = rp * ((std::exp(vx) - std::exp(-vx)) / 2) / kx;
            ip = ip * ((std::exp(vx) + std::exp(-vx)) / 2) / kx;
        }

        double t  = 2 * std::tan(.5);
        double w  = 2 * PI * frequencyCutoff;
        double m  = std::pow(rp, 2) + std::pow(ip, 2);
        double d  = 4 - 4 * rp * t + m * std::pow(t, 2);
        double x0 = std::pow(t, 2) / d;
        double x1 = 2 * std::pow(t, 2) / d;
        double x2 = std::pow(t, 2) / d;
        double y1 = (8 - 2 * m * std::pow(t, 2)) / d;
        double y2 = (-4 - 4 * rp * t - m * std::pow(t, 2)) / d;

        if(highPass)  k = -std::cos(w / 2 + .5) / std::cos(w / 2 - .5);
        if(!highPass) k = std::sin(.5 - w / 2) / std::sin(.5 + w / 2);
        d  = 1 + y1 * k - y2 * std::pow(k, 2);
        a0 = (x0 - x1 * k + x2 * std::pow(k, 2)) / d;
        a1 = (-2 * x0 * k + x1 + x1 * std::pow(k, 2) - 2 * x2 * k) / d;
        a2 = (x0 * std::pow(k, 2) - x1 * k + x2) / d;
        b1 = (2 * k + y1 + y1 * std::pow(k, 2) - 2 * y2 * k) / d;
        b2 = (-(std::pow(k, 2)) - y1 * k + y2) / d;
        if(highPass) a1 = -a1;
        if(highPass) b1 = -b1;

        for(int i = 0; i < 22; i++) { ta[i] = a[i]; tb[i] = b[i]; }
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

std::vector<double> ApplyFilter(double freq, int sampleRate, const std::vector<double>& data, bool highPass)
{
    double fc = freq / sampleRate;
    int numOfPoles;
    if(fc <= .02)      numOfPoles = 4;
    else if(fc <= .05) numOfPoles = 6;
    else if(fc <= .10) numOfPoles = 10;
    else if(fc <= .25) numOfPoles = 18;
    else if(fc <= .40) numOfPoles = 10;
    else if(fc <= .45) numOfPoles = 6;
    else               numOfPoles = 4;

    FilterCoefs coefs = GenerateCoefficients(fc, highPass, 2, numOfPoles);

    std::vector<double> padded(data.size() + 100, 0.0);
    std::vector<double> newData(data.size() + 100, 0.0);
    for(size_t i = 0; i < data.size(); i++) padded[i + 50] = data[i];

    for(int i = 20; i < (int)padded.size() - numOfPoles; i++)
    {
        double current = padded[i] * coefs.A[0];
        double future = 0;
        double past = 0;
        for(size_t x = 1; x < coefs.A.size(); x++)
        {
            future += padded[i + x] * coefs.A[x];
            past   += newData[i - x] * coefs.B[x - 1];
        }
        newData[i] = current + future + past;
    }

    std::vector<double> ret(data.size());
    for(size_t i = 0; i < data.size(); i++)
    {
        ret[i] = std::clamp(newData[50 + i], -1.0, 1.0);
    }
    return ret;
}

/*---------------------------------------------------------*\
| AudioUtilities: volume envelope with meter ballistics     |
\*---------------------------------------------------------*/
class AudioVolume
{
public:
    double  Gain = 1;
    int     AttackTime = 300;
    int     DecayTime = 1000;
    bool    Normalize = true;
    bool    LowPass = false;
    double  LowPassFreq = 100;
    bool    HighPass = false;
    double  HighPassFreq = 0;
    double  StartMs = 0;
    double  SpanMs = 0;

    bool    Loaded() const { return loaded; }

    void Load(const AudioData& audio)
    {
        if(audio.channels == 0 || audio.sampleRate <= 0) return;
        rate = (float)audio.sampleRate;
        int ch = audio.channels;

        /*-------------------------------------------------*\
        | Vixen reads (rate * span * channels) mono samples |
        | starting at the interleaved sample position, so   |
        | the buffer runs past the end of the effect.       |
        \*-------------------------------------------------*/
        long long startSample  = (long long)(rate * (StartMs / 1000.0) * ch);
        long long totalSamples = (long long)(rate * (SpanMs / 1000.0) * ch);
        long long startFrame   = startSample / ch;
        if(totalSamples <= 0) return;

        std::vector<double> channel((size_t)totalSamples, 0.0);
        for(long long i = 0; i < totalSamples; i++)
        {
            long long src = startFrame + i;
            if(src < 0 || src >= (long long)audio.mono.size()) break;
            channel[(size_t)i] = audio.mono[(size_t)src];
        }

        if(LowPass)  channel = ApplyFilter(LowPassFreq,  (int)rate, channel, false);
        if(HighPass) channel = ApplyFilter(HighPassFreq, (int)rate, channel, true);

        Recalculate(channel);
        loaded = true;
    }

    double VolumeAtTime(int time) const
    {
        if(!loaded) return 0;
        int sample;
        if(time < 0)                    sample = 0;
        else if(time >= SpanMs)         sample = (int)volume.size() - 1;
        else                            sample = (int)(time * rate / 1000.0);
        if(sample < 0 || sample >= (int)volume.size()) return 0;
        return volume[(size_t)sample];
    }

private:
    bool                loaded = false;
    float               rate = 44100;
    std::vector<double> volume;

    static double Db(double s)
    {
        return 20.0 * std::log10(std::fabs(s == 0 ? .0001 : s));
    }

    void Recalculate(const std::vector<double>& ch)
    {
        volume.assign(ch.size(), 0.0);
        if(ch.empty()) return;
        volume[0] = Db(ch[0]);
        double maxAttack = 30.0 / ((double)AttackTime / 1000 * rate);
        double maxDecay  = 30.0 / ((double)DecayTime / 1000 * rate);
        double fastDecay = 30.0 / (10.0 / 1000 * rate);
        size_t maxIdx = 0;

        for(size_t i = 1; i < volume.size(); i++)
        {
            double newSample = Db(ch[i]);
            if(volume[i - 1] > newSample)
            {
                if((volume[i - 1] - newSample) > fastDecay) newSample = volume[i - 1] - fastDecay;
            }
            volume[i] = newSample;

            if(volume[i - 1] < volume[i])
            {
                if((volume[i] - volume[i - 1]) > maxAttack) volume[i] = volume[i - 1] + maxAttack;
            }
            else
            {
                if((volume[i - 1] - volume[i]) > maxDecay) volume[i] = volume[i - 1] - maxDecay;
            }
            if(volume[i] > volume[maxIdx]) maxIdx = i;
        }

        double ceiling = volume[maxIdx];
        if(Normalize)
        {
            for(double& v : volume) v = v + Gain + std::fabs(ceiling);
        }
        else
        {
            for(double& v : volume) v = v + Gain;
        }
    }
};

}

/*---------------------------------------------------------*\
| Effect                                                    |
\*---------------------------------------------------------*/
class FxFireworks : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        auto src = [](const PropertyBag& b) { return (FireworksSource)b.I("FireworksSource"); };

        /* Config */
        s.Enum("FireworksSource", "Fireworks Source", "Config", 0,
               {"Standard - Random Explosions", "Mark Collection", "Audio"}).description =
            "The source used to trigger firework bursts.";

        PropDesc& mc = s.MarkCollection("MarkCollectionId", "Mark Collection", "Config");
        mc.description = "Mark collection that the explosions align to.";
        mc.visible = [src](const PropertyBag& b) { return src(b) == FireworksSource::MarkCollection; };

        PropDesc& ex = s.Int("Explosions", "Explosions", "Config", 10, 0, 100);
        ex.description = "Explosions";
        ex.visible = [src](const PropertyBag& b) { return src(b) == FireworksSource::None; };

        PropDesc& es = s.Int("ExplosionSensitivity", "Explosion Sensitivity", "Config", 5, 0, 10);
        es.description = "Varies the explosion sensitivity";
        es.visible = [src](const PropertyBag& b) { return src(b) == FireworksSource::Audio; };

        s.Bool("RandomVelocity", "Random Velocity", "Config", false).description = "Random Velocity";

        PropDesc& vel = s.Int("Velocity", "Velocity", "Config", 5, 0, 10);
        vel.description = "Velocity";
        vel.visible = [](const PropertyBag& b) { return !b.B("RandomVelocity"); };

        PropDesc& minV = s.Int("MinVelocity", "Min Velocity", "Config", 1, 0, 10);
        minV.description = "Min Velocity";
        minV.visible = [](const PropertyBag& b) { return b.B("RandomVelocity"); };

        PropDesc& maxV = s.Int("MaxVelocity", "Max Velocity", "Config", 10, 0, 10);
        maxV.description = "Max Velocity";
        maxV.visible = [](const PropertyBag& b) { return b.B("RandomVelocity"); };

        s.Bool("RandomParticles", "Random Particles", "Config", true).description = "Random Particles";

        PropDesc& par = s.Int("Particles", "Particles", "Config", 40, 0, 100);
        par.description = "Particles";
        par.visible = [](const PropertyBag& b) { return !b.B("RandomParticles"); };

        PropDesc& minP = s.Int("MinParticles", "Min Particles", "Config", 10, 0, 100);
        minP.description = "Min Particles";
        minP.visible = [](const PropertyBag& b) { return b.B("RandomParticles"); };

        PropDesc& maxP = s.Int("MaxParticles", "Max Particles", "Config", 50, 0, 100);
        maxP.description = "Max Particles";
        maxP.visible = [](const PropertyBag& b) { return b.B("RandomParticles"); };

        s.Int("ParticalFade", "Particle Fade", "Config", 50, 0, 100).description = "Particle Fade";

        /* Audio */
        auto isAudio = [src](const PropertyBag& b) { return src(b) == FireworksSource::Audio; };

        PropDesc& sens = s.Int("Sensitivity", "Volume Sensitivity", "Audio", -70, -200, 0);
        sens.description = "The range of the volume levels displayed by the effect";
        sens.visible = isAudio;

        PropDesc& gain = s.Int("Gain", "Gain", "Audio", 0, 0, 200);
        gain.description = "Boosts the volume";
        gain.visible = isAudio;

        PropDesc& hp = s.Bool("HighPass", "High Pass Filter", "Audio", false);
        hp.description = "Ignores frequencies below a given frequency";
        hp.visible = isAudio;

        PropDesc& hpf = s.Int("HighPassFreq", "High Pass Frequency", "Audio", 500, 0, 100000);
        hpf.description = "Ignore frequencies below this value";
        /* Vixen's UpdateLowHighPassAttributes runs last and sets the */
        /* frequency visibility from the filter toggle alone.        */
        hpf.visible = [](const PropertyBag& b) { return b.B("HighPass"); };

        PropDesc& lp = s.Bool("LowPass", "Low Pass Filter", "Audio", false);
        lp.description = "Ignores frequencies above a given frequency";
        lp.visible = isAudio;

        PropDesc& lpf = s.Int("LowPassFreq", "Low Pass Frequency", "Audio", 1000, 0, 100000);
        lpf.description = "Ignore frequencies above this value";
        lpf.visible = [](const PropertyBag& b) { return b.B("LowPass"); };

        PropDesc& norm = s.Bool("Normalize", "Normalise", "Audio", true);
        norm.description = "Brings the peak volume of the selected audio range to the top of the effect";
        norm.visible = isAudio;

        PropDesc& att = s.Int("AttackTime", "Attack Time", "Audio", 52, 0, 300);
        att.description = "How quickly the effect initially reacts to a volume peak";
        att.visible = isAudio;

        PropDesc& dec = s.Int("DecayTime", "Decay Time", "Audio", 1500, 1, 5000);
        dec.description = "How quickly the effect falls from a volume peak";
        dec.visible = isAudio;

        /* Color */
        s.Enum("ColorType", "Color Type", "Color", 0,
               {"Standard Bursts", "RainBow Particles", "Range Particles", "Palette Particles", "Random Bursts"})
            .description = "Color Type";

        PropDesc& cg = s.GradientList("ColorGradients", "Colors", "Color",
                                      {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)});
        cg.description = "Colours";
        cg.visible = [](const PropertyBag& b)
        {
            FireworksColorType t = (FireworksColorType)b.I("ColorType");
            return t != FireworksColorType::RainBow && t != FireworksColorType::Random;
        };

        /* Brightness */
        s.CurveP("LevelCurve", "Brightness", "Brightness", Curve(Curve::Type::Flat100)).description = "Brightness";
    }

protected:
    void SetupRender() override
    {
        source      = (FireworksSource)P->I("FireworksSource");
        colorType   = (FireworksColorType)P->I("ColorType");
        gradients   = P->GL("ColorGradients");
        levelCurve  = P->Cv("LevelCurve");
        particalFadeProp = P->I("ParticalFade");

        int x25 = (int)(BufferWi * 0.25);
        int x75 = (int)(BufferWi * 0.75);
        int y25 = (int)(BufferHt * 0.25);
        int y75 = (int)(BufferHt * 0.75);

        bool randomParticles = P->B("RandomParticles");
        int  maxParticles    = P->I("MaxParticles");
        int  particles       = P->I("Particles");

        std::vector<int> explosions;
        switch(source)
        {
            case FireworksSource::Audio:
            {
                AudioVolume au;
                au.StartMs      = Ctx->startMs;
                au.SpanMs       = TimeSpanMs;
                au.Gain         = P->I("Gain") / 10;    /* Vixen stores Gain / 10 as int */
                au.HighPass     = P->B("HighPass");
                au.HighPassFreq = P->I("HighPassFreq");
                au.LowPass      = P->B("LowPass");
                au.LowPassFreq  = P->I("LowPassFreq");
                au.Normalize    = P->B("Normalize");
                au.AttackTime   = P->I("AttackTime");
                au.DecayTime    = P->I("DecayTime");
                if(Ctx->audio) au.Load(*Ctx->audio);

                if(au.Loaded())
                {
                    int sensitivity = P->I("Sensitivity");
                    int explosionSensitivity = P->I("ExplosionSensitivity");
                    for(int i = 0; i < (int)(TimeSpanMs / Spacing); i++)
                    {
                        double currentValue = au.VolumeAtTime(i * Spacing);
                        if(currentValue > ((double)sensitivity / 10))
                        {
                            /* Vixen frames are 50 ms; convert to our frame */
                            explosions.push_back((int)((double)i * Spacing / FrameTime));
                            i += explosionSensitivity;
                        }
                    }
                }
                maxFlakes = randomParticles ? (int)explosions.size() * maxParticles : (int)explosions.size() * particles;
                InitFireworksBuffer();
                for(int x = 0; x < (int)explosions.size(); x++)
                {
                    explosion = x;
                    CreateExplosions(explosions[x], x75, x25, y75, y25);
                }
                explosion = (int)explosions.size();
                break;
            }
            case FireworksSource::MarkCollection:
            {
                for(double ms : MarkStarts())
                {
                    explosions.push_back((int)((ms - Ctx->startMs) / FrameTime));
                }
                maxFlakes = randomParticles ? (int)explosions.size() * maxParticles : (int)explosions.size() * particles;
                InitFireworksBuffer();
                for(int x = 0; x < (int)explosions.size(); x++)
                {
                    explosion = x;
                    CreateExplosions(explosions[x], x75, x25, y75, y25);
                }
                explosion = (int)explosions.size();
                break;
            }
            default:
            {
                int n = P->I("Explosions");
                maxFlakes = randomParticles ? n * maxParticles : n * particles;
                InitFireworksBuffer();
                for(int x = 0; x < n; x++)
                {
                    explosion = x;
                    CreateExplosions(0, x75, x25, y75, y25);
                }
                explosion = n;
                break;
            }
        }
    }

    void CleanUpRender() override
    {
        bursts.clear();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        if(StringCount == 1) return;

        double pos = GetEffectTimeIntervalPosition(frame);
        double level = levelCurve.GetValue(pos * 100) / 100;
        double particalFade = particalFadeProp * 10.0;
        int colorcnt = (int)gradients.size();

        for(int i = 0; i < maxFlakes; i++)
        {
            RgbFirework& f = bursts[(size_t)i];
            if(f.StartPeriod == frame) f.Active = true;

            if(f.Active)
            {
                f.X += f.Dx;
                /* C# int multiply wraps on overflow (unchecked) */
                int cyclesSq = (int)((unsigned int)f.Cycles * (unsigned int)f.Cycles);
                f.Y += (float)(-f.Dy - cyclesSq / 10000000.0);
                f.Cycles += 20;
                if(f.Cycles >= maxFlakes)
                {
                    f.Active = false;
                    continue;
                }
                if(f.Y >= BufferHt || f.Y < 0 || f.X < 0 || f.X >= BufferWi)
                {
                    f.Active = false;
                }
            }
        }

        for(int i = 0; i < maxFlakes; i++)
        {
            RgbFirework& f = bursts[(size_t)i];
            if(!f.Active) continue;

            float v = (float)((particalFade - f.Cycles) / particalFade);
            if(v < 0) v = 0.0f;
            switch(colorType)
            {
                case FireworksColorType::Range:
                    if(colorcnt > 0)
                    {
                        HSV a = HSV::FromRGB(gradients[(size_t)(Rand.Next() % colorcnt)].GetColorAt(pos));
                        HSV b = HSV::FromRGB(gradients[(size_t)(Rand.Next() % colorcnt)].GetColorAt(pos));
                        f.Hsv = SetRangeColor(a, b);
                    }
                    break;
                case FireworksColorType::Palette:
                    if(colorcnt > 0)
                    {
                        f.Hsv = HSV::FromRGB(gradients[(size_t)(Rand.Next() % colorcnt)].GetColorAt(pos));
                    }
                    break;
                case FireworksColorType::RainBow:
                    f.Hsv.H = Rand.Next() % 1000 / 1000.0f;
                    f.Hsv.S = 1.0f;
                    f.Hsv.V = 1.0f;
                    break;
                case FireworksColorType::Standard:
                    if(f.ColorLocation >= 0 && f.ColorLocation < colorcnt)
                    {
                        f.Hsv = HSV::FromRGB(gradients[(size_t)f.ColorLocation].GetColorAt(pos));
                    }
                    break;
                default:
                    break;
            }
            HSV hsv = f.Hsv;
            hsv.V = v * level;
            frameBuffer.SetPixel((int)f.X, (int)f.Y, hsv);
        }
    }

private:
    static constexpr int Spacing = 50;

    FireworksSource             source = FireworksSource::None;
    FireworksColorType          colorType = FireworksColorType::Standard;
    std::vector<ColorGradient>  gradients;
    Curve                       levelCurve;
    int                         particalFadeProp = 50;
    std::vector<RgbFirework>    bursts;
    int                         maxFlakes = 0;
    int                         explosion = 0;

    /*-----------------------------------------------------*\
    | MarkCollection.MarksInclusiveOfTime(start, end), with |
    | Vixen's first-collection fallback when none is set.   |
    \*-----------------------------------------------------*/
    std::vector<double> MarkStarts() const
    {
        std::vector<double> out;
        const MarkCollection* mc = Ctx->FindMarks(P->S("MarkCollectionId"));
        if(!mc && P->S("MarkCollectionId").empty() && !Ctx->marks.empty()) mc = &Ctx->marks.front();
        if(!mc) return out;

        std::vector<Mark> marks = mc->marks;
        std::sort(marks.begin(), marks.end(), [](const Mark& a, const Mark& b) { return a.startMs < b.startMs; });
        double start = Ctx->startMs;
        double end   = Ctx->startMs + TimeSpanMs;
        for(const Mark& m : marks)
        {
            if(m.startMs + m.durationMs < start) continue;
            if(m.startMs > end) break;
            out.push_back(m.startMs);
        }
        return out;
    }

    void InitFireworksBuffer()
    {
        bursts.assign((size_t)std::max(maxFlakes, 0), RgbFirework());
        for(RgbFirework& f : bursts)
        {
            f.Active = false;
            f.StartPeriod = -1;     /* no false firework at pixel 0,0 on frame 0 */
        }
    }

    void CreateExplosions(int ii, int x75, int x25, int y75, int y25)
    {
        HSV hsv;
        if(colorType == FireworksColorType::Random)
        {
            hsv.H = Rand.Next() % 1000 / 1000.0f;
            hsv.S = 1.0f;
            hsv.V = 1.0f;
        }
        int start = source != FireworksSource::None ? ii : (int)(Rand.NextDouble() * GetNumberFrames());

        int startX, startY;
        if((x75 - x25) > 0) startX = x25 + Rand.Next() % (x75 - x25);
        else                startX = 0;
        if((y75 - y25) > 0) startY = y25 + Rand.Next() % (y75 - y25);
        else                startY = 0;

        int colorLocation = gradients.empty() ? 0 : Rand.Next() % (int)gradients.size();

        bool randomParticlesOn = P->B("RandomParticles");
        int  randomParticles   = randomParticlesOn ? Rand.Next(MinOf("MinParticles", "MaxParticles"), P->I("MaxParticles")) : P->I("Particles");

        bool randomVelocity = P->B("RandomVelocity");
        int  minVelocity    = MinOf("MinVelocity", "MaxVelocity");
        for(int i = 0; i < randomParticles; i++)
        {
            int velocity = randomVelocity ? Rand.Next(minVelocity, P->I("MaxVelocity")) : P->I("Velocity");
            int idx = explosion * randomParticles + i;
            if(idx < 0 || idx >= (int)bursts.size()) continue;
            bursts[(size_t)idx].Reset(Rand, startX, startY, false, (float)velocity, hsv, start, colorLocation);
        }
    }

    /*-----------------------------------------------------*\
    | Vixen's Min setters force Min = Max - 1 whenever Min  |
    | would reach Max, and the Max setters keep Max >= Min, |
    | so Min <= Max always holds. The property bag does not |
    | enforce this, so apply the Min setter rule here.      |
    \*-----------------------------------------------------*/
    int MinOf(const char* minKey, const char* maxKey) const
    {
        int mn = P->I(minKey);
        int mx = P->I(maxKey);
        return mn > mx ? mx - 1 : mn;
    }

    /* Random number between two colour components */
    float RandomRange(float num1, float num2)
    {
        double hi, lo;
        if(num1 < num2) { lo = num1; hi = num2; }
        else            { lo = num2; hi = num1; }
        return (float)(Rand.NextDouble() * (hi - lo) + lo);
    }

    HSV SetRangeColor(const HSV& hsv1, const HSV& hsv2)
    {
        float h = RandomRange((float)hsv1.H, (float)hsv2.H);
        float s = RandomRange((float)hsv1.S, (float)hsv2.S);
        return HSV(h, s, 1.0f);
    }
};

SEQ_REGISTER_EFFECT(FxFireworks, "Fireworks", "Fireworks", "Pixel Lighting", 255, 140, 60,
                    "Applies a fireworks-like effect to pixel elements.")

}
