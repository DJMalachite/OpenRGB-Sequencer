/*---------------------------------------------------------*\
| EffectBase.cpp                                            |
|                                                           |
|   Effect framework and pixel-effect helpers.              |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <climits>
#include <map>
#include <mutex>

namespace Seq
{

/*---------------------------------------------------------*\
| RenderContext                                             |
\*---------------------------------------------------------*/
const MarkCollection* RenderContext::FindMarks(const std::string& id) const
{
    for(const MarkCollection& m : marks)
    {
        if(m.id == id) return &m;
    }
    return nullptr;
}

/*---------------------------------------------------------*\
| PixelFrameBuffer                                          |
\*---------------------------------------------------------*/
PixelFrameBuffer::PixelFrameBuffer(int w, int h, Color base) : wi(std::max(w, 0)), ht(std::max(h, 0)), baseColor(base)
{
    px.assign((size_t)wi * ht, baseColor);
}

void PixelFrameBuffer::ClearBuffer()
{
    std::fill(px.begin(), px.end(), baseColor);
}

void PixelFrameBuffer::ClearBuffer(double level)
{
    HSV hsv = HSV::FromRGB(baseColor);
    hsv.V = hsv.V * level;
    Color c = hsv.ToRGB();
    c.a = baseColor.a;
    std::fill(px.begin(), px.end(), c);
}

/*---------------------------------------------------------*\
| Effect                                                    |
\*---------------------------------------------------------*/
void Effect::InitForTarget(PropertyBag&, const ElementTree&, const NodeId&)
{
}

