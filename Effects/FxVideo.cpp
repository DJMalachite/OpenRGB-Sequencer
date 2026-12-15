/*---------------------------------------------------------*\
| FxVideo.cpp                                               |
|                                                           |
|   Plays a video file on a pixel grid, with movement,      |
|   scaling, rotation, greyscale and brightness options.    |
|                                                           |
|   Vixen extracts the frames with ffmpeg into a disk       |
|   cache (scale, crop, rotate, resample to the sequence    |
|   frame rate). This port decodes with Media Foundation    |
|   and performs the same steps in memory, caching the      |
|   prepared frames by the same settings Vixen hashes.      |
|                                                           |
|   Ported from Vixen 3 Video module (Copyright Vixen       |
|   Team, BSD-style licence; see THIRD_PARTY_NOTICES.md).   |
\*---------------------------------------------------------*/

#include "EffectBase.h"

#include <QFileInfo>
#include <QDateTime>
#include <QImage>
#include <QPainter>
#include <QString>

#include <algorithm>
#include <cmath>
#include <list>
#include <map>
#include <memory>
#include <mutex>

#ifdef _WIN32
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#endif

namespace Seq
{

namespace
{

/*---------------------------------------------------------*\
| Vixen Video enums                                         |
\*---------------------------------------------------------*/
enum class VidEffectType
{
    None = 0, Left, Right, Up, Down, Upleft, Downleft, Upright, Downright,
    Peekaboo0, Peekaboo90, Peekaboo180, Peekaboo270, Wiggle
};

enum class VidColorType { Color = 0, GreyScale };

const std::vector<std::string>& VidTypeNames()
{
    static const std::vector<std::string> n = {
        "None", "Left", "Right", "Up", "Down", "Up & Left", "Down & Left", "Up & Right", "Down & Right",
        "Peekaboo 0", "Peekaboo 90", "Peekaboo 180", "Peekaboo 270", "Wiggle"};
    return n;
}

constexpr int kSpeedFactor     = 4;
constexpr int kMaxRenderWidth  = 800;
constexpr int kMaxRenderHeight = 600;
constexpr size_t kCacheBudget  = (size_t)768 * 1024 * 1024;   /* bytes of prepared frames kept */

/*---------------------------------------------------------*\
| Video information (Ffmpeg.GetVideoDurationAndResolution)  |
\*---------------------------------------------------------*/
struct VideoInfo
{
    bool    ok        = false;
    double  lengthSec = 0;
    int     width     = 0;      /* display width  */
    int     height    = 0;      /* display height */
    int     apX       = 0;      /* display aperture offset in the decoded frame */
    int     apY       = 0;
};

std::string FileStamp(const std::string& path)
{
    QFileInfo fi(QString::fromStdString(path));
    if(!fi.exists()) return std::string();
    return std::to_string(fi.size()) + ":" + std::to_string(fi.lastModified().toMSecsSinceEpoch());
}

#ifdef _WIN32
template<class T> void SafeRelease(T*& p)
{
    if(p)
    {
        p->Release();
        p = nullptr;
    }
}

/* COM + Media Foundation for the life of one operation */
struct MFScope
{
    HRESULT hrCo = E_FAIL;
    HRESULT hrMf = E_FAIL;
    MFScope()
    {
        hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        hrMf = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    }
    ~MFScope()
    {
        if(SUCCEEDED(hrMf)) MFShutdown();
        if(SUCCEEDED(hrCo)) CoUninitialize();
    }
    bool Ok() const { return SUCCEEDED(hrMf); }
};

VideoInfo ProbeVideoUncached(const std::string& path)
{
    VideoInfo info;
    MFScope mf;
    if(!mf.Ok()) return info;

    std::wstring wpath = QString::fromStdString(path).toStdWString();
    IMFSourceReader* reader = nullptr;
    IMFMediaType*    native = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL(wpath.c_str(), nullptr, &reader);
    if(SUCCEEDED(hr)) hr = reader->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &native);

    UINT32 w = 0, h = 0;
    if(SUCCEEDED(hr)) hr = MFGetAttributeSize(native, MF_MT_FRAME_SIZE, &w, &h);
    if(SUCCEEDED(hr))
    {
        info.width  = (int)w;
        info.height = (int)h;
        MFVideoArea area;
        UINT32 sz = 0;
        if(SUCCEEDED(native->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, (UINT8*)&area, sizeof(area), &sz)) && sz == sizeof(area)
           && area.Area.cx > 0 && area.Area.cy > 0)
        {
            info.apX    = area.OffsetX.value;
            info.apY    = area.OffsetY.value;
            info.width  = (int)area.Area.cx;
            info.height = (int)area.Area.cy;
        }

        PROPVARIANT var;
        PropVariantInit(&var);
        if(SUCCEEDED(reader->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &var)))
        {
            if(var.vt == VT_UI8) info.lengthSec = (double)var.uhVal.QuadPart / 1e7;
            else if(var.vt == VT_I8) info.lengthSec = (double)var.hVal.QuadPart / 1e7;
        }
        PropVariantClear(&var);
        info.ok = info.width > 0 && info.height > 0;
    }

    SafeRelease(native);
    SafeRelease(reader);
    return info;
}
#else
VideoInfo ProbeVideoUncached(const std::string&) { return VideoInfo(); }
#endif

std::mutex& ProbeMutex()
{
    static std::mutex m;
    return m;
}

