/*---------------------------------------------------------*\
| Liquid                                                    |
|   Ported from Vixen 3 Liquid (Vixen.Modules/Effect/Liquid: |
|   Liquid.cs, LiquidData.cs, Emitter.cs, EmitterData.cs,   |
|   EmitterCollection.cs, IEmitter.cs, LiquidDescriptor.cs, |
|   LiquidFunWrapper.cpp/.h).                               |
|                                                           |
|   Vixen drives Google's LiquidFun (Box2D particle) engine |
|   through a C++/CLI wrapper. LiquidFun is not available   |
|   here, so this file carries a self-contained re-         |
|   implementation of the parts of b2ParticleSystem the     |
|   wrapper exercises: single particles (no groups), world  |
|   gravity (0,-10), particle iterations = 3, contacts,     |
|   weights, viscous / powder / tensile / static pressure / |
|   pressure / damping / colour mixing solvers, velocity    |
|   limiting, static box barriers (body contacts and ray    |
|   cast collision) and destruction by age, all with        |
|   LiquidFun's default b2ParticleSystemDef constants.      |
|                                                           |
|   Copyright Vixen Team, BSD-style licence; LiquidFun is   |
|   Copyright Google Inc., zlib licence. See                |
|   THIRD_PARTY_NOTICES.md.                                 |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include "AudioHelper.h"
#include "Audio.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>

namespace Seq
{

namespace
{

/*---------------------------------------------------------*\
| Vixen enums (IEmitter.cs)                                 |
\*---------------------------------------------------------*/
enum LiquidParticleType
{
    LptElastic = 0, LptPowder, LptTensile, LptSpring, LptViscous,
    LptStaticPressure, LptWater, LptReactive, LptRepulsive
};

enum LiquidEdgeHandling   { LehBounce = 0, LehWrap = 1 };
enum LiquidNozzleMovement { LnmFixedAngle = 0, LnmOscillate, LnmSpinClockwise, LnmSpinCounterClockwise };
enum LiquidFlowControl    { LfcContinuous = 0, LfcPulsating, LfcUseMarks, LfcMusical };

const std::vector<std::string>& LiquidParticleTypeNames()
{
    static const std::vector<std::string> n = {"Elastic", "Powder", "Tensile", "Spring", "Viscous",
                                               "Static Pressure", "Water", "Reactive", "Repulsive"};
    return n;
}

/*---------------------------------------------------------*\
| Liquid.cs constants                                       |
\*---------------------------------------------------------*/
constexpr int LiquidSpacing                     = 50;
constexpr int LiquidMaxEmitterAnimateSpeed      = 10;
constexpr int LiquidMaxEmitterLifeTime          = 1000;
constexpr int LiquidMaxEmitterParticleVelocity  = 100;
constexpr int LiquidMaxEmitterSourceSize        = 100;
constexpr int LiquidMaxEmitterFlow              = 200;
constexpr int LiquidMaxEmitterMusicFlow         = 100;

/*---------------------------------------------------------*\
| Emitter property schema (Emitter.cs; new-item defaults    |
| are the Emitter() constructor's)                          |
\*---------------------------------------------------------*/
void LiquidEmitterSchema(PropertySchema& s)
{
    const std::string cat = "Emitter";

    s.Enum("ParticleType", "Particle Type", cat, LptWater, LiquidParticleTypeNames()).description =
        "Type of particles emitted by the emitter.";

    s.Bool("UseColorArray", "Use Color List", cat, false).description =
        "Colours the particles from the effect's colour list instead of the particle colour.";

    PropDesc& fpc = s.Int("FramesPerColor", "Frames Per Color", cat, 3, 1, 60);
    fpc.description = "How many frames of each colour in the colour list are emitted.";
    fpc.visible = [](const PropertyBag& b) { return b.B("UseColorArray"); };

    PropDesc& col = s.Gradient("Color", "Particle Color", cat, ColorGradient(Colors::White));
    col.description = "Colour of the emitter's particles over the duration of the effect.";
    col.visible = [](const PropertyBag& b) { return !b.B("UseColorArray"); };

    s.CurveP("Brightness", "Emitter Brightness", cat, Curve(100.0)).description =
        "Brightness of the emitter colour.";

    s.CurveP("Lifetime", "Particle Lifetime", cat, Curve(Curve::Type::Flat100)).description =
        "Lifetime of the emitter particles (100 = 10 seconds).";

    s.CurveP("ParticleVelocity", "Particle Velocity", cat, Curve(100.0)).description =
        "Velocity of the particles leaving the nozzle.";

    s.Bool("Animate", "Animate", cat, false).description =
        "Whether the emitter moves around the display element.";

    PropDesc& rsp = s.Bool("RandomStartingPosition", "Random Starting Position", cat, true);
    rsp.description = "Whether the starting position of an animated emitter is random.";
    rsp.visible = [](const PropertyBag& b) { return b.B("Animate"); };

    PropDesc& axs = s.Int("AnimateXStart", "Animate X Start", cat, 0, 0, 100);
    axs.description = "Starting X position of an animated emitter (0 = left, 100 = right).";
    axs.visible = [](const PropertyBag& b) { return b.B("Animate") && !b.B("RandomStartingPosition"); };

    PropDesc& ays = s.Int("AnimateYStart", "Animate Y Start", cat, 0, 0, 100);
    ays.description = "Starting Y position of an animated emitter (0 = bottom, 100 = top).";
    ays.visible = [](const PropertyBag& b) { return b.B("Animate") && !b.B("RandomStartingPosition"); };

    PropDesc& eh = s.Enum("EdgeHandling", "Edge Handling", cat, LehBounce, {"Bounce", "Wrap"});
    eh.description = "How an animated emitter behaves when it reaches the edge of the element.";
    eh.visible = [](const PropertyBag& b) { return b.B("Animate"); };

    PropDesc& vx = s.CurveP("VelocityX", "Velocity X", cat, Curve(10.0));
    vx.description = "Velocity of the emitter in the X direction.";
    vx.visible = [](const PropertyBag& b) { return b.B("Animate"); };

    PropDesc& vy = s.CurveP("VelocityY", "Velocity Y", cat, Curve(10.0));
    vy.description = "Velocity of the emitter in the Y direction.";
    vy.visible = [](const PropertyBag& b) { return b.B("Animate"); };

    PropDesc& x = s.CurveP("X", "X Position", cat, Curve(50.0));
    x.description = "Position of a stationary emitter in the X direction.";
    x.visible = [](const PropertyBag& b) { return !b.B("Animate"); };

    PropDesc& y = s.CurveP("Y", "Y Position", cat, Curve(50.0));
    y.description = "Position of a stationary emitter in the Y direction.";
    y.visible = [](const PropertyBag& b) { return !b.B("Animate"); };

    s.CurveP("SourceSize", "Nozzle Size", cat, Curve(0.0)).description =
        "Size (width) of the emitter's nozzle.";

    s.Enum("NozzleMovement", "Nozzle Movement", cat, LnmFixedAngle,
           {"Fixed Angle", "Oscillate", "Spin Clockwise", "Spin Counter Clockwise"}).description =
        "Controls how the nozzle angle moves.";

    PropDesc& na = s.CurveP("NozzleAngle", "Nozzle Angle", cat, Curve(75.0));
    na.description = "Angle of the emitter's nozzle (0..100 = 0..360 degrees).";
    na.visible = [](const PropertyBag& b) { return b.I("NozzleMovement") == LnmFixedAngle; };

    PropDesc& osa = s.Int("OscillateStartAngle", "Oscillate Start Angle", cat, 0, 0, 360);
    osa.description = "Start angle in degrees of the nozzle oscillation.";
    osa.visible = [](const PropertyBag& b) { return b.I("NozzleMovement") == LnmOscillate; };

    PropDesc& oea = s.Int("OscillateEndAngle", "Oscillate End Angle", cat, 90, 0, 360);
    oea.description = "End angle in degrees of the nozzle oscillation.";
    oea.visible = [](const PropertyBag& b) { return b.I("NozzleMovement") == LnmOscillate; };

    PropDesc& os = s.CurveP("OscillationSpeed", "Nozzle Speed", cat, Curve(5.0));
    os.description = "Speed of rotation of the nozzle when oscillating or spinning.";
    os.visible = [](const PropertyBag& b) { return b.I("NozzleMovement") != LnmFixedAngle; };

    s.Enum("FlowControl", "Flow Control", cat, LfcContinuous,
           {"Continuous", "Pulsating", "Use Marks", "Musical"}).description =
        "Determines how the flow of the emitter is controlled.";

    PropDesc& on = s.Int("OnTime", "Emitter On Time", cat, 2000, 50, 10000);
    on.description = "Time in milliseconds the pulsating emitter is on.";
    on.visible = [](const PropertyBag& b) { return b.I("FlowControl") == LfcPulsating; };

    PropDesc& off = s.Int("OffTime", "Emitter Off Time", cat, 2000, 50, 10000);
    off.description = "Time in milliseconds the pulsating emitter is off.";
    off.visible = [](const PropertyBag& b) { return b.I("FlowControl") == LfcPulsating; };

    PropDesc& fl = s.CurveP("Flow", "Flow", cat, Curve(10.0));
    fl.description = "Flow of the emitter (100 = 200 particles per frame).";
    fl.visible = [](const PropertyBag& b)
    {
        int f = b.I("FlowControl");
        return f == LfcPulsating || f == LfcContinuous;
    };

    PropDesc& mc = s.MarkCollection("MarkCollectionId", "Mark Collection", cat);
    mc.description = "Mark collection that turns the emitter on for the duration of each mark.";
    mc.visible = [](const PropertyBag& b) { return b.I("FlowControl") == LfcUseMarks; };
}