static uint32_t HashString(const std::string& s)
{
    uint32_t h = 2166136261u;
    for(unsigned char c : s)
    {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

void Effect::Render(const PropertyBag& props, const RenderContext& ctx, EffectFrames& out)
{
    P          = &props;
    Ctx        = &ctx;
    Out        = &out;
    Tree       = ctx.tree.get();
    TimeSpanMs = ctx.durationMs;
    FrameTime  = std::max(1, ctx.frameMs);
    TargetNodes = {ctx.target};
    Rand       = Random(HashString(ctx.effectId));

    out.frameMs = FrameTime;
    out.leaves  = Tree ? Tree->LeafIndices(ctx.target) : std::vector<int>();
    out.frames  = TimeSpanMs > 0 ? (int)std::ceil(TimeSpanMs / FrameTime) : 0;
    out.px.assign((size_t)out.frames * out.leaves.size(), Colors::Empty);

    LeafToCol.clear();
    for(size_t i = 0; i < out.leaves.size(); i++) LeafToCol[out.leaves[i]] = (int)i;

    if(out.frames == 0 || out.leaves.empty() || !Tree) return;

    DoRender();
}

int Effect::GetNumberFrames() const
{
    if(TimeSpanMs <= 0) return 0;
    return (int)(TimeSpanMs / FrameTime);
}

double Effect::GetEffectTimeIntervalPosition(int frame) const
{
    if(TimeSpanMs <= 0) return 0;
    return (frame * (double)FrameTime) / TimeSpanMs;
}

double Effect::GetRemainingTime(int frame) const
{
    return TimeSpanMs - TimeSpanMs / 100 * (GetEffectTimeIntervalPosition(frame) * 100);
}

int Effect::DetermineDepth() const
{
    int d = INT_MAX;
    for(const NodeId& n : TargetNodes) d = std::min(d, Tree->MaxChildDepth(n));
    return d == INT_MAX ? 0 : d;
}

int Effect::ColForLeaf(int leafIndex) const
{
    auto it = LeafToCol.find(leafIndex);
    return it == LeafToCol.end() ? -1 : it->second;
}

std::vector<int> Effect::ColsForNode(const NodeId& node) const
{
    std::vector<int> cols;
    for(int l : Tree->LeafIndices(node))
    {
        int c = ColForLeaf(l);
        if(c >= 0) cols.push_back(c);
    }
    return cols;
}

void Effect::Put(int frame, int col, const Color& c)
{
    if(frame < 0 || frame >= Out->frames || col < 0 || col >= (int)Out->leaves.size()) return;
    Color& dst = Out->At(frame, col);
    if(dst.a == 0)
    {
        dst = Color(255, c.r, c.g, c.b);
    }
    else
    {
        dst = Color(255, std::max(dst.r, c.r), std::max(dst.g, c.g), std::max(dst.b, c.b));
    }
}

void Effect::AddIntentLeaves(const std::vector<int>& cols, double startMs, double durMs,
                             const Color& c0, const Color& c1, double i0, double i1)
{
    if(durMs <= 0 || cols.empty()) return;
    int f0 = (int)std::ceil(startMs / FrameTime - 1e-9);
    int f1 = (int)std::ceil((startMs + durMs) / FrameTime - 1e-9);
    f0 = std::max(f0, 0);
    f1 = std::min(f1, Out->frames);
    for(int f = f0; f < f1; f++)
    {
        double t = f * (double)FrameTime;
        double pct = (t - startMs) / durMs;
        if(pct < 0 || pct > 1) continue;
        uint8_t r = (uint8_t)(c0.r + (c1.r - c0.r) * pct);
        uint8_t g = (uint8_t)(c0.g + (c1.g - c0.g) * pct);
        uint8_t b = (uint8_t)(c0.b + (c1.b - c0.b) * pct);
        double  i = HSV::Clamp(i0 + (i1 - i0) * pct, 0, 1);
        Color   full(255, (uint8_t)(r * i), (uint8_t)(g * i), (uint8_t)(b * i));
        for(int col : cols) Put(f, col, full);
    }
}

void Effect::AddIntent(const NodeId& node, double startMs, double durMs,
                       const Color& c0, const Color& c1, double i0, double i1)
{
    AddIntentLeaves(ColsForNode(node), startMs, durMs, c0, c1, i0, i1);
}

/*---------------------------------------------------------*\
| PulseRenderer.RenderNode: segments between every curve    |
| point and gradient stop, each a linear intent.            |
\*---------------------------------------------------------*/
void Effect::AddPulse(const NodeId& node, double startMs, double durMs,
                      const Curve& level, const ColorGradient& grad, bool allowZero)
{
    std::vector<double> pts = {0.0};
    for(const CurvePoint& p : level.Points()) pts.push_back(p.x / 100.0);
    for(const ColorPoint& p : grad.ColorsList()) pts.push_back(p.position);
    pts.push_back(1.0);
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());

    std::vector<int> cols = ColsForNode(node);
    double lastPos = pts[0];
    double lastEnd = 0;
    for(size_t i = 1; i < pts.size(); i++)
    {
        double pos  = pts[i];
        double span = durMs * (pos - lastPos);
        Color  sc   = grad.GetColorAt(lastPos);
        Color  ec   = grad.GetColorAt(pos);
        double si   = level.GetValue(lastPos * 100) / 100;
        double ei   = level.GetValue(pos * 100) / 100;
        if(allowZero || !(si == 0 && ei == 0))
        {
            AddIntentLeaves(cols, startMs + lastEnd, span, sc, ec, si, ei);
        }
        lastPos = pos;
        lastEnd += span;
    }
}

std::vector<Mark> Effect::MarksInEffect(const std::string& collectionId) const
{
    std::vector<Mark> out;
    const MarkCollection* mc = Ctx ? Ctx->FindMarks(collectionId) : nullptr;
    if(!mc) return out;
    for(const Mark& m : mc->marks)
    {
        if(m.startMs >= Ctx->startMs && m.startMs <= Ctx->startMs + TimeSpanMs) out.push_back(m);
    }
    return out;
}

/*---------------------------------------------------------*\
| PixelEffect                                               |
\*---------------------------------------------------------*/
void PixelEffect::AddSetupProperties(PropertySchema& s, StringOrientation defOrientation, bool allowLocations)
{
    if(allowLocations)
    {
        s.Enum("TargetPositioning", "Target Positioning", "Setup", 0, PositioningNames()).description =
            "Strings maps each child string to a row/column; Locations uses each LED's position in the display layout.";
    }
    PropDesc& o = s.Enum("Orientation", "Orientation", "Setup", (int)defOrientation, OrientationNames());
    o.visible = [](const PropertyBag& b) { return !b.Has("TargetPositioning") || b.I("TargetPositioning") == 0; };
}

void PixelEffect::InitForTarget(PropertyBag& props, const ElementTree& tree, const NodeId& target)
{
    const ElementNode* n = tree.Find(target);
    if(!n) return;

    /*-----------------------------------------------------*\
    | Vixen takes the orientation from the target node's    |
    | Orientation property when it has one.                 |
    \*-----------------------------------------------------*/
    if(n->orientation != NodeOrientation::None && props.Has("Orientation"))
    {
        props.Set("Orientation", n->orientation == NodeOrientation::Horizontal ? 0 : 1);
    }

    /*-----------------------------------------------------*\
    | Matrix devices (keyboards, panels) read naturally by  |
    | location: rows top to bottom as laid out.             |
    \*-----------------------------------------------------*/
    if(props.Has("TargetPositioning"))
    {
        std::vector<NodeId> strings = tree.LeafParents({target});
        bool allRows = !strings.empty();
        for(const NodeId& s : strings)
        {
            if(s.find("/r") == std::string::npos) { allRows = false; break; }
        }
        if(allRows && strings.size() > 1) props.Set("TargetPositioning", 1);
    }
}

void PixelEffect::DoRender()
{
    Orientation = (StringOrientation)(P->Has("Orientation") ? P->I("Orientation") : 1);
    Positioning = (TargetPositioning)(P->Has("TargetPositioning") ? P->I("TargetPositioning") : 0);

    int nFrames = GetNumberFrames();

    /* column for each buffer pixel */
    std::vector<std::pair<int,int>> pixelXY;    /* buffer x,y per output column (-1 = none) */
    pixelXY.assign(Out->leaves.size(), {-1, -1});

    if(Positioning == TargetPositioning::Strings)
    {
        std::vector<NodeId> strings = Tree->LeafParents(TargetNodes);
        /* A target that is itself a single LED becomes a 1x1 buffer */
        if(strings.empty()) strings = TargetNodes;

        StringPixelCounts.clear();
        std::vector<std::vector<int>> stringCols;
        for(const NodeId& s : strings)
        {
            std::vector<int> cols;
            const ElementNode* sn = Tree->Find(s);
            if(sn && sn->isLeaf)
            {
                int c = ColForLeaf(sn->leafIndex);
                if(c >= 0) cols.push_back(c);
            }
            else
            {
                cols = ColsForNode(s);
            }
            StringPixelCounts.push_back((int)Tree->LeafNodes(s).size());
            stringCols.push_back(cols);
        }

        StringCount = (int)strings.size();
        MaxPixelsPerString = 0;
        for(int c : StringPixelCounts) MaxPixelsPerString = std::max(MaxPixelsPerString, c);

        int bufHt = StringCount;            /* _bufferHt */
        int bufWi = MaxPixelsPerString;     /* _bufferWi */
        BufferWi = Orientation == StringOrientation::Horizontal ? bufWi : bufHt;
        BufferHt = Orientation == StringOrientation::Horizontal ? bufHt : bufWi;
        BufferWiOffset = 0;
        BufferHtOffset = 0;

        /* peel order: string by string, pixel by pixel */
        std::vector<bool> taken(Out->leaves.size(), false);
        for(int s = 0; s < StringCount; s++)
        {
            for(int p = 0; p < (int)stringCols[s].size(); p++)
            {
                int col = stringCols[s][p];
                if(col < 0 || taken[col]) continue;
                taken[col] = true;
                if(Orientation == StringOrientation::Horizontal) pixelXY[col] = {p, s};
                else                                             pixelXY[col] = {s, p};
            }
        }
    }
    else
    {
        int xMin = INT_MAX, xMax = INT_MIN, yMin = INT_MAX, yMax = INT_MIN;
        for(int leaf : Out->leaves)
        {
            const ElementNode* n = Tree->Find(Tree->leaves[leaf]);
            if(!n) continue;
            xMin = std::min(xMin, n->locX); xMax = std::max(xMax, n->locX);
            yMin = std::min(yMin, n->locY); yMax = std::max(yMax, n->locY);
        }
        if(xMin == INT_MAX) return;
        Orientation    = StringOrientation::Vertical;
        BufferWi       = xMax - xMin + 1;
        BufferHt       = yMax - yMin + 1;
        BufferWiOffset = xMin;
        BufferHtOffset = yMin;
        StringCount    = BufferWi;
        MaxPixelsPerString = BufferHt;
        StringPixelCounts.assign(BufferWi, BufferHt);
        for(size_t col = 0; col < Out->leaves.size(); col++)
        {
            const ElementNode* n = Tree->Find(Tree->leaves[Out->leaves[col]]);
            if(!n) continue;
            /* preview Y grows downwards, buffer Y grows upwards */
            pixelXY[col] = {n->locX - xMin, yMax - n->locY};
        }
    }

    if(nFrames <= 0 || BufferWi == 0 || BufferHt == 0) return;

    PixelFrameBuffer buffer(BufferWi, BufferHt, UseBaseColor ? BaseColor : Colors::Transparent);

    SetupRender();
    for(int frame = 0; frame < nFrames; frame++)
    {
        if(Cancelled()) break;
        if(UseBaseColor)
        {
            double level = BaseLevelCurve.GetValue(GetEffectTimeIntervalPosition(frame) * 100) / 100;
            buffer.ClearBuffer(level);
        }
        else
        {
            buffer.ClearBuffer();
        }

        RenderEffect(frame, buffer);

        for(size_t col = 0; col < pixelXY.size(); col++)
        {
            if(pixelXY[col].first < 0) continue;
            Color c = ToRgbValue(buffer.GetColorAt(pixelXY[col].first, pixelXY[col].second));
            Out->At(frame, (int)col) = c;
        }
    }
    CleanUpRender();
}

double PixelEffect::CalculateAcceleration(double ratio, double accel)
{
    if(accel == 0) return ratio;
    double pctAccel   = (std::fabs(accel) - 1.0) / 9.0;
    double newAccel1  = pctAccel * 5 + (1.0 - pctAccel) * 1.5;
    double newAccel2  = 1.5 + (ratio * newAccel1);
    double finalAccel = pctAccel * newAccel2 + (1.0 - pctAccel) * newAccel1;
    if(accel > 0) return std::pow(ratio, finalAccel);
    return 1.0 - std::pow(1.0 - ratio, newAccel1);
}

double PixelEffect::GetStepAngle(int width, int height)
{
    double step = 0.5;
    int biggest = std::max(width, height);
    if(biggest > 50)  step = 0.4;
    if(biggest > 150) step = 0.3;
    if(biggest > 250) step = 0.2;
    if(biggest > 350) step = 0.1;
    return step;
}

bool PixelEffect::IsAngleBetween(double a, double b, double n)
{
    n = std::fmod(360 + std::fmod(n, 360), 360);
    a = std::fmod(3600000 + a, 360);
    b = std::fmod(3600000 + b, 360);
    if(a < b) return a <= n && n <= b;
    return a <= n || n <= b;
}

double PixelEffect::DegreesDiffernce(double a1, double a2)
{
    return std::min(360 - std::fabs(a1 - a2), std::fabs(a1 - a2));
}

double PixelEffect::GetAngleDegree(const Point& origin, int x, int y)
{
    double n = 270 - (std::atan2(origin.Y - y, origin.X - x)) * 180 / PI;
    return std::fmod(n, 360);
}

double PixelEffect::DistanceFromPoint(const Point& origin, int x, int y)
{
    return std::sqrt(std::pow(x - origin.X, 2) + std::pow(y - origin.Y, 2));
}

double PixelEffect::DistanceFromPoint(const Point& origin, const Point& p)
{
    return DistanceFromPoint(origin, p.X, p.Y);
}

double PixelEffect::AddDegrees(double angle, double degrees)
{
    double a = std::fmod(angle + degrees, 360);
    if(a < 0) a += 360;
    return a;
}

/*---------------------------------------------------------*\
| Registry                                                  |
\*---------------------------------------------------------*/
static std::vector<EffectTypeInfo>& RegistryList()
{
    static std::vector<EffectTypeInfo> list;
    return list;
}

static std::mutex& SchemaMutex()
{
    static std::mutex m;
    return m;
}

static std::map<std::string, std::shared_ptr<PropertySchema>>& SchemaCache()
{
    static std::map<std::string, std::shared_ptr<PropertySchema>> cache;
    return cache;
}

bool EffectRegistry::Register(EffectTypeInfo info)
{
    RegistryList().push_back(std::move(info));
    return true;
}

const std::vector<EffectTypeInfo>& EffectRegistry::All()
{
    static bool sorted = false;
    if(!sorted)
    {
        std::sort(RegistryList().begin(), RegistryList().end(), [](const EffectTypeInfo& a, const EffectTypeInfo& b)
        {
            if(a.group != b.group) return a.group < b.group;
            return a.name < b.name;
        });
        sorted = true;
    }
    return RegistryList();
}

const EffectTypeInfo* EffectRegistry::Find(const std::string& id)
{
    for(const EffectTypeInfo& i : RegistryList())
    {
        if(i.id == id) return &i;
    }
    return nullptr;
}

std::shared_ptr<PropertySchema> EffectRegistry::Schema(const std::string& id)
{
    std::lock_guard<std::mutex> lk(SchemaMutex());
    auto it = SchemaCache().find(id);
    if(it != SchemaCache().end()) return it->second;
    auto schema = std::make_shared<PropertySchema>();
    const EffectTypeInfo* info = Find(id);
    if(info)
    {
        std::unique_ptr<Effect> fx = info->create();
        fx->BuildSchema(*schema);
    }
    SchemaCache()[id] = schema;
    return schema;
}

PropertyBag EffectRegistry::NewProps(const std::string& id)
{
    return PropertyBag(Schema(id));
}

}
