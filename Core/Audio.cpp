#include "Audio.h"
#include <algorithm>
#include <cmath>

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#endif

namespace Seq
{

/*---------------------------------------------------------*\
| Decoding                                                  |
\*---------------------------------------------------------*/
#ifdef _WIN32
template<class T> static void SafeRelease(T*& p)
{
    if(p)
    {
        p->Release();
        p = nullptr;
    }
}

static std::wstring Widen(const std::string& s)
{
    if(s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
#endif

std::shared_ptr<AudioData> AudioData::Load(const std::string& path, std::string& error)
{
#ifdef _WIN32
    auto data = std::make_shared<AudioData>();
    data->path = path;

    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if(FAILED(hr))
    {
        error = "Media Foundation is not available.";
        if(SUCCEEDED(hrCo)) CoUninitialize();
        return nullptr;
    }

    IMFSourceReader* reader = nullptr;
    IMFMediaType*    pcmType = nullptr;
    IMFMediaType*    outType = nullptr;

    std::wstring wpath = Widen(path);
    hr = MFCreateSourceReaderFromURL(wpath.c_str(), nullptr, &reader);
    if(SUCCEEDED(hr)) hr = reader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if(SUCCEEDED(hr)) hr = reader->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
    if(SUCCEEDED(hr)) hr = MFCreateMediaType(&pcmType);
    if(SUCCEEDED(hr)) hr = pcmType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    if(SUCCEEDED(hr)) hr = pcmType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    if(SUCCEEDED(hr)) hr = pcmType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    if(SUCCEEDED(hr)) hr = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, pcmType);
    if(SUCCEEDED(hr)) hr = reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &outType);

    UINT32 rate = 0, channels = 0;
    if(SUCCEEDED(hr)) hr = outType->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
    if(SUCCEEDED(hr)) hr = outType->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);

    if(FAILED(hr) || rate == 0 || channels == 0)
    {
        error = "Could not open the audio file (unsupported format?).";
        SafeRelease(outType);
        SafeRelease(pcmType);
        SafeRelease(reader);
        MFShutdown();
        if(SUCCEEDED(hrCo)) CoUninitialize();
        return nullptr;
    }

    data->sampleRate = (int)rate;
    data->channels   = (int)channels;

    while(true)
    {
        DWORD flags = 0;
        IMFSample* sample = nullptr;
        hr = reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample);
        if(FAILED(hr)) break;
        if(flags & MF_SOURCE_READERF_ENDOFSTREAM)
        {
            SafeRelease(sample);
            break;
        }
        if(!sample) continue;

        IMFMediaBuffer* buffer = nullptr;
        if(SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)))
        {
            BYTE* ptr = nullptr;
            DWORD len = 0;
            if(SUCCEEDED(buffer->Lock(&ptr, nullptr, &len)))
            {
                size_t n = len / sizeof(int16_t);
                size_t old = data->pcm.size();
                data->pcm.resize(old + n);
                memcpy(data->pcm.data() + old, ptr, n * sizeof(int16_t));
                buffer->Unlock();
            }
            SafeRelease(buffer);
        }
        SafeRelease(sample);
    }

    SafeRelease(outType);
    SafeRelease(pcmType);
    SafeRelease(reader);
    MFShutdown();
    if(SUCCEEDED(hrCo)) CoUninitialize();

    if(data->pcm.empty())
    {
        error = "The audio file contained no samples.";
        return nullptr;
    }

    /*-----------------------------------------------------*\
    | Mono mix and peaks                                    |
    \*-----------------------------------------------------*/
    size_t frames = data->Frames();
    data->mono.resize(frames);
    for(size_t f = 0; f < frames; f++)
    {
        int sum = 0;
        for(int c = 0; c < data->channels; c++) sum += data->pcm[f * data->channels + c];
        data->mono[f] = (float)sum / (32768.0f * data->channels);
    }
    size_t blocks = (frames + PeakBlock - 1) / PeakBlock;
    data->peakMin.assign(blocks, 0.0f);
    data->peakMax.assign(blocks, 0.0f);
    data->peakRms.assign(blocks, 0.0f);
    data->peakAbs = 0;
    for(size_t b = 0; b < blocks; b++)
    {
        float mn = 1.0f, mx = -1.0f;
        double sq = 0;
        size_t s0 = b * PeakBlock, s1 = std::min(frames, s0 + PeakBlock);
        for(size_t s = s0; s < s1; s++)
        {
            float v = data->mono[s];
            mn = std::min(mn, v);
            mx = std::max(mx, v);
            sq += (double)v * v;
        }
        data->peakMin[b] = mn;
        data->peakMax[b] = mx;
        data->peakRms[b] = s1 > s0 ? (float)std::sqrt(sq / (double)(s1 - s0)) : 0.0f;
        data->peakAbs = std::max(data->peakAbs, std::max(std::fabs(mn), std::fabs(mx)));
    }
    return data;