/* Vixen stores this once per file; here it is cached per file version */
VideoInfo ProbeVideo(const std::string& path)
{
    if(path.empty()) return VideoInfo();
    std::string key = path + "|" + FileStamp(path);
    static std::map<std::string, VideoInfo> cache;
    {
        std::lock_guard<std::mutex> lk(ProbeMutex());
        auto it = cache.find(key);
        if(it != cache.end()) return it->second;
    }
    VideoInfo info = FileStamp(path).empty() ? VideoInfo() : ProbeVideoUncached(path);
    std::lock_guard<std::mutex> lk(ProbeMutex());
    cache[key] = info;
    return info;
}

/*---------------------------------------------------------*\
| Frame extraction (Ffmpeg.MakeScaledThumbNails):           |
|   -ss start -t duration                                   |
|   -vf scale=W:H[, crop=cw:ch:cx:cy], rotate=deg*(PI/180)  |
|   -r fps                                                  |
\*---------------------------------------------------------*/
struct ExtractParams
{
    std::string path;
    VideoInfo   info;
    double      start      = 0;
    double      duration   = 0;
    int         width      = 0;
    int         height     = 0;     /* -1: keep aspect (MaintainAspect) */
    bool        crop       = false;
    int         cropW      = 0;
    int         cropH      = 0;
    int         cropX      = 0;
    int         cropY      = 0;
    int         rotate     = 0;
    double      fps        = 20;

    std::string Key() const
    {
        char buf[512];
        snprintf(buf, sizeof(buf), "|%.6f|%.6f|%d|%d|%d|%d|%d|%d|%d|%d|%.6f",
                 start, duration, width, height, (int)crop, cropW, cropH, cropX, cropY, rotate, fps);
        return path + "|" + FileStamp(path) + buf;
    }
};

struct FrameSet
{
    std::string         path;
    std::vector<QImage> frames;
    size_t              bytes = 0;
};

/* scale (bicubic in ffmpeg), crop, then rotate about the centre on black */
bool PrepareFrame(const QImage& src, const ExtractParams& p, QImage& out)
{
    int w = std::max(1, p.width);
    int h = p.height;
    if(h < 0)
    {
        /* ffmpeg scale=W:-1 keeps the input aspect ratio */
        h = std::max(1, (int)std::lround((double)w * src.height() / std::max(1, src.width())));
    }
    h = std::max(1, h);

    QImage img = (src.width() == w && src.height() == h) ? src
               : src.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    if(p.crop)
    {
        /* ffmpeg refuses a crop larger than its input */
        if(p.cropW <= 0 || p.cropH <= 0 || p.cropW > img.width() || p.cropH > img.height()) return false;
        int cx = std::clamp(p.cropX, 0, img.width() - p.cropW);
        int cy = std::clamp(p.cropY, 0, img.height() - p.cropH);
        img = img.copy(cx, cy, p.cropW, p.cropH);
    }

    if(p.rotate % 360 != 0)
    {
        QImage rot(img.size(), QImage::Format_ARGB32);
        rot.fill(Qt::black);
        QPainter painter(&rot);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        double cx = img.width() / 2.0;
        double cy = img.height() / 2.0;
        painter.translate(cx, cy);
        painter.rotate(p.rotate);           /* clockwise, as ffmpeg's rotate filter */
        painter.translate(-cx, -cy);
        painter.drawImage(0, 0, img);
        painter.end();
        img = rot;
    }

    out = img.format() == QImage::Format_ARGB32 ? img : img.convertToFormat(QImage::Format_ARGB32);
    return true;
}

#ifdef _WIN32
bool SampleToImage(IMFSample* sample, int frameW, int frameH, LONG defStride, const VideoInfo& info, QImage& out)
{
    IMFMediaBuffer* buffer = nullptr;
    if(FAILED(sample->ConvertToContiguousBuffer(&buffer))) return false;

    int dispW = std::min(info.width, frameW - info.apX);
    int dispH = std::min(info.height, frameH - info.apY);
    if(dispW <= 0 || dispH <= 0)
    {
        SafeRelease(buffer);
        return false;
    }

    bool ok = false;
    IMF2DBuffer* buf2d = nullptr;
    BYTE* scan0 = nullptr;
    LONG  pitch = 0;
    if(SUCCEEDED(buffer->QueryInterface(IID_PPV_ARGS(&buf2d))) && SUCCEEDED(buf2d->Lock2D(&scan0, &pitch)))
    {
        QImage img(dispW, dispH, QImage::Format_ARGB32);
        for(int y = 0; y < dispH; y++)
        {
            const BYTE* row = scan0 + (ptrdiff_t)(y + info.apY) * pitch + (ptrdiff_t)info.apX * 4;
            memcpy(img.scanLine(y), row, (size_t)dispW * 4);
            /* MFVideoFormat_RGB32 leaves the X byte undefined: force opaque */
            QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
            for(int x = 0; x < dispW; x++) line[x] |= 0xFF000000u;
        }
        buf2d->Unlock2D();
        out = img.convertToFormat(QImage::Format_ARGB32);
        ok = true;
    }
    else
    {
        BYTE* data = nullptr;
        DWORD maxLen = 0, curLen = 0;
        if(SUCCEEDED(buffer->Lock(&data, &maxLen, &curLen)))
        {
            LONG stride = defStride != 0 ? defStride : (LONG)frameW * 4;
            const BYTE* base = stride < 0 ? data + (size_t)(frameH - 1) * (size_t)(-stride) : data;
            size_t need = (size_t)std::abs(stride) * frameH;
            if(curLen >= need)
            {
                QImage img(dispW, dispH, QImage::Format_ARGB32);
                for(int y = 0; y < dispH; y++)
                {
                    const BYTE* row = base + (ptrdiff_t)(y + info.apY) * stride + (ptrdiff_t)info.apX * 4;
                    memcpy(img.scanLine(y), row, (size_t)dispW * 4);
                    QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
                    for(int x = 0; x < dispW; x++) line[x] |= 0xFF000000u;
                }
                out = img.convertToFormat(QImage::Format_ARGB32);
                ok = true;
            }
            buffer->Unlock();
        }
    }
    SafeRelease(buf2d);
    SafeRelease(buffer);
    return ok;
}