/* An emitter item with LiquidData's EmitterData() defaults */
BagPtr MakeLiquidDataEmitter()
{
    auto sub = std::make_shared<PropertySchema>();
    LiquidEmitterSchema(*sub);
    BagPtr b = std::make_shared<PropertyBag>(sub);
    b->Set("Color", ColorGradient(Colors::Blue));
    b->Set("ParticleVelocity", Curve(50.0));
    b->Set("Y", Curve(90.0));
    return b;
}

/*---------------------------------------------------------*\
| IMarkCollection.MarksInclusiveOfTime                      |
\*---------------------------------------------------------*/
std::vector<Mark> LiquidMarksInclusiveOfTime(const MarkCollection& mc, double start, double end)
{
    std::vector<Mark> sorted = mc.marks;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Mark& a, const Mark& b) { return a.startMs < b.startMs; });
    std::vector<Mark> out;
    for(const Mark& m : sorted)
    {
        if(m.startMs + m.durationMs < start) continue;
        if(m.startMs > end) break;
        out.push_back(m);
    }
    return out;
}

/*---------------------------------------------------------*\
| Runtime emitter: IEmitter properties + render state       |
\*---------------------------------------------------------*/
struct LiquidEmitter
{
    int             ParticleType    = LptWater;
    bool            UseColorArray   = false;
    int             FramesPerColor  = 3;
    ColorGradient   Color;
    Curve           Brightness;
    Curve           Lifetime;
    Curve           ParticleVelocity;
    bool            Animate         = false;
    bool            RandomStartingPosition = true;
    int             AnimateXStart   = 0;
    int             AnimateYStart   = 0;
    int             EdgeHandling    = LehBounce;
    Curve           VelocityX;
    Curve           VelocityY;
    Curve           X;
    Curve           Y;
    Curve           Flow;
    Curve           SourceSize;
    int             NozzleMovement  = LnmFixedAngle;
    Curve           NozzleAngle;
    int             OscillateStartAngle = 0;
    int             OscillateEndAngle   = 90;
    Curve           OscillationSpeed;
    int             FlowControl     = LfcContinuous;
    const MarkCollection* Marks     = nullptr;
    int             OnTime          = 2000;
    int             OffTime         = 2000;

    /* Render state (Emitter() constructor values) */
    int             IntAngle        = 5;
    bool            OscillationClockwise = true;
    int             AngleOscillationDelta = 5;
    double          LocationX       = 0;
    double          LocationY       = 0;
    double          VelX            = 1;
    double          VelY            = 1;
    bool            On              = true;
    int             OnTimer         = 0;
    int             OffTimer        = 0;
    int             FrameColorCounter = 0;
    int             ColorArrayIndex = 0;
};

/* LiquidFunWrapper.h EmitterWrapper */
struct LiquidEmitterWrapper
{
    int     X           = 0;
    int     Y           = 0;
    Color   Col;
    int     Lifetime    = 0;
    int     Velocity    = 0;
    int     SourceSize  = 0;
    int     Flow        = 0;
    int     ParticleType = LptWater;
    int     Angle       = 0;
};

/*---------------------------------------------------------*\
| LiquidFun particle flags used by the wrapper              |
\*---------------------------------------------------------*/
enum : uint32_t
{
    LfWater          = 0,
    LfSpring         = 1 << 3,
    LfElastic        = 1 << 4,
    LfViscous        = 1 << 5,
    LfPowder         = 1 << 6,
    LfTensile        = 1 << 7,
    LfColorMixing    = 1 << 8,
    LfStaticPressure = 1 << 11,
    LfReactive       = 1 << 12,
    LfRepulsive      = 1 << 13,
};

uint32_t LiquidConvertParticleType(int t)
{
    switch(t)
    {
        case LptElastic:        return LfElastic;
        case LptPowder:         return LfPowder;
        case LptTensile:        return LfTensile;
        case LptSpring:         return LfSpring;
        case LptViscous:        return LfViscous;
        case LptStaticPressure: return LfStaticPressure;
        case LptReactive:       return LfReactive;
        case LptRepulsive:      return LfRepulsive;
        default:                return LfWater;
    }
}

/*---------------------------------------------------------*\
| b2ParticleColor <-> b2Color conversions (float maths)     |
\*---------------------------------------------------------*/
inline uint8_t LiquidToParticleByte(int channel)
{
    volatile float f = (float)channel / 255.0f;       /* b2Color(R / (float)MaxColorIntensity) */
    float v = 255.0f * f;                              /* b2ParticleColor::Set                  */
    if(v < 0) v = 0;
    if(v > 255) v = 255;
    return (uint8_t)v;
}

inline int LiquidFromParticleByte(uint8_t b)
{
    volatile float f = (1.0f / 255.0f) * (float)b;     /* b2ParticleColor::GetColor             */
    return (int)(f * 255.0f);                          /* (int)(c.r * MaxColorIntensity)        */
}

/*---------------------------------------------------------*\
| LiquidWorld: b2World + one b2ParticleSystem as set up by  |
| LiquidFunWrapper (defaults of b2ParticleSystemDef).       |
\*---------------------------------------------------------*/
class LiquidWorld
{
public:
    /* b2ParticleSystemDef defaults and b2Settings constants */
    static constexpr float Density                 = 1.0f;
    static constexpr float GravityY                = -10.0f;
    static constexpr float PressureStrength        = 0.05f;
    static constexpr float DampingStrength         = 1.0f;
    static constexpr float ViscousStrength         = 0.25f;
    static constexpr float PowderStrength          = 0.5f;
    static constexpr float SurfaceTensionPressureStrength = 0.2f;
    static constexpr float SurfaceTensionNormalStrength   = 0.2f;
    static constexpr float StaticPressureStrength  = 0.2f;
    static constexpr float StaticPressureRelaxation = 0.2f;
    static constexpr int   StaticPressureIterations = 8;
    static constexpr float ColorMixingStrength     = 0.5f;
    static constexpr float MinParticleWeight       = 1.0f;
    static constexpr float MaxParticlePressure     = 0.25f;
    static constexpr float MaxParticleForce        = 0.5f;
    static constexpr float ParticleStride          = 0.75f;
    static constexpr float LinearSlop              = 0.005f;
    static constexpr float PolygonRadius           = 2.0f * 0.005f;
    static constexpr int   ParticleIterations      = 3;
    static constexpr int   MaxParticleCount        = 100000;

    void Initialize(int w, int h, bool bottom, bool top, bool left, bool right, int particleSize)
    {
        width  = w;
        height = h;
        radius = (float)particleSize / 1000.0f;
        if(radius <= 0) radius = 0.001f;
        diameter    = 2.0f * radius;
        invDiameter = 1.0f / diameter;
        elapsed     = 0;
        Clear();
        barriers.clear();
        if(bottom) CreateBarrier((float)width / 2.0f, -1.0f, (float)width, 0.001f);
        if(top)    CreateBarrier((float)width / 2.0f, height + 1.0f, (float)width, 0.001f);
        if(left)   CreateBarrier(-1.0f, (float)height / 2.0f, 0.001f, (float)height);
        if(right)  CreateBarrier((float)width + 1.0f, (float)height / 2.0f, 0.001f, (float)height);
    }