#else
    (void)path;
    error = "Audio decoding is only implemented on Windows.";
    return nullptr;
#endif
}

/*---------------------------------------------------------*\
| Player                                                    |
\*---------------------------------------------------------*/
struct Player::Buf
{
#ifdef _WIN32
    WAVEHDR             hdr{};
#endif
    std::vector<int16_t> data;
    bool                prepared = false;
};

Player::Player()
{
}

Player::~Player()
{
    Stop();
}

void Player::SetAudio(AudioPtr a)
{
    bool wasPlaying = playing.load();
    double pos = PositionMs();
    if(wasPlaying) Pause();
    {
        std::lock_guard<std::mutex> lk(mutex);
        audio = std::move(a);
    }
    if(wasPlaying) Play(pos);
}

AudioPtr Player::Audio() const
{
    std::lock_guard<std::mutex> lk(mutex);
    return audio;
}

void Player::SetVolume(double v)
{
    std::lock_guard<std::mutex> lk(mutex);
    volume = std::clamp(v, 0.0, 1.0);
}

void Player::SetMuted(bool m)
{
    std::lock_guard<std::mutex> lk(mutex);
    muted = m;
}

void Player::SetRate(double r)
{
    bool wasPlaying = playing.load();
    double pos = PositionMs();
    if(wasPlaying) Pause();
    rate = std::clamp(r, 0.25, 2.0);
    if(wasPlaying) Play(pos);
}

void Player::Play(double fromMs)
{
    Pause();
    std::lock_guard<std::mutex> lk(mutex);
    startMs   = std::max(0.0, fromMs);
    startedAt = std::chrono::steady_clock::now();
    if(audio && audio->DurationMs() > startMs)
    {
        OpenDevice(startMs);
    }
    playing = true;
}

void Player::Pause()
{
    if(!playing.load()) return;
    double pos = PositionMs();
    std::lock_guard<std::mutex> lk(mutex);
    CloseDevice();
    pausedAtMs = pos;
    playing = false;
}

void Player::Stop()
{
    Pause();
    std::lock_guard<std::mutex> lk(mutex);
    pausedAtMs = 0;
}

double Player::PositionMs() const
{
    if(!playing.load())
    {
        std::lock_guard<std::mutex> lk(mutex);
        return pausedAtMs;
    }
#ifdef _WIN32
    {
        std::lock_guard<std::mutex> lk(mutex);
        if(hwo && audio)
        {
            MMTIME mmt{};
            mmt.wType = TIME_SAMPLES;
            if(waveOutGetPosition((HWAVEOUT)hwo, &mmt, sizeof(mmt)) == MMSYSERR_NOERROR && mmt.wType == TIME_SAMPLES)
            {
                double srcFrames = startFrame + (double)mmt.u.sample * ((double)audio->sampleRate / deviceRate);
                double ms = srcFrames * 1000.0 / audio->sampleRate;
                /* past the end of the audio: continue on the wall clock */
                if(ms < audio->DurationMs() - 1) return ms;
            }
        }
    }
#endif
    std::lock_guard<std::mutex> lk(mutex);
    double elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - startedAt).count();
    return startMs + elapsed * rate.load();
}

