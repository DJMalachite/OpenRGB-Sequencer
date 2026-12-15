/*---------------------------------------------------------*\
| EffectBase.h                                              |
|                                                           |
|   Effect framework mirroring Vixen 3's BaseEffect and     |
|   PixelEffectBase. An effect renders, ahead of playback,  |
|   into fixed-interval frames for every LED under its      |
|   target node, exactly as Vixen pre-renders intents.      |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#pragma once

#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>
#include "ColorGradient.h"
#include "Curve.h"
#include "ElementTree.h"
#include "Property.h"
#include "SeqColor.h"
#include "Sequence.h"

namespace Seq
{

class AudioData;

/*---------------------------------------------------------*\
| Everything an effect needs to render                      |
\*---------------------------------------------------------*/
struct RenderContext
{
    TreePtr                         tree;
    NodeId                          target;
    std::string                     effectId;
    double                          startMs     = 0;
    double                          durationMs  = 0;
    int                             frameMs     = 50;
    /* the sequence's beat grid (bpm 0 when it has none) */
    double                          gridBpm     = 0;
    double                          gridOffsetMs = 0;
    int                             gridBeatsPerBar = 4;
    std::vector<MarkCollection>     marks;
    std::shared_ptr<const AudioData> audio;
    const std::atomic<bool>*        cancel      = nullptr;

    bool Cancelled() const { return cancel && cancel->load(); }
    const MarkCollection* FindMarks(const std::string& id) const;
};

/*---------------------------------------------------------*\
| System.Random look-alike (deterministic per effect)       |
\*---------------------------------------------------------*/
class Random
{
public:
    explicit Random(uint32_t seed = 12345) : eng(seed) {}
    int     Next()                      { return (int)(eng() & 0x7FFFFFFF); }
    int     Next(int maxExclusive)      { return maxExclusive <= 0 ? 0 : (int)(NextDouble() * maxExclusive); }
    int     Next(int minIncl, int maxExcl)
    {
        if(maxExcl <= minIncl) return minIncl;
        return minIncl + (int)(NextDouble() * ((long long)maxExcl - minIncl));
    }
    double  NextDouble()                { return std::uniform_real_distribution<double>(0.0, 1.0)(eng); }
private:
    std::mt19937 eng;
};

/*---------------------------------------------------------*\
| Common Vixen enums                                        |
\*---------------------------------------------------------*/
enum class StringOrientation { Horizontal = 0, Vertical = 1 };
enum class TargetPositioning { Strings = 0, Locations = 1 };

inline const std::vector<std::string>& OrientationNames()
{
    static const std::vector<std::string> n = {"Horizontal", "Vertical"};
    return n;
}

inline const std::vector<std::string>& PositioningNames()
{
    static const std::vector<std::string> n = {"Strings", "Locations"};
    return n;
}

struct Point
{
    int X = 0;
    int Y = 0;
};

struct PointF
{
    double X = 0;
    double Y = 0;
};

/*---------------------------------------------------------*\
| Pixel frame buffer, 0,0 at lower left                     |
\*---------------------------------------------------------*/
class PixelFrameBuffer
{
public:
    PixelFrameBuffer(int w, int h, Color base = Colors::Transparent);

    void    ClearBuffer();
    void    ClearBuffer(double level);
    void    SetPixel(int x, int y, const Color& c)
    {
        if(x >= 0 && x < wi && y >= 0 && y < ht) px[(size_t)x * ht + y] = c;
    }
    void    SetPixel(int x, int y, const HSV& hsv) { SetPixel(x, y, hsv.ToRGB()); }
    Color   GetColorAt(int x, int y) const
    {
        if(x >= 0 && x < wi && y >= 0 && y < ht) return px[(size_t)x * ht + y];
        return Colors::Transparent;
    }
    int     Width()  const { return wi; }
    int     Height() const { return ht; }

private:
    int                 wi;
    int                 ht;
    Color               baseColor;
    std::vector<Color>  px;
};

/*---------------------------------------------------------*\
| Effect                                                    |
\*---------------------------------------------------------*/
class Effect
{
public:
    virtual ~Effect() = default;

    /* Describe the properties (called once per type) */
    virtual void    BuildSchema(PropertySchema& s) = 0;

    /* Adjust defaults for a freshly placed effect */
    virtual void    InitForTarget(PropertyBag& props, const ElementTree& tree, const NodeId& target);

    /* Render; fills `out` with frames for every leaf under the target */
    void            Render(const PropertyBag& props, const RenderContext& ctx, EffectFrames& out);

    /* Live playback hook for effects with side effects (Launcher) */
    virtual void    OnPlaybackEnter(const PropertyBag&) {}

    /* Pixel effects render to a 2D buffer */
    virtual bool    IsPixelEffect() const { return false; }

protected:
    virtual void    DoRender() = 0;

    /*-----------------------------------------------------*\
    | State during render                                   |
    \*-----------------------------------------------------*/
    const PropertyBag*      P   = nullptr;
    const RenderContext*    Ctx = nullptr;
    EffectFrames*           Out = nullptr;
    const ElementTree*      Tree = nullptr;
    std::vector<NodeId>     TargetNodes;
    double                  TimeSpanMs = 0;
    int                     FrameTime  = 50;
    Random                  Rand;
    std::unordered_map<int, int> LeafToCol;

    bool    Cancelled() const { return Ctx && Ctx->Cancelled(); }

    /*-----------------------------------------------------*\
    | BaseEffect helpers                                    |
    \*-----------------------------------------------------*/
    int     GetNumberFrames() const;
    double  GetEffectTimeIntervalPosition(int frame) const;
    double  GetEffectTimeIntervalPositionMs(double ms) const { return TimeSpanMs <= 0 ? 0 : ms / TimeSpanMs; }
    double  GetRemainingTime(int frame) const;