    void Clear()
    {
        px.clear(); py.clear(); vx.clear(); vy.clear();
        cr.clear(); cg.clear(); cb.clear();
        flags.clear(); expire.clear(); staticPressure.clear();
    }

    int Count() const { return (int)px.size(); }

    /*-----------------------------------------------------*\
    | LiquidFunWrapper::StepWorld                           |
    \*-----------------------------------------------------*/
    void StepWorld(float stepSeconds, bool mixColors, const std::vector<LiquidEmitterWrapper>& emitters, Random& rnd)
    {
        Solve(stepSeconds);

        /*-------------------------------------------------*\
        | SetDestructionByAge(true): when the system is     |
        | full, the particles closest to expiry make room.  |
        \*-------------------------------------------------*/
        long long incoming = 0;
        for(const LiquidEmitterWrapper& e : emitters) incoming += std::max(e.Flow, 0);
        long long overflow = (long long)px.size() + incoming - MaxParticleCount;
        if(overflow > 0 && !px.empty())
        {
            size_t k = (size_t)std::min<long long>(overflow, (long long)px.size());
            std::vector<size_t> order(px.size());
            std::iota(order.begin(), order.end(), (size_t)0);
            std::nth_element(order.begin(), order.begin() + (k - 1), order.end(),
                             [this](size_t a, size_t b) { return expire[a] < expire[b]; });
            std::vector<char> kill(px.size(), 0);
            for(size_t i = 0; i < k; i++) kill[order[i]] = 1;
            Compact(kill);
        }

        for(const LiquidEmitterWrapper& e : emitters)
        {
            CreateParticles(e.X, e.Y, e.Angle, e.Velocity, e.Flow, e.Lifetime,
                            LiquidToParticleByte(e.Col.r), LiquidToParticleByte(e.Col.g), LiquidToParticleByte(e.Col.b),
                            e.ParticleType, mixColors, e.SourceSize, rnd);
        }

        /* Destroy particles outside the viewable area */
        std::vector<char> kill(px.size(), 0);
        bool any = false;
        for(size_t i = 0; i < px.size(); i++)
        {
            if(!std::isfinite(px[i]) || !std::isfinite(py[i])) { kill[i] = 1; any = true; continue; }
            int x = (int)px[i];
            int y = (int)py[i];
            if(y < -1 || x < -1 || x > width + 1) { kill[i] = 1; any = true; }
        }
        if(any) Compact(kill);
    }

    /* LiquidFunWrapper::GetParticles: rounded position + colour */
    template<typename F> void ForEachParticle(F f) const
    {
        for(size_t i = 0; i < px.size(); i++)
        {
            int x = (int)BankersRound((double)px[i]);
            int y = (int)BankersRound((double)py[i]);
            f(x, y, Color(255, (uint8_t)LiquidFromParticleByte(cr[i]), (uint8_t)LiquidFromParticleByte(cg[i]),
                          (uint8_t)LiquidFromParticleByte(cb[i])));
        }
    }

private:
    struct Barrier { float cx, cy, hx, hy; };
    struct Contact { int a, b; float w, nx, ny; uint32_t flags; };
    struct BodyContact { int a; float w, nx, ny; };     /* normal points into the body */

    int     width = 0, height = 0;
    float   radius = 0.5f, diameter = 1.0f, invDiameter = 1.0f;
    double  elapsed = 0;
    std::vector<Barrier> barriers;

    std::vector<float>    px, py, vx, vy;
    std::vector<uint8_t>  cr, cg, cb;
    std::vector<uint32_t> flags;
    std::vector<double>   expire;
    std::vector<float>    staticPressure;

    /* scratch */
    std::vector<float>    weight, accumulation, acc2x, acc2y;
    std::vector<Contact>  contacts;
    std::vector<BodyContact> bodyContacts;
    std::vector<std::pair<uint64_t, int>> proxies;

    void CreateBarrier(float x, float y, float w, float h)
    {
        barriers.push_back({x, y, w / 2.0f, h / 2.0f});
    }

    void Compact(const std::vector<char>& kill)
    {
        size_t j = 0;
        for(size_t i = 0; i < px.size(); i++)
        {
            if(kill[i]) continue;
            if(i != j)
            {
                px[j] = px[i]; py[j] = py[i]; vx[j] = vx[i]; vy[j] = vy[i];
                cr[j] = cr[i]; cg[j] = cg[i]; cb[j] = cb[i];
                flags[j] = flags[i]; expire[j] = expire[i]; staticPressure[j] = staticPressure[i];
            }
            j++;
        }
        px.resize(j); py.resize(j); vx.resize(j); vy.resize(j);
        cr.resize(j); cg.resize(j); cb.resize(j);
        flags.resize(j); expire.resize(j); staticPressure.resize(j);
    }

    /*-----------------------------------------------------*\
    | LiquidFunWrapper::CreateParticles                     |
    \*-----------------------------------------------------*/
    void CreateParticles(int x, int y, int direction, int velocity, int flow, int lifetime,
                         uint8_t r, uint8_t g, uint8_t b, int particleType, bool mixcolors,
                         int sourceSize, Random& rnd)
    {
        const float TWO_PI = (float)(2.0 * PI);
        float positionX = (float)x;
        float positionY = (float)y;

        float velocityX = (float)(velocity * 10.0 * std::cos(TWO_PI * direction / 360.0));
        float velocityY = (float)(velocity * 10.0 * std::sin(TWO_PI * direction / 360.0));

        float velocityVariation = (float)(rnd.NextDouble() * 0.1);
        velocityVariation -= velocityVariation / 2.0f;
        velocityX -= velocityX * velocityVariation;
        velocityY -= velocityY * velocityVariation;

        float particleLifetime = lifetime / 100.0f;

        uint32_t pflags = LiquidConvertParticleType(particleType);
        if(mixcolors) pflags |= LfColorMixing;

        for(int i = 0; i < flow; i++)
        {
            float posX, posY;
            if(sourceSize == 0)
            {
                const float angle    = (float)(rnd.NextDouble() * 2.0 * PI);
                const float distance = (float)rnd.NextDouble();
                float ux = (float)std::sin(angle);
                float uy = (float)std::cos(angle);
                posX = (float)(positionX + ux * distance * 0.5);
                posY = (float)(positionY + uy * distance * 0.5);
            }
            else
            {
                const float distance = (float)(rnd.NextDouble() * ((float)sourceSize - (float)sourceSize / 2.0));
                float offsetX = (float)(distance * std::cos(TWO_PI * ((float)direction + 90.0) / 360.0));
                float offsetY = (float)(distance * std::sin(TWO_PI * ((float)direction + 90.0) / 360.0));
                posX = positionX + (offsetX * (float)width / 200.0f);
                posY = positionY + (offsetY * (float)height / 200.0f);
            }

            float life = 0.0f;
            if(lifetime > 0)
            {
                life = (float)(particleLifetime + (particleLifetime * 0.2 * rnd.NextDouble()) - (particleLifetime * .01));
            }
            if(life < 0.02f) life = 0.02f;

            /* Full system (StepWorld already made room by age; this */
            /* only guards a single emitter flow above the cap)       */
            if((int)px.size() >= MaxParticleCount) continue;

            px.push_back(posX); py.push_back(posY);
            vx.push_back(velocityX); vy.push_back(velocityY);
            cr.push_back(r); cg.push_back(g); cb.push_back(b);
            flags.push_back(pflags);
            expire.push_back(elapsed + life);
            staticPressure.push_back(0.0f);
        }
    }

    /*-----------------------------------------------------*\
    | b2ParticleSystem::Solve                               |
    \*-----------------------------------------------------*/
    void Solve(float dt)
    {
        if(px.empty() || dt <= 0) return;

        /* SolveLifetimes (destruction by age) */
        elapsed += dt;
        {
            std::vector<char> kill(px.size(), 0);
            bool any = false;
            for(size_t i = 0; i < px.size(); i++)
            {
                if(expire[i] <= elapsed + 1e-9) { kill[i] = 1; any = true; }
            }
            if(any) Compact(kill);
        }
        if(px.empty()) return;

        uint32_t allFlags = 0;
        for(uint32_t f : flags) allFlags |= f;

        float subDt  = dt / ParticleIterations;
        float invSub = 1.0f / subDt;

        for(int it = 0; it < ParticleIterations; it++)
        {
            UpdateContacts();
            UpdateBodyContacts();
            ComputeWeight();

            float critVel  = diameter * invSub;
            float critVel2 = critVel * critVel;

            if(allFlags & LfViscous)        SolveViscous();
            if(allFlags & LfPowder)         SolvePowder(critVel);
            if(allFlags & LfTensile)        SolveTension(critVel);
            if(allFlags & LfColorMixing)    SolveColorMixing();
            SolveGravity(subDt);
            if(allFlags & LfStaticPressure) SolveStaticPressure(critVel2);
            SolvePressure(critVel2, subDt);
            SolveDamping(critVel);
            if(allFlags & LfStaticPressure) SolveExtraDamping();
            LimitVelocity(critVel2);
            SolveCollision(subDt, invSub);

            for(size_t i = 0; i < px.size(); i++)
            {
                px[i] += subDt * vx[i];
                py[i] += subDt * vy[i];
            }
        }
    }