void Player::OpenDevice(double fromMs)
{
#ifdef _WIN32
    CloseDevice();
    if(!audio) return;

    deviceRate = (int)std::lround(audio->sampleRate * rate.load());

    WAVEFORMATEX wf{};
    wf.wFormatTag      = WAVE_FORMAT_PCM;
    wf.nChannels       = (WORD)std::min(audio->channels, 2);
    wf.nSamplesPerSec  = (DWORD)deviceRate;
    wf.wBitsPerSample  = 16;
    wf.nBlockAlign     = (WORD)(wf.nChannels * 2);
    wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;

    event = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    HWAVEOUT h = nullptr;
    if(waveOutOpen(&h, WAVE_MAPPER, &wf, (DWORD_PTR)event, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR)
    {
        CloseHandle((HANDLE)event);
        event = nullptr;
        return;
    }
    hwo = h;

    startFrame = (size_t)(fromMs * audio->sampleRate / 1000.0);
    nextFrame  = startFrame;

    const int nbufs = 4;
    const size_t frames = (size_t)audio->sampleRate / 20;   /* 50 ms each */
    for(int i = 0; i < nbufs; i++)
    {
        Buf* b = new Buf();
        b->data.resize(frames * wf.nChannels);
        bufs.push_back(b);
    }
    waveOutPause((HWAVEOUT)hwo);
    for(Buf* b : bufs)
    {
        if(FillBuffer(b))
        {
            waveOutPrepareHeader((HWAVEOUT)hwo, &b->hdr, sizeof(WAVEHDR));
            b->prepared = true;
            waveOutWrite((HWAVEOUT)hwo, &b->hdr, sizeof(WAVEHDR));
        }
    }
    waveOutRestart((HWAVEOUT)hwo);

    feederStop = false;
    feeder = std::thread(&Player::FeederLoop, this);
#else
    (void)fromMs;
#endif
}

bool Player::FillBuffer(Buf* b)
{
#ifdef _WIN32
    if(!audio) return false;
    size_t total = audio->Frames();
    if(nextFrame >= total) return false;
    int outCh = std::min(audio->channels, 2);
    size_t frames = b->data.size() / outCh;
    size_t n = std::min(frames, total - nextFrame);
    double gain = muted ? 0.0 : volume;
    for(size_t f = 0; f < n; f++)
    {
        const int16_t* src = &audio->pcm[(nextFrame + f) * audio->channels];
        for(int c = 0; c < outCh; c++)
        {
            b->data[f * outCh + c] = (int16_t)(src[c] * gain);
        }
    }
    nextFrame += n;
    memset(&b->hdr, 0, sizeof(WAVEHDR));
    b->hdr.lpData = (LPSTR)b->data.data();
    b->hdr.dwBufferLength = (DWORD)(n * outCh * sizeof(int16_t));
    return true;
#else
    (void)b;
    return false;
#endif
}

void Player::FeederLoop()
{
#ifdef _WIN32
    while(!feederStop.load())
    {
        WaitForSingleObject((HANDLE)event, 20);
        std::lock_guard<std::mutex> lk(mutex);
        if(!hwo) break;
        for(Buf* b : bufs)
        {
            if(b->prepared && (b->hdr.dwFlags & WHDR_DONE))
            {
                waveOutUnprepareHeader((HWAVEOUT)hwo, &b->hdr, sizeof(WAVEHDR));
                b->prepared = false;
                if(FillBuffer(b))
                {
                    waveOutPrepareHeader((HWAVEOUT)hwo, &b->hdr, sizeof(WAVEHDR));
                    b->prepared = true;
                    waveOutWrite((HWAVEOUT)hwo, &b->hdr, sizeof(WAVEHDR));
                }
            }
        }
    }
#endif
}

void Player::CloseDevice()
{
#ifdef _WIN32
    /* called with mutex held; the feeder takes the mutex, so release it while joining */
    if(feeder.joinable())
    {
        feederStop = true;
        if(event) SetEvent((HANDLE)event);
        mutex.unlock();
        feeder.join();
        mutex.lock();
    }
    if(hwo)
    {
        waveOutReset((HWAVEOUT)hwo);
        for(Buf* b : bufs)
        {
            if(b->prepared) waveOutUnprepareHeader((HWAVEOUT)hwo, &b->hdr, sizeof(WAVEHDR));
            delete b;
        }
        bufs.clear();
        waveOutClose((HWAVEOUT)hwo);
        hwo = nullptr;
    }
    for(Buf* b : bufs) delete b;
    bufs.clear();
    if(event)
    {
        CloseHandle((HANDLE)event);
        event = nullptr;
    }
#endif
}

}
