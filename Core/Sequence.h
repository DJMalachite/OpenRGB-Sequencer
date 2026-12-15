/*---------------------------------------------------------*\
| Sequence.h                                                |
|                                                           |
|   The timed sequence: effects on element rows, layers     |
|   with mixing filters, mark collections and audio.        |
\*---------------------------------------------------------*/

#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "ElementTree.h"
#include "Property.h"
#include "SeqColor.h"

namespace Seq
{

std::string NewId();

/*---------------------------------------------------------*\
| Marks                                                     |
\*---------------------------------------------------------*/
enum class MarkCollectionType
{
    Generic,
    Phoneme,
    Word,
    Phrase
};

struct Mark
{
    double      startMs    = 0;
    double      durationMs = 0;
    std::string text;
};

/* A reference flag on the time ruler (not used by effects) */
struct Marker
{
    double      ms    = 0;
    std::string name;
    Color       color = Color::FromRgb(255, 170, 0);
};

struct MarkCollection
{
    std::string         id;
    std::string         name        = "Marks";
    Color               color       = Colors::Yellow;
    MarkCollectionType  type        = MarkCollectionType::Generic;
    bool                visible     = true;
    bool                locked      = false;
    bool                showGrid    = true;
    int                 level       = 1;
    int                 lineWidth   = 1;
    bool                showMarkBar = true;
    std::vector<Mark>   marks;

    void                Sort();
    nlohmann::json      ToJson() const;
    static MarkCollection FromJson(const nlohmann::json& j);
};

/*---------------------------------------------------------*\
| Layers                                                    |
\*---------------------------------------------------------*/
enum class MixFilter
{
    HighestValue,       /* Vixen default layer behaviour       */
    ProportionalMix,
    Mask,
    MaskFill,
    IntensityOverlay,
    MultiplyColor,
    ColorChange,
    LumaKey,
    ChromaKey
};

const char*                 MixFilterName(MixFilter f);
std::vector<std::string>    MixFilterNames();

struct MixParams
{
    /* LumaKey + ChromaKey brightness window */
    double  lowerLimit      = 0.0;
    double  upperLimit      = 0.0;
    /* ChromaKey */
    Color   keyColor        = Colors::Lime;
    double  keyHue          = 120.0;
    double  keySaturation   = 1.0;
    double  hueTolerance    = 5.0;
    double  saturationTolerance = 0.05;
    bool    transparentOnZeroBrightness = true;
    /* MaskFill */
    bool    excludeZeroValues   = true;
    bool    requiresMixingPartner = false;
};

struct Layer
{
    std::string id;
    std::string name    = "Layer";
    MixFilter   filter  = MixFilter::HighestValue;
    MixParams   params;
    bool        enabled = true;
    bool        isDefault = false;

    nlohmann::json  ToJson() const;
    static Layer    FromJson(const nlohmann::json& j);
};

Color   MixCombine(const Layer& layer, const Color& high, const Color& low);
bool    MixRequiresPartner(const Layer& layer);

/*---------------------------------------------------------*\
| Rendered effect output                                    |
\*---------------------------------------------------------*/
struct EffectFrames
{
    int                 frames  = 0;
    int                 frameMs = 50;
    std::vector<int>    leaves;     /* tree leaf index per column       */
    std::vector<Color>  px;         /* frames * leaves.size(); a = present */

    Color&  At(int frame, int col)       { return px[(size_t)frame * leaves.size() + col]; }
    Color   At(int frame, int col) const { return px[(size_t)frame * leaves.size() + col]; }

    /* applied after any effect renders: last frame first, and/or LED order mirrored */
    void    Transform(bool reverse, bool invert);
};

using FramesPtr = std::shared_ptr<const EffectFrames>;

/*---------------------------------------------------------*\
| An effect placed on the timeline                          |
\*---------------------------------------------------------*/
struct EffectInstance
{
    std::string     id;
    std::string     typeId;
    double          startMs     = 0;
    double          durationMs  = 1000;
    NodeId          target;
    std::string     layerId;
    PropertyBag     props;
    bool            reverse     = false;    /* play the rendered frames backwards     */
    bool            invert      = false;    /* mirror the effect along its LEDs       */

    /* render cache (guarded by cacheMutex) */
    mutable std::mutex  cacheMutex;
    uint64_t            revision        = 1;
    uint64_t            renderedRevision = 0;
    FramesPtr           frames;
    bool                rendering       = false;

    double  EndMs() const { return startMs + durationMs; }
    void    Touch() { std::lock_guard<std::mutex> lk(cacheMutex); revision++; }

    nlohmann::json  ToJson() const;
};

using EffectPtr = std::shared_ptr<EffectInstance>;

/*---------------------------------------------------------*\
| Sequence                                                  |
\*---------------------------------------------------------*/
/*---------------------------------------------------------*\
| Beat grid: bar, beat and sub-beat lines on the timeline   |
\*---------------------------------------------------------*/
struct TempoGrid
{
    double  bpm          = 0;       /* 0 = no grid */
    double  offsetMs     = 0;       /* time of a bar start */
    int     beatsPerBar  = 4;
    int     subdivisions = 4;       /* lines per beat */
    bool    visible      = true;
    bool    snap         = true;

    bool    Active() const { return bpm > 0 && visible; }
    double  BeatMs() const { return 60000.0 / bpm; }
};

struct RowState
{
    bool    expanded = false;
    int     height   = 0;   /* 0 = default */
};

class Sequence
{
public:
    Sequence();

    std::string                 name        = "Untitled";
    std::string                 filePath;
    double                      lengthMs    = 60000;
    int                         frameMs     = 50;
    std::string                 audioPath;
    std::vector<MarkCollection> markCollections;
    std::vector<Marker>         markers;            /* ruler reference flags, time order */
    std::vector<Layer>          layers;             /* [0] = default (bottom) */
    std::vector<EffectPtr>      effects;
    std::map<NodeId, RowState>  rows;
    double                      zoomPxPerSec = 100;
    std::vector<std::pair<double,double>> loopRegion;
    TempoGrid                   grid;
    bool                        modified    = false;

    const Layer*        FindLayer(const std::string& id) const;
    int                 LayerIndex(const std::string& id) const;
    const MarkCollection* FindMarks(const std::string& id) const;
    MarkCollection*     FindMarks(const std::string& id);
    EffectPtr           FindEffect(const std::string& id) const;
    void                SortEffects();
    double              ContentEndMs() const;

    nlohmann::json      ToJson() const;
    bool                FromJson(const nlohmann::json& j, std::string& error);

    /* Effect props JSON needs the effect registry to rebuild schemas */
    static EffectPtr    EffectFromJson(const nlohmann::json& j);
};

using SequencePtr = std::shared_ptr<Sequence>;

}