    static uint64_t CellKey(int cx, int cy)
    {
        return ((uint64_t)(uint32_t)(cy + (1 << 29)) << 32) | (uint64_t)(uint32_t)(cx + (1 << 29));
    }

    int CellCoord(float v) const
    {
        double c = std::floor((double)v * invDiameter);
        if(c < -(double)(1 << 28)) c = -(double)(1 << 28);
        if(c >  (double)(1 << 28)) c =  (double)(1 << 28);
        return (int)c;
    }

    void AddContact(int a, int b)
    {
        float dx = px[b] - px[a];
        float dy = py[b] - py[a];
        float d2 = dx * dx + dy * dy;
        if(d2 >= diameter * diameter) return;
        float dist = std::sqrt(d2);
        Contact c;
        c.a = a;
        c.b = b;
        c.w = 1.0f - dist * invDiameter;
        if(dist > 1e-7f)
        {
            c.nx = dx / dist;
            c.ny = dy / dist;
        }
        else
        {
            c.nx = 0.0f;
            c.ny = 1.0f;
        }
        c.flags = flags[a] | flags[b];
        contacts.push_back(c);
    }

    /* b2ParticleSystem::UpdateContacts: sorted cell proxies */
    void UpdateContacts()
    {
        size_t n = px.size();
        proxies.resize(n);
        for(size_t i = 0; i < n; i++)
        {
            proxies[i] = {CellKey(CellCoord(px[i]), CellCoord(py[i])), (int)i};
        }
        std::sort(proxies.begin(), proxies.end());

        contacts.clear();
        for(size_t p = 0; p < n; p++)
        {
            uint64_t key = proxies[p].first;
            int a = proxies[p].second;

            /* same row: same cell and the cell to the right */
            uint64_t rightKey = key + 1;
            for(size_t q = p + 1; q < n && proxies[q].first <= rightKey; q++)
            {
                AddContact(a, proxies[q].second);
            }

            /* row above: x-1 .. x+1 */
            uint64_t lo = key + (1ull << 32) - 1;
            uint64_t hi = key + (1ull << 32) + 1;
            auto it = std::lower_bound(proxies.begin() + p, proxies.end(), std::make_pair(lo, -1));
            for(; it != proxies.end() && it->first <= hi; ++it)
            {
                AddContact(a, it->second);
            }
        }
    }

    /* b2ParticleSystem::UpdateBodyContacts against static boxes */
    void UpdateBodyContacts()
    {
        bodyContacts.clear();
        for(const Barrier& bar : barriers)
        {
            for(size_t i = 0; i < px.size(); i++)
            {
                float rx = px[i] - bar.cx;
                float ry = py[i] - bar.cy;
                float ox = std::fabs(rx) - bar.hx;
                float oy = std::fabs(ry) - bar.hy;
                if(ox > diameter + PolygonRadius || oy > diameter + PolygonRadius) continue;

                float d, nx, ny;
                if(ox <= 0 && oy <= 0)
                {
                    /* inside: push out along the shallowest axis */
                    if(ox > oy) { d = ox; nx = rx < 0 ? -1.0f : 1.0f; ny = 0; }
                    else        { d = oy; nx = 0; ny = ry < 0 ? -1.0f : 1.0f; }
                }
                else
                {
                    float ex = std::max(ox, 0.0f);
                    float ey = std::max(oy, 0.0f);
                    d = std::sqrt(ex * ex + ey * ey);
                    nx = (rx < 0 ? -ex : ex) / d;
                    ny = (ry < 0 ? -ey : ey) / d;
                }
                d -= PolygonRadius;
                if(d < diameter)
                {
                    BodyContact bc;
                    bc.a  = (int)i;
                    bc.w  = 1.0f - d * invDiameter;
                    bc.nx = -nx;
                    bc.ny = -ny;
                    bodyContacts.push_back(bc);
                }
            }
        }
    }

    void ComputeWeight()
    {
        weight.assign(px.size(), 0.0f);
        for(const BodyContact& c : bodyContacts) weight[c.a] += c.w;
        for(const Contact& c : contacts)
        {
            weight[c.a] += c.w;
            weight[c.b] += c.w;
        }
    }

    void SolveViscous()
    {
        for(const BodyContact& c : bodyContacts)
        {
            if(!(flags[c.a] & LfViscous)) continue;
            vx[c.a] += ViscousStrength * c.w * (0.0f - vx[c.a]);
            vy[c.a] += ViscousStrength * c.w * (0.0f - vy[c.a]);
        }
        for(const Contact& c : contacts)
        {
            if(!(c.flags & LfViscous)) continue;
            float fx = ViscousStrength * c.w * (vx[c.b] - vx[c.a]);
            float fy = ViscousStrength * c.w * (vy[c.b] - vy[c.a]);
            vx[c.a] += fx; vy[c.a] += fy;
            vx[c.b] -= fx; vy[c.b] -= fy;
        }
    }

    void SolvePowder(float critVel)
    {
        float powderStrength = PowderStrength * critVel;
        float minWeight = 1.0f - ParticleStride;
        for(const BodyContact& c : bodyContacts)
        {
            if(!(flags[c.a] & LfPowder)) continue;
            if(c.w > minWeight)
            {
                float f = powderStrength * (c.w - minWeight);
                vx[c.a] -= f * c.nx;
                vy[c.a] -= f * c.ny;
            }
        }
        for(const Contact& c : contacts)
        {
            if(!(c.flags & LfPowder)) continue;
            if(c.w > minWeight)
            {
                float f = powderStrength * (c.w - minWeight);
                vx[c.a] -= f * c.nx; vy[c.a] -= f * c.ny;
                vx[c.b] += f * c.nx; vy[c.b] += f * c.ny;
            }
        }
    }

    void SolveTension(float critVel)
    {
        acc2x.assign(px.size(), 0.0f);
        acc2y.assign(px.size(), 0.0f);
        for(const Contact& c : contacts)
        {
            if(!(c.flags & LfTensile)) continue;
            float wn = (1 - c.w) * c.w;
            acc2x[c.a] -= wn * c.nx; acc2y[c.a] -= wn * c.ny;
            acc2x[c.b] += wn * c.nx; acc2y[c.b] += wn * c.ny;
        }
        float pressureStrength = SurfaceTensionPressureStrength * critVel;
        float normalStrength   = SurfaceTensionNormalStrength * critVel;
        float maxVelocityVariation = MaxParticleForce * critVel;
        for(const Contact& c : contacts)
        {
            if(!(c.flags & LfTensile)) continue;
            float h  = weight[c.a] + weight[c.b];
            float sx = acc2x[c.b] - acc2x[c.a];
            float sy = acc2y[c.b] - acc2y[c.a];
            float fn = std::min(pressureStrength * (h - 2) + normalStrength * (sx * c.nx + sy * c.ny),
                                maxVelocityVariation) * c.w;
            vx[c.a] -= fn * c.nx; vy[c.a] -= fn * c.ny;
            vx[c.b] += fn * c.nx; vy[c.b] += fn * c.ny;
        }
    }

    /* b2ParticleColor::MixColors with strength 128 */
    static void MixChannel(uint8_t& a, uint8_t& b, int strength)
    {
        int d = (strength * ((int)b - (int)a));
        d = d >= 0 ? (d >> 8) : -((-d + 255) >> 8);     /* arithmetic shift (floor) */
        a = (uint8_t)(a + d);
        b = (uint8_t)(b - d);
    }

