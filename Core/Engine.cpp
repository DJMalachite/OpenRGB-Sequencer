#include "Engine.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include "EffectBase.h"
#include "RGBControllerInterface.h"
#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#endif

namespace Seq
{

Engine::Engine()
{
    unsigned int n = std::max(2u, std::min(8u, std::thread::hardware_concurrency()));
    for(unsigned int i = 0; i < n - 1; i++)
    {
        workers.emplace_back(&Engine::WorkerLoop, this);
    }
    outputThread = std::thread(&Engine::OutputLoop, this);
}

Engine::~Engine()
{
    Shutdown();
}

void Engine::Shutdown()
{
    if(stopping.exchange(true)) return;
    playerObj.Stop();
    queueCv.notify_all();
    for(std::thread& t : workers) if(t.joinable()) t.join();
    if(outputThread.joinable()) outputThread.join();
}

/*---------------------------------------------------------*\
| Inputs                                                    |
\*---------------------------------------------------------*/
void Engine::SetTree(TreePtr t)
{
    {
        std::lock_guard<std::mutex> dk(deviceMutex);
        liveTree = t.get();
        directSet.clear();
    }
    {
        std::lock_guard<std::mutex> lk(snapMutex);
        tree = std::move(t);
    }
    InvalidateAll();
}

void Engine::DetachDevices()
{
    std::lock_guard<std::mutex> dk(deviceMutex);
    liveTree = nullptr;
    directSet.clear();
}

TreePtr Engine::Tree() const
{
    std::lock_guard<std::mutex> lk(snapMutex);
    return tree;
}

void Engine::SetSequence(SequencePtr seq)
{
    {
        std::lock_guard<std::mutex> lk(queueMutex);
        queue.clear();
        queued.clear();
    }
    {
        std::lock_guard<std::mutex> lk(snapMutex);
        sequence = std::move(seq);
    }
    Rebuild();
}

void Engine::Rebuild()
{
    SequencePtr seq;
    TreePtr     t;
    {
        std::lock_guard<std::mutex> lk(snapMutex);
        seq = sequence;
        t   = tree;
    }

    auto snap = std::make_shared<CompositionSnapshot>();
    snap->tree = t;
    if(seq)
    {
        snap->layers   = seq->layers;
        snap->effects  = seq->effects;
        snap->lengthMs = seq->lengthMs;
        snap->frameMs  = seq->frameMs;
        std::stable_sort(snap->effects.begin(), snap->effects.end(), [](const EffectPtr& a, const EffectPtr& b) { return a->startMs < b->startMs; });
        for(const EffectPtr& e : snap->effects) snap->effectLayer.push_back(seq->LayerIndex(e->layerId));
    }

    auto marks = std::make_shared<std::vector<MarkCollection>>();
    if(seq) *marks = seq->markCollections;

    {
        std::lock_guard<std::mutex> lk(snapMutex);
        snapshot = snap;
        marksSnap = marks;
    }

    /* queue anything stale */
    std::lock_guard<std::mutex> lk(queueMutex);
    for(const EffectPtr& e : snap->effects)
    {
        bool stale;
        {
            std::lock_guard<std::mutex> ek(e->cacheMutex);
            stale = e->renderedRevision != e->revision;
        }
        if(stale) QueueRenderLocked(e);
    }
    queueCv.notify_all();
}

void Engine::Invalidate(const EffectPtr& e)
{
    e->Touch();
    std::lock_guard<std::mutex> lk(queueMutex);
    QueueRenderLocked(e);
    queueCv.notify_all();
}

void Engine::InvalidateAll()
{
    SequencePtr seq;
    {
        std::lock_guard<std::mutex> lk(snapMutex);
        seq = sequence;
    }
    if(!seq) return;
    for(const EffectPtr& e : seq->effects) e->Touch();
    Rebuild();
}

void Engine::QueueRenderLocked(const EffectPtr& e)
{
    if(queued.count(e.get())) return;
    queued.insert(e.get());
    queue.push_back(e);
}

int Engine::PendingRenders() const
{
    std::lock_guard<std::mutex> lk(queueMutex);
    return (int)queue.size() + active.load();
}

/*---------------------------------------------------------*\
| Workers                                                   |
\*---------------------------------------------------------*/
void Engine::WorkerLoop()
{
    while(!stopping.load())
    {
        EffectPtr e;
        {
            std::unique_lock<std::mutex> lk(queueMutex);
            queueCv.wait(lk, [&] { return stopping.load() || !queue.empty(); });
            if(stopping.load()) return;
            e = queue.front();
            queue.pop_front();
            queued.erase(e.get());
            active++;
        }

        uint64_t rev;
        RenderContext ctx;
        PropertyBag   props;
        std::string   typeId;
        bool          reverse = false, invert = false;
        {
            std::lock_guard<std::mutex> ek(e->cacheMutex);
            rev = e->revision;
            e->rendering = true;
            props = e->props.Clone();
            typeId = e->typeId;
            reverse = e->reverse;
            invert = e->invert;
            ctx.target = e->target;
            ctx.effectId = e->id;
            ctx.startMs = e->startMs;
            ctx.durationMs = e->durationMs;
        }

        SequencePtr seq;
        std::shared_ptr<const std::vector<MarkCollection>> marks;
        {
            std::lock_guard<std::mutex> lk(snapMutex);
            ctx.tree = tree;
            seq = sequence;
            marks = marksSnap;
            if(snapshot) ctx.frameMs = snapshot->frameMs;
        }
        if(marks) ctx.marks = *marks;
        if(seq && seq->grid.bpm > 0)
        {
            ctx.gridBpm = seq->grid.bpm;
            ctx.gridOffsetMs = seq->grid.offsetMs;
            ctx.gridBeatsPerBar = std::max(1, seq->grid.beatsPerBar);
        }
        ctx.audio = playerObj.Audio();

        auto frames = std::make_shared<EffectFrames>();
        const EffectTypeInfo* info = EffectRegistry::Find(typeId);
        if(info && ctx.tree)
        {
            std::unique_ptr<Effect> fx = info->create();
            try
            {
                fx->Render(props, ctx, *frames);
                frames->Transform(reverse, invert);
            }
            catch(...)
            {
                frames->px.clear();
                frames->frames = 0;
            }
        }

        {
            std::lock_guard<std::mutex> ek(e->cacheMutex);
            e->rendering = false;
            if(e->revision == rev)
            {
                e->frames = frames;
                e->renderedRevision = rev;
            }
        }
        active--;

        /* re-queue if it was edited during the render */
        {
            bool stale;
            {
                std::lock_guard<std::mutex> ek(e->cacheMutex);
                stale = e->renderedRevision != e->revision;
            }
            if(stale)
            {
                std::lock_guard<std::mutex> lk(queueMutex);
                QueueRenderLocked(e);
                queueCv.notify_one();
            }
        }

        if(onRenderDone) onRenderDone();
    }
}

/*---------------------------------------------------------*\
| Composition                                               |
|                                                           |
|   Within a layer, overlapping effects combine by highest  |
|   value per channel. Layers are then stacked bottom to    |
|   top through each layer's mixing filter, as Vixen's      |
|   LayerMixingFilterService does. A filter that requires   |
|   a mixing partner contributes nothing on its own.        |
\*---------------------------------------------------------*/
void Engine::ComposeAt(double ms, std::vector<Color>& leafColors) const
{
    SnapshotPtr snap;
    {
        std::lock_guard<std::mutex> lk(snapMutex);
        snap = snapshot;
    }
    if(!snap || !snap->tree)
    {
        leafColors.clear();
        return;
    }
    ComposeAt(*snap, ms, leafColors);
}

void Engine::ComposeAt(const CompositionSnapshot& snap, double ms, std::vector<Color>& leafColors)
{
    int nLeaves = snap.tree ? snap.tree->LeafCount() : 0;
    int nLayers = std::max<int>(1, (int)snap.layers.size());
    leafColors.assign(nLeaves, Colors::Empty);
    if(nLeaves == 0) return;

    std::vector<std::vector<Color>> layerBuf;
    std::vector<bool> layerUsed(nLayers, false);
    layerBuf.resize(nLayers);

    for(size_t i = 0; i < snap.effects.size(); i++)
    {
        const EffectPtr& e = snap.effects[i];
        if(e->startMs > ms) break;
        if(ms >= e->startMs + e->durationMs) continue;
        int li = i < snap.effectLayer.size() ? snap.effectLayer[i] : 0;
        if(li < 0 || li >= nLayers) li = 0;
        if(li < (int)snap.layers.size() && !snap.layers[li].enabled) continue;

        FramesPtr fr;
        {
            std::lock_guard<std::mutex> ek(e->cacheMutex);
            fr = e->frames;
        }
        if(!fr || fr->frames == 0) continue;
        int f = (int)((ms - e->startMs) / fr->frameMs);
        if(f < 0 || f >= fr->frames) continue;

        if(!layerUsed[li])
        {
            layerBuf[li].assign(nLeaves, Colors::Empty);
            layerUsed[li] = true;
        }
        std::vector<Color>& buf = layerBuf[li];
        size_t cols = fr->leaves.size();
        const Color* row = &fr->px[(size_t)f * cols];
        for(size_t c = 0; c < cols; c++)
        {
            const Color& src = row[c];
            if(src.a == 0) continue;
            int leaf = fr->leaves[c];
            if(leaf < 0 || leaf >= nLeaves) continue;
            Color& d = buf[leaf];
            if(d.a == 0) d = src;
            else d = Color(255, std::max(d.r, src.r), std::max(d.g, src.g), std::max(d.b, src.b));
        }
    }

    /* stack layers */
    bool any = false;
    for(int li = 0; li < nLayers; li++)
    {
        if(!layerUsed[li]) continue;
        const std::vector<Color>& buf = layerBuf[li];
        if(!any)
        {
            const Layer* layer = li < (int)snap.layers.size() ? &snap.layers[li] : nullptr;
            bool needsPartner = layer && li > 0 && MixRequiresPartner(*layer);
            for(int l = 0; l < nLeaves; l++)
            {
                if(buf[l].a && !needsPartner) leafColors[l] = buf[l];
            }
            any = true;
            continue;
        }
        const Layer& layer = snap.layers[li];
        bool needsPartner = MixRequiresPartner(layer);
        for(int l = 0; l < nLeaves; l++)
        {
            const Color& hi = buf[l];
            if(hi.a == 0) continue;
            Color& lo = leafColors[l];
            if(lo.a == 0)
            {
                if(!needsPartner) lo = hi;
            }
            else
            {
                lo = MixCombine(layer, hi, lo);
                lo.a = 255;
            }
        }
    }
}

/*---------------------------------------------------------*\
| Output                                                    |
\*---------------------------------------------------------*/
void Engine::SetOutputEnabled(bool en)
{
    if(!en && outputEnabled.load()) blackoutPending = true;
    outputEnabled = en;
    std::lock_guard<std::mutex> dk(deviceMutex);
    directSet.clear();
}

void Engine::SetLoop(bool en, double startMs, double endMs)
{
    loopStart = startMs;
    loopEnd = endMs;
    loopEnabled = en;
}

void Engine::SetPlayRange(double, double endMs)
{
    rangeEnd = endMs;
}

void Engine::Blackout()
{
    blackoutPending = true;
}

std::vector<Color> Engine::LastFrame() const
{
    std::lock_guard<std::mutex> lk(frameMutex);
    return lastFrame;
}

void Engine::WriteDevices(const CompositionSnapshot& snap, const std::vector<Color>& colors)
{
    if(!snap.tree) return;
    std::lock_guard<std::mutex> dk(deviceMutex);
    if(snap.tree.get() != liveTree) return;
    const std::vector<PatchEntry>& patch = snap.tree->patch;
    std::set<RGBControllerInterface*> touched;
    double mb = masterBrightness.load();
    double g  = gamma.load();
    std::vector<uint8_t> lut(256);
    for(int i = 0; i < 256; i++)
    {
        double v = i / 255.0;
        if(g != 1.0) v = std::pow(v, g);
        lut[i] = (uint8_t)std::clamp((int)std::lround(v * mb * 255.0), 0, 255);
    }

    for(size_t i = 0; i < patch.size() && i < colors.size(); i++)
    {
        RGBControllerInterface* c = patch[i].controller;
        if(!c) continue;
        if(!directSet.count(c))
        {
            for(unsigned int m = 0; m < c->GetModeCount(); m++)
            {
                if(c->GetModeName(m) == "Direct")
                {
                    c->SetActiveMode((int)m);
                    break;
                }
            }
            directSet.insert(c);
        }
        const Color& col = colors[i];
        uint8_t r = col.a ? lut[col.r] : 0;
        uint8_t gg = col.a ? lut[col.g] : 0;
        uint8_t b = col.a ? lut[col.b] : 0;
        if(patch[i].led < c->GetLEDCount()) c->SetColor(patch[i].led, ToRGBColor(r, gg, b));
        touched.insert(c);
    }
    for(RGBControllerInterface* c : touched) c->UpdateLEDs();
}

void Engine::OutputLoop()
{
    using clock = std::chrono::steady_clock;
    std::vector<Color> colors;
    double lastWritten = -1;
    bool   lastPlaying = false;
    bool   fineTimer   = false;
    auto   next        = clock::now();

    while(!stopping.load())
    {

        SnapshotPtr snap;
        {
            std::lock_guard<std::mutex> lk(snapMutex);
            snap = snapshot;
        }

        bool playing = playerObj.IsPlaying();
        double t = playing ? playerObj.PositionMs() : scrubMs.load();

        if(playing && snap)
        {
            double end = rangeEnd.load() >= 0 ? rangeEnd.load() : snap->lengthMs;
            if(loopEnabled.load() && loopEnd.load() > loopStart.load())
            {
                if(t >= loopEnd.load())
                {
                    playerObj.Play(loopStart.load());
                    t = loopStart.load();
                    enteredEffects.clear();
                }
            }
            else if(t >= end)
            {
                playerObj.Pause();
                t = end;
                playing = false;
                if(onPlaybackEnded) onPlaybackEnded();
            }
        }

        if(snap && snap->tree)
        {
            ComposeAt(*snap, t, colors);

            /* Launcher-style hooks fire once per effect entry during playback */
            if(playing && onEffectEntered)
            {
                for(const EffectPtr& e : snap->effects)
                {
                    if(e->startMs > t) break;
                    if(t < e->EndMs() && !enteredEffects.count(e->id))
                    {
                        enteredEffects.insert(e->id);
                        onEffectEntered(e);
                    }
                }
            }
            if(!playing && lastPlaying) enteredEffects.clear();

            {
                std::lock_guard<std::mutex> lk(frameMutex);
                lastFrame = colors;
            }
            lastFrameMs = t;

            if(blackoutPending.exchange(false))
            {
                std::vector<Color> black(colors.size(), Colors::Black);
                WriteDevices(*snap, black);
            }
            else if(outputEnabled.load())
            {
                WriteDevices(*snap, colors);
                lastWritten = t;
            }
        }
        lastPlaying = playing;

        /* one write per sequence frame while playing, on a drift-free clock; */
        /* 1 ms timer resolution while playing so 16 ms frames stay even      */
#ifdef _WIN32
        if(playing != fineTimer)
        {
            if(playing) timeBeginPeriod(1);
            else timeEndPeriod(1);
            fineTimer = playing;
        }
#endif
        int periodMs = playing ? std::max(10, snap ? snap->frameMs : 25) : 30;
        next += std::chrono::milliseconds(periodMs);
        auto now = clock::now();
        if(next < now) next = now;          /* fell behind: don't burst to catch up */
        std::this_thread::sleep_until(next);
    }
#ifdef _WIN32
    if(fineTimer) timeEndPeriod(1);
#endif
    (void)lastWritten;
}

}