std::shared_ptr<FrameSet> ExtractFrames(const ExtractParams& p, const std::function<bool()>& cancelled)
{
    auto set = std::make_shared<FrameSet>();
    set->path = p.path;

    int total = (int)std::ceil(p.duration * p.fps - 1e-9);
    if(total <= 0 || p.fps <= 0) return set;

    MFScope mf;
    if(!mf.Ok()) return set;

    std::wstring wpath = QString::fromStdString(p.path).toStdWString();
    IMFAttributes*   attrs  = nullptr;
    IMFSourceReader* reader = nullptr;
    IMFMediaType*    rgb    = nullptr;
    IMFMediaType*    cur    = nullptr;

    HRESULT hr = MFCreateAttributes(&attrs, 1);
    if(SUCCEEDED(hr)) hr = attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    if(SUCCEEDED(hr)) hr = MFCreateSourceReaderFromURL(wpath.c_str(), attrs, &reader);
    if(SUCCEEDED(hr)) hr = reader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if(SUCCEEDED(hr)) hr = reader->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    if(SUCCEEDED(hr)) hr = MFCreateMediaType(&rgb);
    if(SUCCEEDED(hr)) hr = rgb->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if(SUCCEEDED(hr)) hr = rgb->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if(SUCCEEDED(hr)) hr = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, rgb);
    if(SUCCEEDED(hr)) hr = reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur);

    UINT32 fw = 0, fh = 0;
    if(SUCCEEDED(hr)) hr = MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &fw, &fh);
    LONG defStride = 0;
    if(SUCCEEDED(hr))
    {
        UINT32 s = 0;
        if(SUCCEEDED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &s))) defStride = (LONG)(INT32)s;
    }

    /* -ss: seek, then discard frames before the start */
    if(SUCCEEDED(hr) && p.start > 0)
    {
        PROPVARIANT var;
        PropVariantInit(&var);
        var.vt = VT_I8;
        var.hVal.QuadPart = (LONGLONG)(p.start * 1e7);
        reader->SetCurrentPosition(GUID_NULL, var);
        PropVariantClear(&var);
    }

    if(SUCCEEDED(hr))
    {
        /*-------------------------------------------------*\
        | Constant output rate: output frame k (time k/fps  |
        | after the start) takes the latest input frame     |
        | whose timestamp rounds to at or before it.        |
        \*-------------------------------------------------*/
        double  half = 0.5 / p.fps;
        int     k = 0;
        IMFSample* held = nullptr;      /* latest input frame not yet superseded */
        QImage  heldImg;
        bool    heldConverted = false;
        bool    failed = false;
        UINT32  heldW = fw, heldH = fh; /* frame layout the held sample was decoded with */
        LONG    heldStride = defStride;

        auto holdSample = [&](IMFSample* s)
        {
            SafeRelease(held);
            held = s;
            heldConverted = false;
            heldW = fw;
            heldH = fh;
            heldStride = defStride;
        };

        auto emitHeld = [&]() -> bool
        {
            if(!heldConverted)
            {
                QImage raw;
                if(!SampleToImage(held, (int)heldW, (int)heldH, heldStride, p.info, raw)) return false;
                if(!PrepareFrame(raw, p, heldImg)) return false;
                heldConverted = true;
            }
            set->frames.push_back(heldImg);
            set->bytes += (size_t)heldImg.sizeInBytes();
            return true;
        };

        while(k < total && !failed)
        {
            if(cancelled && cancelled()) break;

            DWORD flags = 0;
            LONGLONG ts = 0;
            IMFSample* sample = nullptr;
            hr = reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &sample);
            if(FAILED(hr)) break;
            if(flags & MF_SOURCE_READERF_ENDOFSTREAM)
            {
                SafeRelease(sample);
                break;
            }
            if(flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
            {
                /* the decoder changed the frame size mid-stream: re-read the layout */
                SafeRelease(cur);
                UINT32 nw = 0, nh = 0;
                if(FAILED(reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur))
                   || FAILED(MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &nw, &nh)))
                {
                    SafeRelease(sample);
                    break;
                }
                fw = nw;
                fh = nh;
                UINT32 s = 0;
                defStride = SUCCEEDED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &s)) ? (LONG)(INT32)s : 0;
            }
            if(!sample) continue;

            double t = (double)ts / 1e7 - p.start;
            if(t < -half)
            {
                /* before the start point: remember it in case nothing lands exactly on the start */
                holdSample(sample);
                continue;
            }

            while(k < total && held && t > k / p.fps + half)
            {
                if(!emitHeld()) { failed = true; break; }
                k++;
            }
            holdSample(sample);
        }

        /* the final input frame covers output frames up to the end of the stream */
        if(!failed && held && k < total && !(cancelled && cancelled()))
        {
            if(emitHeld()) k++;
        }
        SafeRelease(held);
        if(failed) set->frames.clear();
    }

    SafeRelease(cur);
    SafeRelease(rgb);
    SafeRelease(reader);
    SafeRelease(attrs);
    return set;
}
#else
std::shared_ptr<FrameSet> ExtractFrames(const ExtractParams& p, const std::function<bool()>&)
{
    auto set = std::make_shared<FrameSet>();
    set->path = p.path;
    return set;
}
#endif

