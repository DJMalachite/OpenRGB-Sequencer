/*---------------------------------------------------------*\
| Engine.h                                                  |
|                                                           |
|   Background effect rendering, layer composition and the  |
|   output thread that drives OpenRGB devices in time with  |
|   the audio clock.                                        |
\*---------------------------------------------------------*/

#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
#include "Audio.h"
#include "ElementTree.h"
#include "Sequence.h"

namespace Seq
{

struct CompositionSnapshot
{
    TreePtr                     tree;
    std::vector<Layer>          layers;
    std::vector<EffectPtr>      effects;        /* sorted by start */
    std::vector<int>            effectLayer;    /* layer index per effect */
    double                      lengthMs = 0;
    int                         frameMs  = 50;
};

using SnapshotPtr = std::shared_ptr<const CompositionSnapshot>;

class Engine
{
public:
    Engine();
    ~Engine();

    Player&     player() { return playerObj; }

    /*-----------------------------------------------------*\
    | Inputs from the GUI thread                            |
    \*-----------------------------------------------------*/
    void        SetTree(TreePtr tree);
    void        DetachDevices();            /* rescan started: stop touching controllers */
    TreePtr     Tree() const;
    void        SetSequence(SequencePtr seq);
    void        Rebuild();                  /* sequence edited: new snapshot, queue renders */
    void        Invalidate(const EffectPtr& e);
    void        InvalidateAll();

    /*-----------------------------------------------------*\
    | Render progress                                       |
    \*-----------------------------------------------------*/
    int         PendingRenders() const;
    std::function<void()> onRenderDone;     /* called on a worker thread */

    /*-----------------------------------------------------*\
    | Composition                                           |
    \*-----------------------------------------------------*/
    void        ComposeAt(double ms, std::vector<Color>& leafColors) const;
    static void ComposeAt(const CompositionSnapshot& snap, double ms, std::vector<Color>& leafColors);

    /*-----------------------------------------------------*\
    | Output                                                |
    \*-----------------------------------------------------*/
    void        SetOutputEnabled(bool en);
    bool        OutputEnabled() const { return outputEnabled.load(); }
    void        SetScrubMs(double ms) { scrubMs = ms; }
    void        SetLoop(bool en, double startMs, double endMs);
    void        SetPlayRange(double startMs, double endMs);   /* end < 0 = sequence end */
    void        SetMasterBrightness(double b) { masterBrightness = b; }
    void        SetGamma(double g) { gamma = g; }
    void        Blackout();

    /* Last composed frame, for the preview */
    std::vector<Color> LastFrame() const;
    double      LastFrameMs() const { return lastFrameMs.load(); }

    std::function<void()> onPlaybackEnded;  /* called on output thread */
    std::function<void(const EffectPtr&)> onEffectEntered;  /* Launcher hook, output thread */

    void        Shutdown();

private:
    Player                      playerObj;

    mutable std::mutex          snapMutex;
    SnapshotPtr                 snapshot;
    std::shared_ptr<const std::vector<MarkCollection>> marksSnap;   /* copied in Rebuild (GUI thread) */
    TreePtr                     tree;
    SequencePtr                 sequence;

    /* render queue */
    mutable std::mutex          queueMutex;
    std::condition_variable     queueCv;
    std::deque<EffectPtr>       queue;
    std::set<EffectInstance*>   queued;
    std::vector<std::thread>    workers;
    std::atomic<bool>           stopping{false};
    std::atomic<int>            active{0};
    std::atomic<bool>           cancelGeneration{false};
    void        WorkerLoop();
    void        QueueRenderLocked(const EffectPtr& e);

    /* output */
    std::thread                 outputThread;
    std::atomic<bool>           outputEnabled{false};
    std::atomic<double>         scrubMs{0};
    std::atomic<double>         masterBrightness{1.0};
    std::atomic<double>         gamma{1.0};
    std::atomic<bool>           loopEnabled{false};
    std::atomic<double>         loopStart{0};
    std::atomic<double>         loopEnd{0};
    std::atomic<double>         rangeEnd{-1};
    std::atomic<bool>           blackoutPending{false};
    mutable std::mutex          frameMutex;
    std::vector<Color>          lastFrame;
    std::atomic<double>         lastFrameMs{0};
    std::set<RGBControllerInterface*> directSet;
    std::mutex                  deviceMutex;
    const ElementTree*          liveTree = nullptr;
    std::set<std::string>       enteredEffects;
    void        OutputLoop();
    void        WriteDevices(const CompositionSnapshot& snap, const std::vector<Color>& colors);
};

}