    void SolveColorMixing()
    {
        const int colorMixing = (int)(256 * ColorMixingStrength);
        for(const Contact& c : contacts)
        {
            if(flags[c.a] & flags[c.b] & LfColorMixing)
            {
                MixChannel(cr[c.a], cr[c.b], colorMixing);
                MixChannel(cg[c.a], cg[c.b], colorMixing);
                MixChannel(cb[c.a], cb[c.b], colorMixing);
            }
        }
    }

    void SolveGravity(float subDt)
    {
        float g = subDt * GravityY;
        for(float& v : vy) v += g;
    }

    void SolveStaticPressure(float critVel2)
    {
        float criticalPressure  = Density * critVel2;
        float pressurePerWeight = StaticPressureStrength * criticalPressure;
        float maxPressure       = MaxParticlePressure * criticalPressure;
        for(int t = 0; t < StaticPressureIterations; t++)
        {
            accumulation.assign(px.size(), 0.0f);
            for(const Contact& c : contacts)
            {
                if(!(c.flags & LfStaticPressure)) continue;
                accumulation[c.a] += c.w * staticPressure[c.b];
                accumulation[c.b] += c.w * staticPressure[c.a];
            }
            for(size_t i = 0; i < px.size(); i++)
            {
                float w = weight[i];
                if(flags[i] & LfStaticPressure)
                {
                    float wh = accumulation[i];
                    float h  = (wh + pressurePerWeight * (w - MinParticleWeight)) / (w + StaticPressureRelaxation);
                    staticPressure[i] = std::clamp(h, 0.0f, maxPressure);
                }
                else
                {
                    staticPressure[i] = 0;
                }
            }
        }
    }

    void SolvePressure(float critVel2, float subDt)
    {
        float criticalPressure  = Density * critVel2;
        float pressurePerWeight = PressureStrength * criticalPressure;
        float maxPressure       = MaxParticlePressure * criticalPressure;
        accumulation.resize(px.size());
        for(size_t i = 0; i < px.size(); i++)
        {
            float h = pressurePerWeight * std::max(0.0f, weight[i] - MinParticleWeight);
            accumulation[i] = std::min(h, maxPressure);
            if(flags[i] & (LfPowder | LfTensile)) accumulation[i] = 0;
            if(flags[i] & LfStaticPressure) accumulation[i] += staticPressure[i];
        }
        float velocityPerPressure = subDt / (Density * diameter);
        for(const BodyContact& c : bodyContacts)
        {
            float h = accumulation[c.a] + pressurePerWeight * c.w;
            float f = velocityPerPressure * c.w * h;
            vx[c.a] -= f * c.nx;
            vy[c.a] -= f * c.ny;
        }
        for(const Contact& c : contacts)
        {
            float h = accumulation[c.a] + accumulation[c.b];
            float f = velocityPerPressure * c.w * h;
            vx[c.a] -= f * c.nx; vy[c.a] -= f * c.ny;
            vx[c.b] += f * c.nx; vy[c.b] += f * c.ny;
        }
    }

    void SolveDamping(float critVel)
    {
        float linearDamping    = DampingStrength;
        float quadraticDamping = 1.0f / critVel;
        for(const BodyContact& c : bodyContacts)
        {
            float vn = -(vx[c.a] * c.nx + vy[c.a] * c.ny);
            if(vn < 0)
            {
                float damping = std::max(linearDamping * c.w, std::min(-quadraticDamping * vn, 0.5f));
                vx[c.a] += damping * vn * c.nx;
                vy[c.a] += damping * vn * c.ny;
            }
        }
        for(const Contact& c : contacts)
        {
            float vn = (vx[c.b] - vx[c.a]) * c.nx + (vy[c.b] - vy[c.a]) * c.ny;
            if(vn < 0)
            {
                float damping = std::max(linearDamping * c.w, std::min(-quadraticDamping * vn, 0.5f));
                float fx = damping * vn * c.nx;
                float fy = damping * vn * c.ny;
                vx[c.a] += fx; vy[c.a] += fy;
                vx[c.b] -= fx; vy[c.b] -= fy;
            }
        }
    }

    void SolveExtraDamping()
    {
        for(const BodyContact& c : bodyContacts)
        {
            if(!(flags[c.a] & LfStaticPressure)) continue;
            float vn = -(vx[c.a] * c.nx + vy[c.a] * c.ny);
            if(vn < 0)
            {
                vx[c.a] += 0.5f * vn * c.nx;
                vy[c.a] += 0.5f * vn * c.ny;
            }
        }
    }

    void LimitVelocity(float critVel2)
    {
        for(size_t i = 0; i < px.size(); i++)
        {
            float v2 = vx[i] * vx[i] + vy[i] * vy[i];
            if(v2 > critVel2)
            {
                float s = std::sqrt(critVel2 / v2);
                vx[i] *= s;
                vy[i] *= s;
            }
        }
    }

    /* b2PolygonShape::RayCast for an axis aligned box */
    static bool RayCastBox(const Barrier& b, float x1, float y1, float x2, float y2, float& fraction, float& nx, float& ny)
    {
        float dx = x2 - x1;
        float dy = y2 - y1;
        float lower = 0.0f, upper = 1.0f;
        int index = -1;
        const float nrm[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        const float vtx[4][2] = {{b.cx + b.hx, b.cy}, {b.cx - b.hx, b.cy}, {b.cx, b.cy + b.hy}, {b.cx, b.cy - b.hy}};
        for(int i = 0; i < 4; i++)
        {
            float numerator   = nrm[i][0] * (vtx[i][0] - x1) + nrm[i][1] * (vtx[i][1] - y1);
            float denominator = nrm[i][0] * dx + nrm[i][1] * dy;
            if(denominator == 0.0f)
            {
                if(numerator < 0.0f) return false;
            }
            else if(denominator < 0.0f && numerator < lower * denominator)
            {
                lower = numerator / denominator;
                index = i;
            }
            else if(denominator > 0.0f && numerator < upper * denominator)
            {
                upper = numerator / denominator;
            }
            if(upper < lower) return false;
        }
        if(index >= 0)
        {
            fraction = lower;
            nx = nrm[index][0];
            ny = nrm[index][1];
            return true;
        }
        return false;
    }

    void SolveCollision(float subDt, float invSub)
    {
        if(barriers.empty()) return;
        for(size_t i = 0; i < px.size(); i++)
        {
            for(const Barrier& b : barriers)
            {
                float x1 = px[i], y1 = py[i];
                float x2 = x1 + subDt * vx[i];
                float y2 = y1 + subDt * vy[i];
                if(std::max(x1, x2) < b.cx - b.hx || std::min(x1, x2) > b.cx + b.hx ||
                   std::max(y1, y2) < b.cy - b.hy || std::min(y1, y2) > b.cy + b.hy) continue;
                float fraction, nx, ny;
                if(RayCastBox(b, x1, y1, x2, y2, fraction, nx, ny))
                {
                    float hx = (1 - fraction) * x1 + fraction * x2 + LinearSlop * nx;
                    float hy = (1 - fraction) * y1 + fraction * y2 + LinearSlop * ny;
                    vx[i] = invSub * (hx - x1);
                    vy[i] = invSub * (hy - y1);
                }
            }
        }
    }
};

}