/*---------------------------------------------------------*\
| Prepared-frame cache (Vixen's hashed cache folders)       |
\*---------------------------------------------------------*/
struct FrameCache
{
    std::mutex                                                  mutex;
    std::list<std::pair<std::string, std::shared_ptr<FrameSet>>> lru;
    std::map<std::string, std::shared_ptr<std::mutex>>           building;
};

FrameCache& Cache()
{
    static FrameCache c;
    return c;
}

std::shared_ptr<const FrameSet> FindCached(const std::string& key)
{
    FrameCache& c = Cache();
    std::lock_guard<std::mutex> lk(c.mutex);
    for(auto it = c.lru.begin(); it != c.lru.end(); ++it)
    {
        if(it->first == key)
        {
            c.lru.splice(c.lru.begin(), c.lru, it);
            return c.lru.front().second;
        }
    }
    return nullptr;
}

std::shared_ptr<const FrameSet> GetFrames(const ExtractParams& p, const std::function<bool()>& cancelled)
{
    std::string key = p.Key();
    if(auto hit = FindCached(key)) return hit;

    /* only one render builds a given cache entry; others wait for it */
    std::shared_ptr<std::mutex> keyMutex;
    {
        FrameCache& c = Cache();
        std::lock_guard<std::mutex> lk(c.mutex);
        auto& m = c.building[key];
        if(!m) m = std::make_shared<std::mutex>();
        keyMutex = m;
    }
    std::lock_guard<std::mutex> build(*keyMutex);
    if(auto hit = FindCached(key)) return hit;

    std::shared_ptr<FrameSet> set = ExtractFrames(p, cancelled);

    FrameCache& c = Cache();
    std::lock_guard<std::mutex> lk(c.mutex);

    /* never cache a cancelled (partial) or failed extraction: retry next render */
    if((cancelled && cancelled()) || set->frames.empty())
    {
        c.building.erase(key);
        return set;
    }

    c.lru.emplace_front(key, set);
    size_t total = 0;
    for(auto& e : c.lru) total += e.second->bytes;
    while(total > kCacheBudget && c.lru.size() > 1)
    {
        total -= c.lru.back().second->bytes;
        c.lru.pop_back();
    }
    c.building.erase(key);
    return set;
}

double CachedMegabytes(const std::string& path)
{
    FrameCache& c = Cache();
    std::lock_guard<std::mutex> lk(c.mutex);
    size_t bytes = 0;
    for(auto& e : c.lru)
    {
        if(e.second->path == path) bytes += e.second->bytes;
    }
    return bytes / 1048576.0;
}

/* Picture/Video ConvertToGrayScale colour matrix */
QImage ConvertToGrayScale(const QImage& src)
{
    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    for(int y = 0; y < out.height(); y++)
    {
        QRgb* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        for(int x = 0; x < out.width(); x++)
        {
            QRgb p = line[x];
            float g = 0.299f * qRed(p) + 0.587f * qGreen(p) + 0.114f * qBlue(p);
            int gi = std::clamp((int)std::lround(g), 0, 255);
            line[x] = qRgba(gi, gi, gi, qAlpha(p));
        }
    }
    return out;
}

Color PixelAt(const QImage& img, int x, int y)
{
    QRgb p = reinterpret_cast<const QRgb*>(img.constScanLine(y))[x];
    return Color((uint8_t)qAlpha(p), (uint8_t)qRed(p), (uint8_t)qGreen(p), (uint8_t)qBlue(p));
}

}