    static double ConvertRange(double oStart, double oEnd, double nStart, double nEnd, double value)
    {
        double scale = (nEnd - nStart) / (oEnd - oStart);
        return nStart + (value - oStart) * scale;
    }
    static double ScaleCurveToValue(double value, double maximum, double minimum)
    {
        return ConvertRange(0, 100, minimum, maximum, value);
    }
    static double ScaleValueToCurve(double value, double maximum, double minimum)
    {
        return ConvertRange(minimum, maximum, 0, 100, value);
    }

    std::vector<NodeId> GetNodesAtEffectDepth(const NodeId& node, int depth) const { return Tree->NodesAtDepth(node, depth); }
    int     DetermineDepth() const;

    /*-----------------------------------------------------*\
    | Output writers                                        |
    \*-----------------------------------------------------*/
    int     ColForLeaf(int leafIndex) const;

    /* HTP-combine a colour into one LED for one frame */
    void    Put(int frame, int col, const Color& c);

    /* LightingIntent: linear colour + intensity ramp over   */
    /* [startMs, startMs + durMs) for every leaf of `node`.  */
    void    AddIntent(const NodeId& node, double startMs, double durMs,
                      const Color& c0, const Color& c1, double i0, double i1);
    void    AddIntentLeaves(const std::vector<int>& cols, double startMs, double durMs,
                            const Color& c0, const Color& c1, double i0, double i1);

    /* Pulse renderer: gradient over time, curve as level */
    void    AddPulse(const NodeId& node, double startMs, double durMs,
                     const Curve& level, const ColorGradient& grad, bool allowZero = false);

    std::vector<int> ColsForNode(const NodeId& node) const;

    /* Marks helpers */
    std::vector<Mark> MarksInEffect(const std::string& collectionId) const;
};

/*---------------------------------------------------------*\
| Pixel effect (PixelEffectBase port)                       |
\*---------------------------------------------------------*/
class PixelEffect : public Effect
{
public:
    bool    IsPixelEffect() const override { return true; }
    void    InitForTarget(PropertyBag& props, const ElementTree& tree, const NodeId& target) override;

protected:
    /* Adds the Setup properties (Orientation, Positioning) */
    void    AddSetupProperties(PropertySchema& s, StringOrientation defOrientation = StringOrientation::Vertical, bool allowLocations = true);

    virtual void    SetupRender() = 0;
    virtual void    RenderEffect(int frameNum, PixelFrameBuffer& frameBuffer) = 0;
    virtual void    CleanUpRender() {}

    void    DoRender() override;

    int     BufferWi = 0;
    int     BufferHt = 0;
    int     BufferWiOffset = 0;
    int     BufferHtOffset = 0;
    int     StringCount = 0;
    int     MaxPixelsPerString = 0;
    std::vector<int> StringPixelCounts;
    StringOrientation   Orientation = StringOrientation::Vertical;
    TargetPositioning   Positioning = TargetPositioning::Strings;

    Color   BaseColor = Colors::Transparent;
    bool    UseBaseColor = false;
    Curve   BaseLevelCurve = Curve(Curve::Type::Flat100);

    /*-----------------------------------------------------*\
    | PixelEffectBase helpers                               |
    \*-----------------------------------------------------*/
    static double CalculateAcceleration(double ratio, double accel);
    static double GetStepAngle(int width, int height);
    static bool   IsAngleBetween(double a, double b, double n);
    static double DegreesDiffernce(double a1, double a2);
    static double GetAngleDegree(const Point& origin, int x, int y);
    static double DistanceFromPoint(const Point& origin, int x, int y);
    static double DistanceFromPoint(const Point& origin, const Point& p);
    static double AddDegrees(double angle, double degrees);
};

/*---------------------------------------------------------*\
| Registry                                                  |
\*---------------------------------------------------------*/
struct EffectTypeInfo
{
    std::string                             id;
    std::string                             name;
    std::string                             group;      /* Basic Lighting, Pixel Lighting, Audio, Device */
    Color                                   uiColor;
    std::string                             description;
    std::function<std::unique_ptr<Effect>()> create;
};

class EffectRegistry
{
public:
    static bool                         Register(EffectTypeInfo info);
    static const std::vector<EffectTypeInfo>& All();
    static const EffectTypeInfo*        Find(const std::string& id);
    static std::shared_ptr<PropertySchema> Schema(const std::string& id);
    static PropertyBag                  NewProps(const std::string& id);
};

#define SEQ_REGISTER_EFFECT(Class, Id, Name, Group, R, G, B, Desc)                         \
    static const bool Class##_registered = ::Seq::EffectRegistry::Register(               \
        {Id, Name, Group, ::Seq::Color(255, R, G, B), Desc,                               \
         []() -> std::unique_ptr<::Seq::Effect> { return std::make_unique<Class>(); }});

/*---------------------------------------------------------*\
| Shared small maths used across ports                      |
\*---------------------------------------------------------*/
constexpr double PI  = 3.14159265358979323846;
constexpr double PI2 = PI * 2.0;

inline double DegToRad(double d) { return d * PI / 180.0; }
inline int    RoundInt(double v) { return (int)std::lround(v); }

/* .NET Math.Round uses banker's rounding by default */
inline double BankersRound(double v)
{
    double r = std::round(v);
    if(std::fabs(v - std::trunc(v)) == 0.5)
    {
        r = 2.0 * std::round(v / 2.0);
    }
    return r;
}

}