/*---------------------------------------------------------*\
| FxLiquid                                                  |
\*---------------------------------------------------------*/
class FxLiquid : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Horizontal, true);

        PropDesc& rsf = s.Int("RenderScaleFactor", "Render Scale Factor", "Setup", 4, 1, 10);
        rsf.description = "In Locations mode the liquid is simulated on a matrix this many times smaller, then scaled up.";
        rsf.visible = [](const PropertyBag& b) { return b.Has("TargetPositioning") && b.I("TargetPositioning") == 1; };

        const std::string cfg = "Configuration";
        s.Bool("TopBarrier", "Top Barrier", cfg, false).description = "Places a barrier across the top of the element.";
        s.Bool("BottomBarrier", "Bottom Barrier", cfg, false).description = "Places a barrier across the bottom of the element.";
        s.Bool("LeftBarrier", "Left Barrier", cfg, false).description = "Places a barrier along the left of the element.";
        s.Bool("RightBarrier", "Right Barrier", cfg, false).description = "Places a barrier along the right of the element.";
        s.Bool("MixColors", "Mix Colors", cfg, true).description = "Particles that touch blend their colours.";
        s.Int("ParticleSize", "Particle Size", cfg, 500, 1, 10000).description =
            "Particle radius in thousandths of a pixel (500 = one pixel diameter).";
        s.Int("WarmUpFrames", "Warm Up Frames", cfg, 0, 0, 500).description =
            "Frames simulated before the effect starts so the liquid is already flowing.";
        s.Int("DespeckleThreshold", "Despeckle Threshold", cfg, 0, 0, 4).description =
            "Fills empty pixels surrounded by liquid; the number of empty neighbours that prevents filling.";

        PropDesc& el = s.ObjectList("EmitterList", "Emitters", cfg, "Emitter", LiquidEmitterSchema);
        el.description = "Emitters";
        BagList def;
        BagPtr first = MakeLiquidDataEmitter();
        first->Set("Animate", true);
        first->Set("X", Curve(50.0));
        first->Set("Y", Curve(10.0));
        def.items.push_back(first);
        BagPtr second = MakeLiquidDataEmitter();
        second->Set("Color", ColorGradient(Colors::Purple));
        def.items.push_back(second);
        el.def = def;

        PropDesc& cl = s.GradientList("Colors", "Color List", "Color",
                                      {ColorGradient(Colors::Blue), ColorGradient(Colors::White), ColorGradient(Colors::Purple)});
        cl.description = "Colours used by emitters with Use Color List enabled.";
        cl.visible = [](const PropertyBag& b) { return AnyEmitter(b, [](const PropertyBag& e) { return e.B("UseColorArray"); }); };

        /* Audio Sensitivity Range */
        const std::string aud = "Audio Sensitivity Range";
        auto musical = [](const PropertyBag& b) { return AnyEmitter(b, [](const PropertyBag& e) { return e.I("FlowControl") == LfcMusical; }); };

        PropDesc& gain = s.Int("Gain", "Gain", aud, 0, 0, 200);
        gain.description = "Boosts the volume";
        gain.visible = musical;
        PropDesc& hp = s.Bool("HighPass", "High Pass Filter", aud, false);
        hp.description = "Passes frequencies above a given frequency";
        hp.visible = musical;
        PropDesc& hpf = s.Int("HighPassFreq", "High Pass Frequency", aud, 500, 0, 20000);
        hpf.description = "Passes frequencies above this value";
        hpf.visible = [musical](const PropertyBag& b) { return musical(b) && b.B("HighPass"); };
        PropDesc& lp = s.Bool("LowPass", "Low Pass Filter", aud, false);
        lp.description = "Passes frequencies below a given frequency";
        lp.visible = musical;
        PropDesc& lpf = s.Int("LowPassFreq", "Low Pass Frequency", aud, 100, 0, 20000);
        lpf.description = "Passes frequencies below this value";
        lpf.visible = [musical](const PropertyBag& b) { return musical(b) && b.B("LowPass"); };
        PropDesc& nz = s.Bool("Normalize", "Normalize", aud, true);
        nz.description = "Configures the peak volume of the selected audio range to the max emitter flow";
        nz.visible = musical;
        PropDesc& rg = s.Int("Range", "Zoom", aud, 10, 0, 20);
        rg.description = "The range of the volume levels displayed by the effect";
        rg.visible = musical;

        /* Response Speed */
        const std::string rsp = "Response Speed";
        PropDesc& at = s.Int("AttackTime", "Attack Time", rsp, 50, 0, 300);
        at.description = "How quickly the emitter flow initially reacts to a volume peak";
        at.visible = musical;
        PropDesc& dt = s.Int("DecayTime", "Decay Time", rsp, 1500, 0, 5000);
        dt.description = "How quickly the emitter flow falls from a volume peak";
        dt.visible = musical;
    }