class FxVideo : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        auto typeIs = [](std::initializer_list<VidEffectType> types)
        {
            std::vector<int> t;
            for(VidEffectType e : types) t.push_back((int)e);
            return [t](const PropertyBag& b)
            {
                return std::find(t.begin(), t.end(), b.I("Type")) != t.end();
            };
        };

        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        s.Enum("Type", "Type", "Movement", (int)VidEffectType::None, VidTypeNames())
            .description = "Controls the type of movement.";

        PropDesc& sp = s.Int("Speed", "Iterations", "Movement", 1, 1, 20);
        sp.description = "Controls the number of times the movement repeats over the timespan.";
        sp.visible = [](const PropertyBag& b) { return b.I("Type") != (int)VidEffectType::None; };

        s.Int("PlayBackSpeed", "Play Back Speed", "Movement", 0, -100, 200)
            .description = "Adjusts the video playback speed as a percentage: 0 is normal speed, 100 is double speed, -50 is half speed.";

        s.CurveP("XOffsetCurve", "X Offset", "Movement", Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{50.0, 50.0}))
            .description = "Can help to adjust the position of the effect. May not work in all cases.";
        s.CurveP("YOffsetCurve", "Y Offset", "Movement", Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{50.0, 50.0}))
            .description = "Can help to adjust the position of the effect. May not work in all cases.";

        PropDesc& mr = s.Int("MovementRate", "Movement Rate", "Movement", 4, 1, 100);
        mr.description = "Rate of the sideways movement for the diagonal movement types.";
        mr.visible = typeIs({VidEffectType::Downleft, VidEffectType::Downright, VidEffectType::Upleft, VidEffectType::Upright});

        /*-------------------------------------------------*\
        | Video Configuration                               |
        \*-------------------------------------------------*/
        PropDesc& q = s.Int("VideoQuality", "Quality", "Video Configuration", 50, 10, 100);
        q.description = "Resolution of the extracted video frames, as a percentage of the 800x600 maximum, when rendering by location.";
        q.visible = [](const PropertyBag& b) { return b.Has("TargetPositioning") && b.I("TargetPositioning") == (int)TargetPositioning::Locations; };

        PropDesc& fn = s.File("FileName", "Filename", "Video Configuration",
               "Videos (*.mp4 *.m4v *.mov *.avi *.wmv *.mkv *.mpg *.mpeg *.webm *.3gp *.ts);;All files (*.*)");
        fn.description = "The video file to play.";
        /* Video.GetVideoInformation: quality goes back to 50% when a new file is opened */
        fn.onChanged = [](PropertyBag& b, const PropValue&) { if(!b.S("FileName").empty()) b.Set("VideoQuality", 50); };

        s.Enum("EffectColorType", "Color Type", "Video Configuration", (int)VidColorType::Color, {"Color", "GreyScale"})
            .description = "Plays the video in its original colours or in greyscale.";

        PropDesc& str = s.Bool("StretchToGrid", "Stretch To Grid", "Video Configuration", false);
        str.description = "Adjusts the video dimensions to fit the grid size.";
        /* Video.StretchToGrid setter: turning it on clears Maintain Aspect */
        str.onChanged = [](PropertyBag& b, const PropValue&) { if(b.B("StretchToGrid")) b.Set("MaintainAspect", false); };

        PropDesc& stg = s.Bool("ScaleToGrid", "Scale To Grid", "Video Configuration", true);
        stg.description = "Automatically sets the scaling to match the grid size.";
        stg.visible = [](const PropertyBag& b) { return !b.B("StretchToGrid"); };

        PropDesc& sc = s.Int("ScalePercent", "Scale", "Video Configuration", 0, -50, 100);
        sc.description = "Scales the video relative to the grid fit (0 = fit) and crops it to the grid.";
        sc.visible = [](const PropertyBag& b) { return !b.B("ScaleToGrid") && !b.B("StretchToGrid"); };

        s.CurveP("LevelCurve", "Brightness", "Video Configuration", Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{100.0, 100.0}))
            .description = "Controls the brightness of the effect.";

        /*-------------------------------------------------*\
        | Advanced Settings                                 |
        \*-------------------------------------------------*/
        s.Info("VideoLength", "Video Length (sec)", "Advanced Settings", [](const PropertyBag& b) -> std::string
        {
            VideoInfo info = ProbeVideo(b.S("FileName"));
            return QString::number(info.ok ? info.lengthSec : 0.0, 'f', 2).toStdString();
        }).description = "Video Length.";

        s.Double("StartTimeSeconds", "Start Time (sec)", "Advanced Settings", 0.0, 0.0, 10000.0, 2)
            .description = "Start position of the video file.";

        PropDesc& ma = s.Bool("MaintainAspect", "Maintain Aspect", "Advanced Settings", false);
        ma.description = "Maintain grid aspect.";

        s.Int("RotateVideo", "Rotate Video", "Advanced Settings", 0, 0, 360)
            .description = "Rotates the video clockwise by this many degrees.";

        s.CurveP("IncreaseBrightnessCurve", "Increase Brightness", "Advanced Settings", Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{0.0, 0.0}))
            .description = "Increase brightness.";

        s.Info("CacheSize", "Cache Size", "Advanced Settings", [](const PropertyBag& b) -> std::string
        {
            return QString::asprintf("%.2f MB", CachedMegabytes(b.S("FileName"))).toStdString();
        }).description = "Size of the in-memory frame cache for this video.";

        AddSetupProperties(s, StringOrientation::Vertical, true);
    }

protected:
    void SetupRender() override
    {
        videoFileDetected = false;
        frames.reset();
        fp = QImage();
        currentMovieImageNum = 0;

        type          = (VidEffectType)P->I("Type");
        colorType     = (VidColorType)P->I("EffectColorType");
        speedIt       = P->I("Speed");
        playBackSpeed = P->I("PlayBackSpeed");
        movementRate  = P->I("MovementRate");

        const std::string& fileName = P->S("FileName");
        if(fileName.empty()) return;

        ProcessMovie(fileName);
        if(videoFileDetected) currentMovieImageNum = 0;
    }

    void CleanUpRender() override
    {
        fp = QImage();
        frames.reset();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        if(!videoFileDetected) return;
        double intervalPos, intervalPosFactor, level, adjustedBrightness;
        InitFrameData(frame, intervalPos, intervalPosFactor, level, adjustedBrightness);
        InitialRender(intervalPos, intervalPosFactor);
        if(fp.isNull()) return;

        int bufferWi = BufferWi;
        int bufferHt = BufferHt;
        if(Positioning == TargetPositioning::Locations)
        {
            /*---------------------------------------------*\
            | Vixen walks every element location and flips  |
            | it to buffer space; the framework's buffer is |
            | already that space, so walk every cell.       |
            \*---------------------------------------------*/
            for(int x = 0; x < BufferWi; x++)
            {
                for(int y = 0; y < BufferHt; y++)
                {
                    CalculatePixel(x, y, frameBuffer, frame, level, adjustedBrightness, bufferHt, bufferWi, true);
                }
            }
        }
        else
        {
            for(int x = 0; x < imageWi; x++)
            {
                for(int y = 0; y < imageHt; y++)
                {
                    CalculatePixel(x, y, frameBuffer, frame, level, adjustedBrightness, bufferHt, bufferWi, false);
                }
            }
        }
    }

