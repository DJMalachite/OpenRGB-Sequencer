/*---------------------------------------------------------*\
| Audio.h                                                   |
|                                                           |
|   Sequence audio: decode any Media Foundation format      |
|   (MP3, WAV, M4A/AAC, WMA, FLAC on Win10+) to PCM, play   |
|   it through waveOut, and expose the sample clock as the  |
|   master timing source. Also provides the peak table for  |
|   the waveform row and sample access for audio effects.   |
\*---------------------------------------------------------*/

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Seq
{

class AudioData
{
public:
    std::string             path;
    int                     sampleRate = 44100;
    int                     channels   = 2;
    std::vector<int16_t>    pcm;            /* interleaved */
    std::vector<float>      mono;           /* -1..1, one per frame */

    /* waveform peaks: per block of PeakBlock mono samples */
    static constexpr int    PeakBlock = 128;
    std::vector<float>      peakMin;
    std::vector<float>      peakMax;
    std::vector<float>      peakRms;        /* root mean square per block */
    float                   peakAbs = 0;    /* loudest sample, for display scaling */

    size_t  Frames() const { return channels > 0 ? pcm.size() / channels : 0; }
    double  DurationMs() const { return sampleRate > 0 ? Frames() * 1000.0 / sampleRate : 0; }

    /* Decode a file; returns null and sets error on failure */
    static std::shared_ptr<AudioData> Load(const std::string& path, std::string& error);
};

using AudioPtr = std::shared_ptr<const AudioData>;

/*---------------------------------------------------------*\
| Playback clock: audio-driven when audio is loaded,        |
| steady_clock otherwise.                                   |
\*---------------------------------------------------------*/
class Player
{
public:
    Player();
    ~Player();

    void    SetAudio(AudioPtr audio);
    AudioPtr Audio() const;

    void    Play(double fromMs);
    void    Pause();
    void    Stop();
    bool    IsPlaying() const { return playing.load(); }
    double  PositionMs() const;
    void    SetVolume(double v);        /* 0..1 */
    void    SetMuted(bool m);
    void    SetRate(double r);          /* 0.25..2, playback speed (audio pitch shifts) */
    double  Rate() const { return rate.load(); }

private:
    mutable std::mutex      mutex;
    AudioPtr                audio;
    std::atomic<bool>       playing{false};
    std::atomic<double>     rate{1.0};
    double                  volume = 1.0;
    bool                    muted  = false;

    /* steady clock fallback */
    std::chrono::steady_clock::time_point startedAt;
    double                  startMs = 0;
    double                  pausedAtMs = 0;

    /* waveOut state */
    void*                   hwo = nullptr;      /* HWAVEOUT */
    void*                   event = nullptr;    /* HANDLE   */
    std::thread             feeder;
    std::atomic<bool>       feederStop{false};
    size_t                  nextFrame = 0;      /* next source frame to queue */
    size_t                  startFrame = 0;     /* source frame at device position 0 */
    int                     deviceRate = 44100;
    struct Buf;
    std::vector<Buf*>       bufs;

    void    OpenDevice(double fromMs);
    void    CloseDevice();
    void    FeederLoop();
    bool    FillBuffer(Buf* b);
};

}