protected:
    static bool AnyEmitter(const PropertyBag& b, const std::function<bool(const PropertyBag&)>& pred)
    {
        if(!b.Has("EmitterList")) return false;
        for(const BagPtr& e : b.L("EmitterList").items)
        {
            if(e && pred(*e)) return true;
        }
        return false;
    }

    /*-----------------------------------------------------*\
    | State                                                 |
    \*-----------------------------------------------------*/
    std::vector<LiquidEmitter>  Emitters;
    std::vector<ColorGradient>  ColorsList;
    LiquidWorld                 World;
    int     bufHt = 0;                  /* _bufferHt */
    int     bufWt = 0;                  /* _bufferWt */
    int     renderScaleFactor = 1;
    bool    mixColors = true;
    int     despeckleThreshold = 0;
    double  minVolume = 0;
    double  maxVolume = 0;
    std::vector<double> frameVolumes;

    /*-----------------------------------------------------*\
    | SetupRender                                           |
    \*-----------------------------------------------------*/
    void LoadEmitters()
    {
        Emitters.clear();
        for(const BagPtr& b : P->L("EmitterList").items)
        {
            if(!b) continue;
            LiquidEmitter e;
            e.ParticleType          = b->I("ParticleType");
            e.UseColorArray         = b->B("UseColorArray");
            e.FramesPerColor        = b->I("FramesPerColor");
            e.Color                 = b->G("Color");
            e.Brightness            = b->Cv("Brightness");
            e.Lifetime              = b->Cv("Lifetime");
            e.ParticleVelocity      = b->Cv("ParticleVelocity");
            e.Animate               = b->B("Animate");
            e.RandomStartingPosition = b->B("RandomStartingPosition");
            e.AnimateXStart         = b->I("AnimateXStart");
            e.AnimateYStart         = b->I("AnimateYStart");
            e.EdgeHandling          = b->I("EdgeHandling");
            e.VelocityX             = b->Cv("VelocityX");
            e.VelocityY             = b->Cv("VelocityY");
            e.X                     = b->Cv("X");
            e.Y                     = b->Cv("Y");
            e.Flow                  = b->Cv("Flow");
            e.SourceSize            = b->Cv("SourceSize");
            e.NozzleMovement        = b->I("NozzleMovement");
            e.NozzleAngle           = b->Cv("NozzleAngle");
            e.OscillateStartAngle   = b->I("OscillateStartAngle");
            e.OscillateEndAngle     = b->I("OscillateEndAngle");
            e.OscillationSpeed      = b->Cv("OscillationSpeed");
            e.FlowControl           = b->I("FlowControl");
            e.OnTime                = b->I("OnTime");
            e.OffTime               = b->I("OffTime");

            /* Selected mark collection, else Vixen's first-collection fallback */
            if(e.FlowControl == LfcUseMarks && Ctx)
            {
                e.Marks = Ctx->FindMarks(b->S("MarkCollectionId"));
                if(!e.Marks && !Ctx->marks.empty()) e.Marks = &Ctx->marks.front();
            }
            Emitters.push_back(std::move(e));
        }
    }

    void SetupRender() override
    {
        LoadEmitters();
        ColorsList          = P->GL("Colors");
        mixColors           = P->B("MixColors");
        despeckleThreshold  = P->I("DespeckleThreshold");

        if(Positioning == TargetPositioning::Locations)
        {
            renderScaleFactor = std::max(1, P->I("RenderScaleFactor"));
            bufWt = BufferWi / renderScaleFactor;
            bufHt = BufferHt / renderScaleFactor;
            if(BufferHt % renderScaleFactor != 0) bufHt++;
            if(BufferWi % renderScaleFactor != 0) bufWt++;
        }
        else
        {
            renderScaleFactor = 1;
            bufWt = BufferWi;
            bufHt = BufferHt;
        }

        World.Initialize(bufWt, bufHt, P->B("BottomBarrier"), P->B("TopBarrier"), P->B("LeftBarrier"),
                         P->B("RightBarrier"), P->I("ParticleSize"));

        for(LiquidEmitter& e : Emitters)
        {
            if(e.Animate)
            {
                if(e.RandomStartingPosition)
                {
                    e.LocationX = Rand.Next(0, bufWt);
                    e.LocationY = Rand.Next(0, bufHt);
                }
                else
                {
                    e.LocationX = (e.AnimateXStart / 100.0) * bufWt;
                    e.LocationY = (e.AnimateYStart / 100.0) * bufHt;
                }
            }
            e.OnTimer  = 0;
            e.OffTimer = 0;
        }

        CacheOffAudioVolumes();

        for(int warmUpFrame = 0; warmUpFrame < P->I("WarmUpFrames"); warmUpFrame++)
        {
            if(Cancelled()) break;
            World.StepWorld(FrameTime / 1000.0f, mixColors, ConvertEmittersToEmitterWrappers(0, 0, 0), Rand);
        }
    }

    void CleanUpRender() override
    {
        World.Clear();
        frameVolumes.clear();
    }

    /*-----------------------------------------------------*\
    | Audio (GetAudioSettings + CacheOffAudioVolumes)       |
    \*-----------------------------------------------------*/
    void CacheOffAudioVolumes()
    {
        frameVolumes.clear();
        minVolume = 0;
        maxVolume = 0;

        bool anyMusical = false;
        for(const LiquidEmitter& e : Emitters) anyMusical |= e.FlowControl == LfcMusical;
        if(!anyMusical || !Ctx || !Ctx->audio || Ctx->audio->channels == 0) return;

        AudioHelp::AudioUtilities audio;
        audio.DecayTime    = P->I("DecayTime");
        audio.AttackTime   = P->I("AttackTime");
        audio.Normalize    = P->B("Normalize");
        audio.LowPass      = P->B("LowPass");
        audio.LowPassFreq  = P->I("LowPassFreq");
        audio.HighPass     = P->B("HighPass");
        audio.HighPassFreq = P->I("HighPassFreq");
        /* GetAudioSettings assigns the Gain property (Data.Gain * 10) */
        audio.Gain         = (P->I("Gain") / 10) * 10;
        audio.TimeSpanMs   = TimeSpanMs;
        audio.StartTimeMs  = Ctx->startMs;
        audio.ReloadAudio(*Ctx->audio);

        if(audio.AudioLoaded())
        {
            minVolume = audio.VolumeAtTime(0);
            maxVolume = minVolume;
            for(int frameIndex = 1; frameIndex <= (int)(TimeSpanMs / LiquidSpacing); frameIndex++)
            {
                double currentVolume = audio.VolumeAtTime(frameIndex * LiquidSpacing);
                frameVolumes.push_back(currentVolume);
                if(currentVolume < minVolume)      minVolume = currentVolume;
                else if(currentVolume > maxVolume) maxVolume = currentVolume;
            }
        }
        audio.FreeMem();
    }

    int CalculateEmitterMusicalFlow(int frame)
    {
        int value = LiquidMaxEmitterMusicFlow;
        double volume = 0;
        if(frame >= 0 && frame < (int)frameVolumes.size()) volume = frameVolumes[(size_t)frame];
        double val = ConvertRange(minVolume, maxVolume, 0.0, 1.0, volume);
        double prod = val * value;
        /* C# (int)NaN yields int.MinValue: no particles */
        if(!std::isfinite(prod)) return 0;
        return (int)prod;
    }

    /*-----------------------------------------------------*\
    | Curve helpers                                         |
    \*-----------------------------------------------------*/
    static int RoundScale(const Curve& c, double pos, double max)
    {
        return (int)BankersRound(ScaleCurveToValue(c.GetValue(pos), max, 0));
    }

    int CalculateEmitterParticleLifetime(double pos, const LiquidEmitter& e) const { return RoundScale(e.Lifetime, pos, LiquidMaxEmitterLifeTime); }
    int CalculateEmitterX(double pos, const LiquidEmitter& e) const               { return RoundScale(e.X, pos, bufWt); }
    int CalculateEmitterY(double pos, const LiquidEmitter& e) const               { return RoundScale(e.Y, pos, bufHt); }
    int CalculateEmitterVelocity(double pos, const LiquidEmitter& e) const        { return RoundScale(e.ParticleVelocity, pos, LiquidMaxEmitterParticleVelocity); }
    int CalculateEmitterSourceSize(double pos, const LiquidEmitter& e) const      { return RoundScale(e.SourceSize, pos, LiquidMaxEmitterSourceSize); }
    int CalculateEmitterNozzleAngle(double pos, const LiquidEmitter& e) const     { return RoundScale(e.NozzleAngle, pos, 360); }
    int CalculateEmitterOscillationSpeed(double pos, const LiquidEmitter& e) const { return RoundScale(e.OscillationSpeed, pos, 45); }
    static double CalculateEmitterVelocityX(const LiquidEmitter& e, double pos) { return ScaleCurveToValue(e.VelocityX.GetValue(pos), LiquidMaxEmitterAnimateSpeed, 0); }
    static double CalculateEmitterVelocityY(const LiquidEmitter& e, double pos) { return ScaleCurveToValue(e.VelocityY.GetValue(pos), LiquidMaxEmitterAnimateSpeed, 0); }

    /*-----------------------------------------------------*\
    | UpdateEmitterFlow                                     |
    \*-----------------------------------------------------*/
    void UpdateEmitterFlow(LiquidEmitterWrapper& w, LiquidEmitter& e, int frameNum, double intervalPosFactor)
    {
        switch(e.FlowControl)
        {
            case LfcContinuous:
                w.Flow = RoundScale(e.Flow, intervalPosFactor, LiquidMaxEmitterFlow);
                break;
            case LfcPulsating:
                if(e.On)
                {
                    e.OnTimer += FrameTime;
                    if(e.OnTimer >= e.OnTime) { e.On = false; e.OnTimer = 0; }
                }
                else
                {
                    e.OffTimer += FrameTime;
                    if(e.OffTimer >= e.OffTime) { e.On = true; e.OffTimer = 0; }
                }
                break;
            case LfcUseMarks:
                if(e.Marks)
                {
                    double ms = Ctx->startMs + (double)FrameTime * frameNum;
                    std::vector<Mark> left = LiquidMarksInclusiveOfTime(*e.Marks, ms, Ctx->startMs + TimeSpanMs);
                    e.On = false;
                    if(!left.empty())
                    {
                        const Mark& m = left[0];
                        if(m.startMs <= ms && ms <= m.startMs + m.durationMs) e.On = true;
                    }
                }
                break;
            case LfcMusical:
                w.Flow = CalculateEmitterMusicalFlow(frameNum);
                break;
            default:
                break;
        }

        if(e.FlowControl == LfcPulsating || e.FlowControl == LfcUseMarks)
        {
            w.Flow = e.On ? RoundScale(e.Flow, intervalPosFactor, LiquidMaxEmitterFlow) : 0;
        }
    }

    /*-----------------------------------------------------*\
    | AnimateEmitters (runs once per emitter per frame, as  |
    | Vixen calls it from UpdateEmitterPosition)            |
    \*-----------------------------------------------------*/
    void AnimateEmitters(double intervalPos, double intervalPosFactor)
    {
        for(LiquidEmitter& e1 : Emitters)
        {
            if(e1.Animate)
            {
                double previousX = e1.LocationX;
                double previousY = e1.LocationY;

                bool negativeX = e1.VelX < 0;
                e1.VelX = CalculateEmitterVelocityX(e1, intervalPosFactor);
                if(negativeX) e1.VelX = -e1.VelX;

                bool negativeY = e1.VelY < 0;
                e1.VelY = CalculateEmitterVelocityY(e1, intervalPosFactor);
                if(negativeY) e1.VelY = -e1.VelY;

                e1.LocationX = e1.LocationX + e1.VelX;
                e1.LocationY = e1.LocationY + e1.VelY;

                double deltaX = e1.LocationX - previousX;
                double deltaY = e1.LocationY - previousY;
                double angleRadians = std::atan2(deltaY, deltaX);
                e1.IntAngle = (int)(angleRadians * 180 / PI);

                for(LiquidEmitter& other : Emitters)
                {
                    double dx = e1.LocationX - other.LocationX;
                    double dy = e1.LocationY - other.LocationY;
                    double distanceBetweenCenters = std::sqrt(dx * dx + dy * dy);
                    double radiusSum = CalculateEmitterSourceSize(intervalPosFactor, e1) +
                                       CalculateEmitterSourceSize(intervalPosFactor, other);
                    if(distanceBetweenCenters <= radiusSum)
                    {
                        other.VelX = -other.VelX;
                        other.VelY = -other.VelY;
                        e1.VelX = -e1.VelX;
                        e1.VelY = -e1.VelY;
                    }
                }
            }

            /* Vixen evaluates the radius at intervalPos (0..1), not the factor */
            int radius = CalculateEmitterSourceSize(intervalPos, e1);

            switch(e1.EdgeHandling)
            {
                case LehBounce:
                    if(e1.LocationX - radius < 0)
                    {
                        e1.LocationX = radius;
                        e1.VelX = -e1.VelX;
                    }
                    else if(e1.LocationX + radius >= bufWt)
                    {
                        e1.LocationX = bufWt - radius - 1;
                        e1.VelX = -e1.VelX;
                    }
                    if(e1.LocationY - radius < 0)
                    {
                        e1.LocationY = radius;
                        e1.VelY = -e1.VelY;
                    }
                    else if(e1.LocationY + radius >= bufHt)
                    {
                        e1.LocationY = bufHt - radius - 1;
                        e1.VelY = -e1.VelY;
                    }
                    break;
                case LehWrap:
                    if(e1.LocationX + radius < 0)     e1.LocationX += bufWt + (radius * 2);
                    if(e1.LocationY + radius < 0)     e1.LocationY += bufHt + (radius * 2);
                    if(e1.LocationX - radius > bufWt) e1.LocationX -= bufWt + (radius * 2);
                    if(e1.LocationY - radius > bufHt) e1.LocationY -= bufHt + (radius * 2);
                    break;
                default:
                    break;
            }
        }
    }

    void UpdateEmitterPosition(LiquidEmitterWrapper& w, const LiquidEmitter& e, double intervalPos, double intervalPosFactor)
    {
        AnimateEmitters(intervalPos, intervalPosFactor);
        if(e.Animate)
        {
            w.X = (int)e.LocationX;
            w.Y = (int)e.LocationY;
        }
        else
        {
            w.X = CalculateEmitterX(intervalPosFactor, e);
            w.Y = CalculateEmitterY(intervalPosFactor, e);
        }
    }

    void UpdateEmitterNozzleAngle(LiquidEmitterWrapper& w, LiquidEmitter& e, double intervalPosFactor)
    {
        switch(e.NozzleMovement)
        {
            case LnmOscillate:
                e.AngleOscillationDelta = CalculateEmitterOscillationSpeed(intervalPosFactor, e);
                if(e.OscillationClockwise)
                {
                    e.IntAngle -= e.AngleOscillationDelta;
                    if(e.IntAngle < e.OscillateStartAngle) e.OscillationClockwise = false;
                }
                else
                {
                    e.IntAngle += e.AngleOscillationDelta;
                    if(e.IntAngle > e.OscillateEndAngle) e.OscillationClockwise = true;
                }
                w.Angle = e.IntAngle;
                break;
            case LnmFixedAngle:
                if(e.Animate) w.Angle = e.IntAngle;
                else          w.Angle = CalculateEmitterNozzleAngle(intervalPosFactor, e);
                break;
            case LnmSpinClockwise:
                e.AngleOscillationDelta = CalculateEmitterOscillationSpeed(intervalPosFactor, e);
                e.IntAngle -= e.AngleOscillationDelta;
                if(e.IntAngle > 360) e.IntAngle -= 360;
                w.Angle = e.IntAngle;
                break;
            case LnmSpinCounterClockwise:
                e.AngleOscillationDelta = CalculateEmitterOscillationSpeed(intervalPosFactor, e);
                e.IntAngle += e.AngleOscillationDelta;
                if(e.IntAngle <= 0) e.IntAngle += 360;
                w.Angle = e.IntAngle;
                break;
            default:
                break;
        }
    }

    void IncrementColorIndex(LiquidEmitter& e)
    {
        e.FrameColorCounter++;
        if(e.FrameColorCounter >= e.FramesPerColor)
        {
            e.ColorArrayIndex++;
            e.FrameColorCounter = 0;
        }
        if(e.ColorArrayIndex >= (int)ColorsList.size()) e.ColorArrayIndex = 0;
    }

    Color GetColorArrayItem(LiquidEmitter& e, double intervalPos)
    {
        if(e.ColorArrayIndex >= (int)ColorsList.size()) e.ColorArrayIndex = 0;
        if(ColorsList.empty()) return Colors::White;
        return ColorsList[(size_t)e.ColorArrayIndex].GetColorAt(intervalPos);
    }

    void UpdateEmitterColor(LiquidEmitterWrapper& w, LiquidEmitter& e, double intervalPos, double intervalPosFactor)
    {
        Color emitterColor;
        if(e.UseColorArray)
        {
            emitterColor = GetColorArrayItem(e, intervalPos);
            IncrementColorIndex(e);
        }
        else
        {
            emitterColor = e.Color.GetColorAt(intervalPos);
        }
        HSV hsv = HSV::FromRGB(emitterColor);
        hsv.V *= e.Brightness.GetValue(intervalPosFactor) / 100;
        w.Col = hsv.ToRGB();
    }

    std::vector<LiquidEmitterWrapper> ConvertEmittersToEmitterWrappers(int frameNum, double intervalPos, double intervalPosFactor)
    {
        std::vector<LiquidEmitterWrapper> wrappers;
        wrappers.reserve(Emitters.size());
        for(LiquidEmitter& e : Emitters)
        {
            LiquidEmitterWrapper w;
            UpdateEmitterFlow(w, e, frameNum, intervalPosFactor);
            UpdateEmitterPosition(w, e, intervalPos, intervalPosFactor);
            UpdateEmitterNozzleAngle(w, e, intervalPosFactor);
            UpdateEmitterColor(w, e, intervalPos, intervalPosFactor);
            w.Lifetime     = CalculateEmitterParticleLifetime(intervalPosFactor, e);
            w.Velocity     = CalculateEmitterVelocity(intervalPosFactor, e);
            w.SourceSize   = CalculateEmitterSourceSize(intervalPosFactor, e);
            w.ParticleType = e.ParticleType;
            wrappers.push_back(w);
        }
        return wrappers;
    }

    /*-----------------------------------------------------*\
    | RenderEffect / RenderEffectByLocation                 |
    \*-----------------------------------------------------*/
    void RenderEffect(int frameNum, PixelFrameBuffer& frameBuffer) override
    {
        double intervalPos       = GetEffectTimeIntervalPosition(frameNum);
        double intervalPosFactor = intervalPos * 100;

        World.StepWorld(FrameTime / 1000.0f, mixColors,
                        ConvertEmittersToEmitterWrappers(frameNum, intervalPos, intervalPosFactor), Rand);

        if(Positioning == TargetPositioning::Locations)
        {
            /* Render on the logical (scaled down) matrix, then scale up */
            std::vector<Color> bitmap((size_t)bufWt * bufHt, Colors::Empty);
            World.ForEachParticle([&](int x, int y, const Color& c)
            {
                if(x >= 0 && x < bufWt && y >= 0 && y < bufHt) bitmap[(size_t)y * bufWt + x] = c;
            });
            for(int x = 0; x < BufferWi; x++)
            {
                int sx = x / renderScaleFactor;
                for(int y = 0; y < BufferHt; y++)
                {
                    int sy = y / renderScaleFactor;
                    if(sx >= bufWt || sy >= bufHt) continue;
                    const Color& c = bitmap[(size_t)sy * bufWt + sx];
                    if(c.a != 0) frameBuffer.SetPixel(x, y, c);
                }
            }
            return;
        }

        World.ForEachParticle([&](int x, int y, const Color& c) { frameBuffer.SetPixel(x, y, c); });

        if(despeckleThreshold > 0)
        {
            for(int y = 0; y < BufferHt; y++)
            {
                for(int x = 0; x < BufferWi; x++)
                {
                    if(frameBuffer.GetColorAt(x, y) == Colors::Transparent)
                    {
                        frameBuffer.SetPixel(x, y, GetDespeckleColor(frameBuffer, x, y, despeckleThreshold));
                    }
                }
            }
        }
    }

    Color GetDespeckleColor(const PixelFrameBuffer& frameBuffer, int x, int y, int despeckle) const
    {
        int red = 0, green = 0, blue = 0, count = 0;
        int startx = std::max(x - 1, 0);
        int starty = std::max(y - 1, 0);
        int endx = x + 1; if(endx >= BufferWi) endx = BufferWi - 1;
        int endy = y + 1; if(endy >= BufferHt) endy = BufferHt - 1;
        int blacks = 0;
        for(int yy = starty; yy <= endy; ++yy)
        {
            for(int xx = startx; xx <= endx; ++xx)
            {
                if(yy != y || xx != x)
                {
                    Color c = frameBuffer.GetColorAt(xx, yy);
                    if(c == Colors::Transparent)
                    {
                        blacks++;
                        if(blacks >= despeckle) return Colors::Transparent;
                    }
                    red += c.r;
                    green += c.g;
                    blue += c.b;
                    count++;
                }
            }
        }
        if(count == 0) return Colors::Transparent;
        return Color::FromRgb(red / count, green / count, blue / count);
    }
};

SEQ_REGISTER_EFFECT(FxLiquid, "Liquid", "Liquid", "Pixel Lighting", 0, 150, 255,
                    "Applies a liquid like effect to pixel elements: emitters spray coloured fluid particles "
                    "that fall, pool against barriers and mix.")

}