private:
    /*-----------------------------------------------------*\
    | Video.ProcessMovie                                    |
    \*-----------------------------------------------------*/
    void ProcessMovie(const std::string& fileName)
    {
        VideoInfo info = ProbeVideo(fileName);
        if(!info.ok) return;
        videoW = info.width;
        videoH = info.height;

        bool   stretch      = P->B("StretchToGrid");
        bool   scaleToGrid  = P->B("ScaleToGrid");
        bool   maintain     = P->B("MaintainAspect");   /* Vixen passes it as is; its setter clears it when Stretch is turned on */
        int    scalePercent = P->I("ScalePercent");
        double startSec     = P->D("StartTimeSeconds");
        int    rotate       = P->I("RotateVideo");
        int    quality      = P->I("VideoQuality");

        ExtractParams ep;
        ep.path = fileName;
        ep.info = info;

        if(stretch)
        {
            renderWidth  = BufferWi;
            renderHeight = BufferHt;
        }
        else
        {
            GetNewImageSize(renderWidth, renderHeight, BufferWi, BufferHt, maintain);
            if(!scaleToGrid)
            {
                renderWidth  = (int)(renderWidth * ((double)scalePercent / 100 + 1));
                renderHeight = (int)(renderHeight * ((double)scalePercent / 100 + 1));
            }
        }

        double videoQuality = Positioning == TargetPositioning::Locations ? (double)quality / 100 : 1;
        if(renderWidth > kMaxRenderWidth || renderHeight > kMaxRenderHeight)
        {
            ratioWidth   = (double)renderWidth / kMaxRenderWidth / videoQuality;
            ratioHeight  = (double)renderHeight / kMaxRenderHeight / videoQuality;
            renderHeight = (int)(kMaxRenderHeight * videoQuality);
            renderWidth  = (int)(kMaxRenderWidth * videoQuality);
        }
        else
        {
            ratioWidth = ratioHeight = 1;
        }

        if(!stretch && !scaleToGrid)
        {
            int cropWidth  = renderWidth > BufferWi ? BufferWi : renderWidth;
            int cropHeight = renderHeight > BufferHt ? BufferHt : renderHeight;
            ep.crop  = true;
            ep.cropW = cropWidth;
            ep.cropH = cropHeight;
            ep.cropX = (renderWidth - cropWidth) / 2;
            ep.cropY = (renderHeight - cropHeight) / 2;
        }

        /* small elements: ffmpeg could refuse to scale */
        if(renderHeight < 10 || renderWidth < 10)
        {
            if(renderHeight <= 2 || renderWidth <= 2)
            {
                videoFileDetected = false;
                return;
            }
            GetNewImageSize(renderWidth, renderHeight, 50, (int)(50 * ((double)renderWidth / renderHeight)), maintain);
        }

        double effectSec = TimeSpanMs / 1000.0;
        double playSec   = effectSec * ((double)playBackSpeed / 100 + 1);
        if(info.lengthSec > startSec + playSec)
        {
            currentMovieImageNum = 0;

            /* ffmpeg wants even dimensions */
            if(renderHeight % 2 != 0) renderHeight++;
            if(renderWidth % 2 != 0) renderWidth++;

            ep.start    = startSec;
            ep.duration = playSec;
            ep.width    = renderWidth;
            ep.height   = maintain ? -1 : renderHeight;
            ep.rotate   = rotate;
            ep.fps      = 1000.0 / FrameTime;

            const RenderContext* ctx = Ctx;
            frames = GetFrames(ep, [ctx]() { return ctx && ctx->Cancelled(); });
            videoFileDetected = true;
        }
        else
        {
            /* Vixen shows "Video Length Exceeded" here */
            videoFileDetected = false;
        }
    }

    void GetNewImageSize(int& outW, int& outH, int maxWidth, int maxHeight, bool maintain) const
    {
        double ratioX = (double)maxWidth / videoW;
        double ratioY = (double)maxHeight / videoH;
        double ratio  = maxHeight > maxWidth && !maintain ? std::max(ratioX, ratioY) : std::min(ratioX, ratioY);
        outW = (int)(videoW * ratio);
        outH = (int)(videoH * ratio);
        if(outH <= 0) outH = 1;
        if(outW <= 0) outW = 1;
    }

    void InitFrameData(int frame, double& intervalPos, double& intervalPosFactor, double& level, double& adjustedBrightness) const
    {
        intervalPos        = GetEffectTimeIntervalPosition(frame);
        intervalPosFactor  = intervalPos * 100;
        level              = P->Cv("LevelCurve").GetValue(intervalPosFactor) / 100;
        adjustedBrightness = ScaleCurveToValue(P->Cv("IncreaseBrightnessCurve").GetValue(intervalPosFactor), 100, 10) / 10;
    }

    void InitialRender(double intervalPos, double intervalPosFactor)
    {
        if(!frames || frames->frames.empty()) return;
        position = std::fmod(intervalPos * speedIt, 1.0);

        int pictureCount = (int)frames->frames.size();
        int currentImage = (int)currentMovieImageNum;
        if(currentImage >= pictureCount)
        {
            currentMovieImageNum = currentImage = pictureCount - 1;
        }
        else if(currentImage < 0)
        {
            currentMovieImageNum = currentImage = 0;
        }

        /* new Bitmap(image, renderWidth * ratioWidth, renderHeight * ratioHeight) */
        const QImage& image = frames->frames[currentImage];
        int w = std::max(1, (int)(renderWidth * ratioWidth));
        int h = std::max(1, (int)(renderHeight * ratioHeight));
        QImage sized = (image.width() == w && image.height() == h) ? image
                     : image.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
        fp = colorType == VidColorType::GreyScale ? ConvertToGrayScale(sized) : sized;

        if(playBackSpeed > 0)       currentMovieImageNum += ((playBackSpeed * .01) + 1);
        else if(playBackSpeed < 0)  currentMovieImageNum += (100 + playBackSpeed) * .01;
        else                        currentMovieImageNum++;

        imageWi    = fp.width();
        imageHt    = fp.height();
        yoffset    = (BufferHt + imageHt) / 2;
        xoffset    = (imageWi - BufferWi) / 2;
        xOffsetAdj = CalculateXOffset(intervalPosFactor) * BufferWi / 100;
        yOffsetAdj = CalculateYOffset(intervalPosFactor) * BufferHt / 100;

        bool locations = Positioning == TargetPositioning::Locations;
        switch(type)
        {
            case VidEffectType::Peekaboo0:
            case VidEffectType::Peekaboo180:
                yoffset = -(BufferHt) + (int)((BufferHt + 5) * position * 2);
                if(yoffset > 10)        yoffset = -yoffset + 10;    /* reverse direction */
                else if(yoffset >= -1)  yoffset = -1;               /* pause in middle   */
                break;
            case VidEffectType::Wiggle:
                if(position >= 0.5) xoffset += (int)(imageWi * ((1.0 - position) * 2.0 - 0.5));
                else                xoffset += (int)(imageWi * (position * 2.0 - 0.5));
                break;
            case VidEffectType::Peekaboo90:
            case VidEffectType::Peekaboo270:
                if(Orientation == StringOrientation::Horizontal || locations)
                {
                    yoffset = (BufferHt - imageWi) / 2;
                    xoffset = -(BufferWi) + (int)((BufferWi + 5) * position * 2);
                }
                else
                {
                    yoffset = (BufferWi) / 2;
                    xoffset = -(BufferHt) + (int)((BufferHt + 5) * position * 2);
                }
                if(xoffset > 10)        xoffset = -xoffset + 10;
                else if(xoffset >= -1)  xoffset = -1;
                break;
            default:
                break;
        }
    }

    void CalculatePixel(int x, int y, PixelFrameBuffer& frameBuffer, int frame, double level, double adjustedBrightness,
                        int bufferHt, int bufferWi, bool locations)
    {
        int yCoord = y;
        int xCoord = x;
        int locationY = 0;
        int locationX = 0;
        int m = 0;

        Color fpColor = Colors::Empty;

        if(!locations)
        {
            fpColor = GetIntensity(level, PixelAt(fp, x, y), adjustedBrightness);
        }

        switch(type)
        {
            case VidEffectType::Peekaboo0:
                if(locations)
                {
                    locationY = bufferHt + yoffset - y + yOffsetAdj;
                    locationX = x + xoffset - xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord - xoffset + xOffsetAdj, bufferHt + yoffset - yCoord + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Wiggle:
                if(locations)
                {
                    locationY = yoffset - y + yOffsetAdj;
                    locationX = x - xoffset - xOffsetAdj - bufferWi + imageWi;
                    break;
                }
                frameBuffer.SetPixel(xCoord + xoffset + xOffsetAdj + bufferWi - imageWi, yoffset - yCoord + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Peekaboo90:
                if(locations)
                {
                    locationY = xoffset + bufferWi - x - xOffsetAdj;
                    locationX = bufferHt - y - yOffsetAdj - yoffset;
                    break;
                }
                frameBuffer.SetPixel(bufferWi + xoffset - yCoord + xOffsetAdj, bufferHt - xCoord - yoffset + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Peekaboo180:
                if(locations)
                {
                    locationY = y - yOffsetAdj + bufferHt - imageHt + yoffset;
                    locationX = (bufferWi - x) + xoffset + xOffsetAdj;
                    break;
                }
                if(Orientation == StringOrientation::Horizontal)
                    frameBuffer.SetPixel((imageWi - xCoord) - xoffset + xOffsetAdj - bufferWi + bufferWi, yCoord - yoffset + yOffsetAdj, fpColor);
                else
                    frameBuffer.SetPixel((bufferWi - xCoord) - xoffset + xOffsetAdj - imageWi + bufferWi, yCoord - yoffset + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Peekaboo270:
                if(locations)
                {
                    locationY = xoffset + x - xOffsetAdj;
                    locationX = y - yOffsetAdj - yoffset;
                    break;
                }
                frameBuffer.SetPixel(yCoord - xoffset + xOffsetAdj, bufferHt + yoffset - (bufferHt - xCoord) + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Left:
                if(locations)
                {
                    locationY = yoffset - y + yOffsetAdj;
                    locationX = ((x - bufferWi) + (int)(position * (imageWi + bufferWi))) + xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord + (bufferWi - (int)(position * (imageWi + bufferWi))) + xOffsetAdj, yoffset - y + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Right:
                if(locations)
                {
                    locationY = yoffset - y + yOffsetAdj;
                    locationX = ((x + imageWi) - (int)(position * (imageWi + bufferWi))) + xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord + -imageWi + (int)(position * (imageWi + bufferWi)) + xOffsetAdj, yoffset - yCoord + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Up:
                if(locations)
                {
                    locationY = ((int)((imageHt + bufferHt) * position) - y) + yOffsetAdj;
                    locationX = x + xoffset - xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord - xoffset + xOffsetAdj, (int)((imageHt + bufferHt) * position) - y + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Down:
                if(locations)
                {
                    locationY = ((bufferHt + imageHt - 1) - (int)((imageHt + bufferHt) * position) - y) + yOffsetAdj;
                    locationX = x + xoffset - xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(x - xoffset + xOffsetAdj,
                                     (bufferHt + imageHt - 1) - (int)((imageHt + bufferHt) * position) - yCoord + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Upleft:
                m = (movementRate * frame % ((imageWi + bufferWi) * kSpeedFactor)) / kSpeedFactor;
                if(locations)
                {
                    locationY = ((int)((imageHt + bufferHt) * position) - y) + yOffsetAdj;
                    locationX = (x - bufferWi + m) + xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord + bufferWi - m + xOffsetAdj, (int)((imageHt + bufferHt) * position) - yCoord + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Downleft:
                m = (movementRate * frame % ((imageWi + bufferWi) * kSpeedFactor)) / kSpeedFactor;
                if(locations)
                {
                    locationY = ((bufferHt + imageHt - 1) - (int)((imageHt + bufferHt) * position) - y) + yOffsetAdj;
                    locationX = (x - bufferWi + m) + xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord + bufferWi - m + xOffsetAdj,
                                     bufferHt + imageHt - (int)((imageHt + bufferHt) * position) - yCoord + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Upright:
                m = (movementRate * frame % ((imageWi + bufferWi) * kSpeedFactor)) / kSpeedFactor;
                if(locations)
                {
                    locationY = ((int)((imageHt + bufferHt) * position) - y) + yOffsetAdj;
                    locationX = (x + imageWi - m) + xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord + m - imageWi + xOffsetAdj, (int)((imageHt + bufferHt) * position) - yCoord + yOffsetAdj, fpColor);
                return;
            case VidEffectType::Downright:
                m = (movementRate * frame % ((imageWi + bufferWi) * kSpeedFactor)) / kSpeedFactor;
                if(locations)
                {
                    locationY = ((bufferHt + imageHt - 1) - (int)((imageHt + bufferHt) * position) - y) + yOffsetAdj;
                    locationX = (x + imageWi - m) + xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord + m - imageWi + xOffsetAdj,
                                     bufferHt + imageHt - (int)((imageHt + bufferHt) * position) - yCoord + yOffsetAdj, fpColor);
                return;
            case VidEffectType::None:
                if(locations)
                {
                    locationY = yoffset - y + yOffsetAdj;
                    locationX = x + xoffset - xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord - xoffset + xOffsetAdj, yoffset - yCoord + yOffsetAdj, fpColor);
                return;
        }

        /* Only reached for Locations */
        if(locationX < fp.width() && locationY < fp.height() && locationX >= 0 && locationY >= 0)
        {
            fpColor = GetIntensity(level, PixelAt(fp, locationX, locationY), adjustedBrightness);
            frameBuffer.SetPixel(xCoord, yCoord, fpColor);
        }
    }

    static Color GetIntensity(double level, Color fpColor, double adjustedBrightness)
    {
        if(level < 1 || adjustedBrightness > 1)
        {
            HSV hsv = HSV::FromRGB(fpColor);
            double tempV = hsv.V * level * adjustedBrightness;
            if(tempV > 1) tempV = 1;
            hsv.V = tempV;
            fpColor = hsv.ToRGB();
        }
        return fpColor;
    }

    int CalculateXOffset(double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(P->Cv("XOffsetCurve").GetValue(intervalPos), 100, -100));
    }

    int CalculateYOffset(double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(P->Cv("YOffsetCurve").GetValue(intervalPos), 100, -100));
    }

    /* settings */
    VidEffectType   type          = VidEffectType::None;
    VidColorType    colorType     = VidColorType::Color;
    int             speedIt       = 1;
    int             playBackSpeed = 0;
    int             movementRate  = 4;

    /* render state */
    std::shared_ptr<const FrameSet> frames;
    bool    videoFileDetected = false;
    double  currentMovieImageNum = 0;
    int     videoW = 600;
    int     videoH = 400;
    int     renderWidth = 0;
    int     renderHeight = 0;
    double  ratioWidth = 1;
    double  ratioHeight = 1;
    QImage  fp;
    double  position = 0;
    int     xOffsetAdj = 0;
    int     yOffsetAdj = 0;
    int     imageHt = 0;
    int     imageWi = 0;
    int     xoffset = 0;
    int     yoffset = 0;
};

SEQ_REGISTER_EFFECT(FxVideo, "Video", "Video", "Pixel Lighting", 120, 200, 255,
                    "Applies an effect based on a video file to pixel elements.")

}
