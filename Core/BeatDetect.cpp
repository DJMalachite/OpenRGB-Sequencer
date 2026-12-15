#include "BeatDetect.h"
#include <algorithm>
#include <cmath>
#include <complex>

namespace Seq
{

static constexpr int kWin = 1024;
static constexpr int kHop = 512;

static void FFT(std::vector<std::complex<float>>& a)
{
    const size_t n = a.size();
    for(size_t i = 1, j = 0; i < n; i++)
    {
        size_t bit = n >> 1;
        for(; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if(i < j) std::swap(a[i], a[j]);
    }
    for(size_t len = 2; len <= n; len <<= 1)
    {
        float ang = -2.0f * 3.14159265358979f / (float)len;
        std::complex<float> wl(std::cos(ang), std::sin(ang));
        for(size_t i = 0; i < n; i += len)
        {
            std::complex<float> w(1);
            for(size_t j = 0; j < len / 2; j++)
            {
                std::complex<float> u = a[i + j], v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

/* Half-wave rectified spectral flux on a log-magnitude spectrum, one value per hop */
static std::vector<float> SpectralFlux(const AudioData& a, double lowHz, double highHz)
{
    std::vector<float> flux;
    if(a.mono.size() < (size_t)kWin || a.sampleRate <= 0) return flux;
    size_t hops = (a.mono.size() - kWin) / kHop + 1;
    flux.resize(hops, 0.0f);
    std::vector<float> window(kWin);
    for(int i = 0; i < kWin; i++) window[i] = 0.5f - 0.5f * std::cos(2.0f * 3.14159265f * i / (kWin - 1));
    int b0 = lowHz > 0 ? (int)(lowHz * kWin / a.sampleRate) : 1;
    int b1 = highHz > 0 ? (int)(highHz * kWin / a.sampleRate) : kWin / 2;
    b0 = std::clamp(b0, 1, kWin / 2);
    b1 = std::clamp(b1, b0 + 1, kWin / 2);
    std::vector<float> prev(kWin / 2, 0.0f);
    std::vector<std::complex<float>> buf(kWin);
    for(size_t h = 0; h < hops; h++)
    {
        const float* s = a.mono.data() + h * kHop;
        for(int i = 0; i < kWin; i++) buf[i] = std::complex<float>(s[i] * window[i], 0);
        FFT(buf);
        float sum = 0;
        for(int k = b0; k < b1; k++)
        {
            float m = std::log1p(10.0f * std::abs(buf[k]));
            float d = m - prev[k];
            if(d > 0) sum += d;
            prev[k] = m;
        }
        flux[h] = sum;
    }
    /* normalise */
    float mx = *std::max_element(flux.begin(), flux.end());
    if(mx > 0) for(float& f : flux) f /= mx;
    return flux;
}

static double HopMs(const AudioData& a)
{
    return kHop * 1000.0 / a.sampleRate;
}

std::vector<double> DetectOnsets(const AudioData& a, const OnsetOptions& o)
{
    std::vector<double> out;
    std::vector<float> flux = SpectralFlux(a, o.lowHz, o.highHz);
    if(flux.empty()) return out;
    double hopMs = HopMs(a);
    int w = std::max(1, (int)(150.0 / hopMs));         /* local window ±150 ms */
    double k = 1.0 + (1.0 - std::clamp(o.sensitivity, 0.0, 1.0)) * 1.5;
    double floorV = 0.02 + (1.0 - o.sensitivity) * 0.1;
    double last = -1e9;
    for(int i = 0; i < (int)flux.size(); i++)
    {
        int lo = std::max(0, i - w), hi = std::min((int)flux.size() - 1, i + w);
        double mean = 0;
        bool isMax = true;
        for(int j = lo; j <= hi; j++)
        {
            mean += flux[j];
            if(flux[j] > flux[i]) isMax = false;
        }
        mean /= (hi - lo + 1);
        if(!isMax || flux[i] < mean * k || flux[i] < floorV) continue;
        double t = i * hopMs + kWin * 500.0 / a.sampleRate;    /* centre of window */
        if(t - last < o.minGapMs) continue;
        out.push_back(t);
        last = t;
    }
    return out;
}

BeatResult DetectBeats(const AudioData& a, double minBpm, double maxBpm, int beatsPerBar)
{
    BeatResult r;
    std::vector<float> flux = SpectralFlux(a, 0, 0);
    if(flux.size() < 64) return r;
    double hopMs = HopMs(a);

    /* remove the local mean so autocorrelation sees periodicity, not loudness */
    std::vector<float> env(flux.size());
    int w = std::max(1, (int)(500.0 / hopMs));
    for(size_t i = 0; i < flux.size(); i++)
    {
        int lo = std::max(0, (int)i - w), hi = std::min((int)flux.size() - 1, (int)i + w);
        double m = 0;
        for(int j = lo; j <= hi; j++) m += flux[j];
        m /= (hi - lo + 1);
        env[i] = std::max(0.0f, flux[i] - (float)m);
    }

    minBpm = std::max(30.0, minBpm);
    maxBpm = std::max(minBpm + 1, maxBpm);
    int lagMin = std::max(1, (int)(60000.0 / maxBpm / hopMs));
    int lagMax = std::min((int)env.size() / 2, (int)(60000.0 / minBpm / hopMs) + 1);
    double bestScore = -1;
    double bestLag = 0;
    std::vector<double> ac(lagMax + 2, 0.0);
    for(int lag = lagMin; lag <= lagMax; lag++)
    {
        double s = 0;
        for(size_t i = lag; i < env.size(); i++) s += env[i] * env[i - lag];
        ac[lag] = s / (env.size() - lag);
    }
    for(int lag = lagMin + 1; lag < lagMax; lag++)
    {
        /* weight towards ~120 BPM like a perceptual tempo prior */
        double bpm = 60000.0 / (lag * hopMs);
        double prior = std::exp(-0.5 * std::pow(std::log2(bpm / 120.0) / 1.0, 2));
        double s = ac[lag] * prior;
        if(s > bestScore && ac[lag] >= ac[lag - 1] && ac[lag] >= ac[lag + 1])
        {
            bestScore = s;
            /* parabolic interpolation for a sub-hop period */
            double y0 = ac[lag - 1], y1 = ac[lag], y2 = ac[lag + 1];
            double den = y0 - 2 * y1 + y2;
            bestLag = lag + (den != 0 ? 0.5 * (y0 - y2) / den : 0.0);
        }
    }
    if(bestLag <= 0) return r;
    double periodMs = bestLag * hopMs;
    r.bpm = 60000.0 / periodMs;

    /* phase: pick the offset whose comb collects the most flux */
    int periodHops = std::max(1, (int)std::lround(bestLag));
    double bestPhase = 0, bestSum = -1;
    for(int ph = 0; ph < periodHops; ph++)
    {
        double s = 0;
        for(double t = ph; t < env.size(); t += bestLag) s += env[(size_t)t];
        if(s > bestSum)
        {
            bestSum = s;
            bestPhase = ph;
        }
    }
    r.phaseMs = bestPhase * hopMs + kWin * 500.0 / a.sampleRate;
    r.beats = BeatGrid(r.bpm, r.phaseMs, 0, a.DurationMs(), 1);

    /* bars: choose the beat offset in the bar with the strongest flux */
    beatsPerBar = std::max(1, beatsPerBar);
    std::vector<double> barScore(beatsPerBar, 0.0);
    for(size_t i = 0; i < r.beats.size(); i++)
    {
        size_t h = (size_t)(r.beats[i] / hopMs);
        if(h < flux.size()) barScore[i % beatsPerBar] += flux[h];
    }
    int barOff = (int)(std::max_element(barScore.begin(), barScore.end()) - barScore.begin());
    for(size_t i = barOff; i < r.beats.size(); i += beatsPerBar) r.bars.push_back(r.beats[i]);
    return r;
}

std::vector<double> BeatGrid(double bpm, double phaseMs, double fromMs, double toMs, int every)
{
    std::vector<double> out;
    if(bpm <= 0) return out;
    double period = 60000.0 / bpm * std::max(1, every);
    double t = phaseMs;
    if(t > fromMs) t -= std::ceil((t - fromMs) / period) * period;
    if(t < fromMs) t += std::ceil((fromMs - t) / period) * period;
    for(; t <= toMs + 1e-6; t += period) out.push_back(t);
    return out;
}

}
