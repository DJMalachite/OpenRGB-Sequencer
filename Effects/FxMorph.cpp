/*---------------------------------------------------------*\
| FxMorph.cpp                                               |
|                                                           |
|   Port of Vixen 3 VixenModules.Effect.Morph: polygons,    |
|   lines and ellipses drawn on a pixel matrix, either      |
|   wiped (head + fading tail), filled or outlined, in      |
|   three modes: Pattern (one shape repeated), Free Form    |
|   (many independent shapes) and Time Based (a shape that  |
|   morphs between key-framed snapshots).                   |
|                                                           |
|   Vixen draws its shapes in a WPF polygon editor. There   |
|   is no such editor here, so each shape is an item of the |
|   "Polygons" list holding its points as text in Vixen's   |
|   editor coordinate space (0,0 top left, Y downwards,     |
|   including any margin).                                  |
|                                                           |
|   Static shapes are drawn in Vixen with System.Drawing    |
|   (GDI+, aliased, PixelOffsetMode.None); that rasteriser  |
|   is emulated locally (scanline fill with pixel centres   |
|   on integer coordinates, 1 px Bresenham pen). The wipe   |
|   is Vixen's own Bresenham code, ported line by line.     |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace Seq
{

namespace
{

/*---------------------------------------------------------*\
| Enums (same order as Vixen)                               |
\*---------------------------------------------------------*/
enum MorphPolygonType
{
    PtPattern   = 0,
    PtFreeForm  = 1,
    PtTimeBased = 2
};

enum MorphFillType
{
    FtWipe    = 0,
    FtSolid   = 1,
    FtOutline = 2
};

enum MorphRepeatDirection
{
    RdLeft  = 0,
    RdRight = 1,
    RdUp    = 2,
    RdDown  = 3
};

enum MorphShapeKind
{
    SkPolygon = 0,
    SkLine    = 1,
    SkEllipse = 2
};

constexpr double MorphMaxAcceleration = 10.0;

const char* const MorphDefaultPoints = "0,0; 9,0; 9,9; 0,9";

/*---------------------------------------------------------*\
| .NET 10 (saturating) double -> int conversion             |
\*---------------------------------------------------------*/
int MorphSatInt(double v)
{
    if(std::isnan(v)) return 0;
    if(v >= 2147483647.0) return INT_MAX;
    if(v <= -2147483648.0) return INT_MIN;
    return (int)v;
}

/* C# unchecked int subtraction (wraps) */
int MorphWrapSub(int a, int b)
{
    return (int)(uint32_t)((uint32_t)a - (uint32_t)b);
}

/*---------------------------------------------------------*\
| Shape model (VixenModules.App.Polygon)                    |
\*---------------------------------------------------------*/
struct MorphPt
{
    double X = 0;
    double Y = 0;
};

struct MorphShape
{
    int                     kind = SkPolygon;
    std::vector<MorphPt>    Points;

    /* Ellipse only */
    MorphPt                 Center;
    double                  Width  = 0;
    double                  Height = 0;
    double                  Angle  = 0;

    void MovePoints(int xOffset, int yOffset)
    {
        for(MorphPt& p : Points)
        {
            p.X += xOffset;
            p.Y += yOffset;
        }
    }

    void ScalePoints(double xs, double ys)
    {
        for(MorphPt& p : Points)
        {
            p.X = p.X * xs;
            p.Y = p.Y * ys;
        }
    }

    /* WPF RotateTransform(angle, cx, cy) */
    static MorphPt Rotate(const MorphPt& p, double angle, double cx, double cy)
    {
        double rad = angle * PI / 180.0;
        double c = std::cos(rad);
        double s = std::sin(rad);
        double dx = p.X - cx;
        double dy = p.Y - cy;
        MorphPt r;
        r.X = cx + dx * c - dy * s;
        r.Y = cy + dx * s + dy * c;
        return r;
    }

    void EllipseScaleInternal(double xs, double ys)
    {
        for(MorphPt& p : Points) p = Rotate(p, -Angle, Center.X, Center.Y);
        ScalePoints(xs, ys);
        Center.X = Center.X * xs;
        Center.Y = Center.Y * ys;
        Width    = Width * xs;
        Height   = Height * ys;
        for(MorphPt& p : Points) p = Rotate(p, Angle, Center.X, Center.Y);
    }

    bool IsOutsideLimits(int width, int height) const
    {
        for(const MorphPt& p : Points)
        {
            if(p.X > width - 1 || p.Y > height - 1 || p.X < 0 || p.Y < 0) return true;
        }
        return false;
    }

    void Scale(double xs, double ys, int width, int height)
    {
        if(kind != SkEllipse)
        {
            ScalePoints(xs, ys);
            return;
        }

        EllipseScaleInternal(xs, ys);

        /*-------------------------------------------------*\
        | Vixen keeps shrinking by one pixel until the      |
        | rotated rectangle fits. Note Vixen's Y factor is  |
        | (height - 1) / height in INTEGER arithmetic, kept |
        | here. Iterations are capped (Vixen can spin).     |
        \*-------------------------------------------------*/
        int guard = 0;
        while(IsOutsideLimits(width, height) && guard++ < 10000)
        {
            EllipseScaleInternal((width - 1.0) / width, (double)((height - 1) / height));
        }
    }
};

/*---------------------------------------------------------*\
| MorphPolygon (IMorphPolygon)                              |
\*---------------------------------------------------------*/
struct MorphPolygonModel
{
    MorphShape      Shape;
    int             FillType     = FtWipe;
    int             HeadLength   = 4;
    int             HeadDuration = 20;
    int             Acceleration = 0;
    ColorGradient   HeadColor    = ColorGradient(Colors::White);
    ColorGradient   TailColor    = ColorGradient(Colors::Red);
    ColorGradient   FillColor    = ColorGradient(Colors::Red);
    Curve           HeadBrightness = Curve(Curve::Type::Flat100);
    Curve           TailBrightness = Curve(Curve::Type::Flat100);
    Curve           FillBrightness = Curve(Curve::Type::Flat100);
    double          Time         = 0;
    int             StartOffset  = 0;

    bool IsPolygon() const { return Shape.kind == SkPolygon; }
    bool IsLine()    const { return Shape.kind == SkLine; }
    bool IsEllipse() const { return Shape.kind == SkEllipse; }
    const std::vector<MorphPt>& GetPolygonPoints() const { return Shape.Points; }
};

/*---------------------------------------------------------*\
| MorphWipePolygonRenderData                                |
\*---------------------------------------------------------*/
struct MorphWipeRenderData
{
    std::vector<int>    X1Points, Y1Points, X2Points, Y2Points;
    bool                Direction = false;
    std::vector<bool>   HeadIsDone;
    double              HeadAcceleration = 0;
    double              TailAcceleration = 0;
    double              HeadVelocityZero = 0;
    double              TailVelocityZero = 0;
    double              Stagger = 0;
};

/*---------------------------------------------------------*\
| Points text: "x,y; x,y; ..." (newlines also separate)     |
\*---------------------------------------------------------*/
std::vector<MorphPt> MorphParsePoints(const std::string& text)
{
    std::vector<double> nums;
    const char* s = text.c_str();
    while(*s)
    {
        char* end = nullptr;
        double v = std::strtod(s, &end);
        if(end == s)
        {
            s++;
            continue;
        }
        nums.push_back(v);
        s = end;
    }
    std::vector<MorphPt> pts;
    for(size_t i = 0; i + 1 < nums.size(); i += 2)
    {
        MorphPt p;
        p.X = nums[i];
        p.Y = nums[i + 1];
        pts.push_back(p);
    }
    return pts;
}

std::string MorphFormatNumber(double v)
{
    if(v == std::floor(v) && std::fabs(v) < 1e9) return std::to_string((long long)v);
    std::string s = std::to_string(v);
    while(!s.empty() && s.back() == '0') s.pop_back();
    if(!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

std::string MorphFormatPoints(const std::vector<MorphPt>& pts)
{
    std::string out;
    for(size_t i = 0; i < pts.size(); i++)
    {
        if(i) out += "; ";
        out += MorphFormatNumber(pts[i].X) + "," + MorphFormatNumber(pts[i].Y);
    }
    return out;
}

/*---------------------------------------------------------*\
| Ellipse bounding rectangle corners (TL, TR, BR, BL)       |
| rotated about the centre; StartSideRotation rotates the   |
| corner order, i.e. which side the wipe starts from.       |
\*---------------------------------------------------------*/
std::vector<MorphPt> MorphEllipseCorners(const MorphPt& c, double w, double h, double angle, int startSideRotation)
{
    std::vector<MorphPt> raw(4);
    raw[0].X = c.X - w / 2.0; raw[0].Y = c.Y - h / 2.0;
    raw[1].X = c.X + w / 2.0; raw[1].Y = c.Y - h / 2.0;
    raw[2].X = c.X + w / 2.0; raw[2].Y = c.Y + h / 2.0;
    raw[3].X = c.X - w / 2.0; raw[3].Y = c.Y + h / 2.0;
    int rot = ((startSideRotation % 4) + 4) % 4;
    std::vector<MorphPt> out(4);
    for(int i = 0; i < 4; i++)
    {
        out[i] = MorphShape::Rotate(raw[(i + rot) % 4], angle, c.X, c.Y);
    }
    return out;
}

/*---------------------------------------------------------*\
| Item schema: one MorphPolygon                             |
\*---------------------------------------------------------*/
bool MorphItemIsWipe(const PropertyBag& b)  { return b.I("FillType") == FtWipe; }
bool MorphItemIsFill(const PropertyBag& b)  { return b.I("FillType") == FtSolid || b.I("FillType") == FtOutline; }
bool MorphItemIsEllipse(const PropertyBag& b) { return b.I("ShapeType") == SkEllipse; }

void MorphPolygonSchema(PropertySchema& s)
{
    const std::string cat = "Configuration";

    s.Enum("ShapeType", "Shape", cat, SkPolygon, {"Polygon", "Line", "Ellipse"}).description =
        "Kind of shape. Polygons with 3 or 4 points (and every line and ellipse) can be wiped; other polygons are filled.";

    PropDesc& pts = s.Text("Points", "Points", cat, std::string(MorphDefaultPoints));
    pts.description = "Shape points as \"x,y; x,y; ...\" with 0,0 at the top left and Y growing downwards. "
                      "A line uses its first two points. For a wipe the side from point 1 to point 2 is the start side.";
    pts.visible = [](const PropertyBag& b) { return !MorphItemIsEllipse(b); };

    PropDesc& cx = s.Double("CenterX", "Centre X", cat, 4.5, -10000, 10000, 2);
    cx.visible = MorphItemIsEllipse;
    PropDesc& cy = s.Double("CenterY", "Centre Y", cat, 4.5, -10000, 10000, 2);
    cy.visible = MorphItemIsEllipse;
    PropDesc& ew = s.Double("Width", "Width", cat, 9, 0, 10000, 2);
    ew.visible = MorphItemIsEllipse;
    PropDesc& eh = s.Double("Height", "Height", cat, 9, 0, 10000, 2);
    eh.visible = MorphItemIsEllipse;
    PropDesc& ea = s.Double("Angle", "Angle", cat, 0, -360, 360, 1);
    ea.visible = MorphItemIsEllipse;
    ea.description = "Rotation of the ellipse in degrees (clockwise).";
    PropDesc& ss = s.Int("StartSideRotation", "Start Side Rotation", cat, 0, 0, 3);
    ss.visible = MorphItemIsEllipse;
    ss.description = "Which side of the ellipse's bounding rectangle a wipe starts from.";

    s.Double("Time", "Time", cat, 0, 0, 1, 3).description =
        "Time Based mode only: where on the effect's timeline (0 to 1) this snapshot of the shape sits.";

    s.Enum("FillType", "Fill Type", cat, FtWipe, {"Wipe", "Solid", "Outline"}).description = "Fill Type";

    PropDesc& hl = s.Int("HeadLength", "Head Length", cat, 4, 0, 100);
    hl.visible = MorphItemIsWipe;
    PropDesc& hd = s.Int("HeadDuration", "Head Duration", cat, 20, 0, 100);
    hd.visible = MorphItemIsWipe;
    PropDesc& ac = s.Int("Acceleration", "Acceleration", cat, 0, -10, 10);
    ac.visible = MorphItemIsWipe;
    PropDesc& hc = s.Gradient("HeadColor", "Head Colour", cat, ColorGradient(Colors::White));
    hc.visible = MorphItemIsWipe;
    PropDesc& hb = s.CurveP("HeadBrightness", "Head Brightness", cat, Curve(Curve::Type::Flat100));
    hb.visible = MorphItemIsWipe;
    PropDesc& tc = s.Gradient("TailColor", "Tail Colour", cat, ColorGradient(Colors::Red));
    tc.visible = MorphItemIsWipe;
    PropDesc& tb = s.CurveP("TailBrightness", "Tail Brightness", cat, Curve(Curve::Type::Flat100));
    tb.visible = MorphItemIsWipe;
    PropDesc& fc = s.Gradient("FillColor", "Polygon Colour", cat, ColorGradient(Colors::Red));
    fc.visible = MorphItemIsFill;
    PropDesc& fb = s.CurveP("FillBrightness", "Fill Brightness", cat, Curve(Curve::Type::Flat100));
    fb.visible = MorphItemIsFill;
    PropDesc& so = s.Int("StartOffset", "Start Offset", cat, 0, 0, 100);
    so.visible = MorphItemIsWipe;
    so.description = "Percentage of the effect to wait before the wipe starts.";

    s.String("Label", "Label", cat, std::string(""));
}

/*---------------------------------------------------------*\
| Emulation of the GDI+ calls Vixen makes on its Bitmap     |
| (Graphics defaults: SmoothingMode None, PixelOffsetMode   |
| None => pixel (x,y) is sampled at integer (x,y)).         |
| The bitmap is Y-down, like System.Drawing.                |
\*---------------------------------------------------------*/
struct MorphBitmap
{
    int                 w = 0;
    int                 h = 0;
    std::vector<Color>  px;

    MorphBitmap(int W, int H) : w(std::max(W, 0)), h(std::max(H, 0)), px((size_t)std::max(W, 0) * std::max(H, 0), Colors::Empty) {}

    void Set(int x, int y, const Color& c)
    {
        if(x >= 0 && y >= 0 && x < w && y < h) px[(size_t)y * w + x] = c;
    }
    Color Get(int x, int y) const
    {
        if(x >= 0 && y >= 0 && x < w && y < h) return px[(size_t)y * w + x];
        return Colors::Empty;
    }
};

/* Aliased 1 px pen between integer points (both ends drawn) */
void MorphGdiLine(MorphBitmap& bmp, int x0, int y0, int x1, int y1, const Color& c)
{
    int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = (dx > dy ? dx : -dy) / 2, e2;
    int guard = 0;
    for(;;)
    {
        bmp.Set(x0, y0, c);
        if(x0 == x1 && y0 == y1) break;
        if(++guard > 1000000) break;
        e2 = err;
        if(e2 > -dx) { err -= dy; x0 += sx; }
        if(e2 < dy)  { err += dx; y0 += sy; }
    }
}

int MorphPixRound(double v)
{
    return MorphSatInt(std::floor(v + 0.5));
}

/* Alternate (even-odd) scanline fill, top-left rule */
void MorphGdiFill(MorphBitmap& bmp, const std::vector<MorphPt>& poly, const Color& c)
{
    size_t n = poly.size();
    if(n < 3) return;
    double ymin = poly[0].Y, ymax = poly[0].Y;
    for(const MorphPt& p : poly)
    {
        ymin = std::min(ymin, p.Y);
        ymax = std::max(ymax, p.Y);
    }
    int yStart = std::max(0, MorphSatInt(std::ceil(ymin)));
    int yEnd   = std::min(bmp.h - 1, MorphSatInt(std::ceil(ymax)) - 1);
    std::vector<double> xs;
    for(int y = yStart; y <= yEnd; y++)
    {
        xs.clear();
        for(size_t i = 0; i < n; i++)
        {
            const MorphPt& a = poly[i];
            const MorphPt& b = poly[(i + 1) % n];
            if(a.Y == b.Y) continue;
            const MorphPt& lo = a.Y < b.Y ? a : b;
            const MorphPt& hi = a.Y < b.Y ? b : a;
            if(y >= lo.Y && y < hi.Y)
            {
                xs.push_back(lo.X + (y - lo.Y) * (hi.X - lo.X) / (hi.Y - lo.Y));
            }
        }
        std::sort(xs.begin(), xs.end());
        for(size_t i = 0; i + 1 < xs.size(); i += 2)
        {
            int xa = std::max(0, MorphSatInt(std::ceil(xs[i])));
            int xb = std::min(bmp.w - 1, MorphSatInt(std::ceil(xs[i + 1])) - 1);
            for(int x = xa; x <= xb; x++) bmp.Set(x, y, c);
        }
    }
}

/* Graphics.FillPolygon (+ DrawPolygon) as InitialRenderPolygon */
void MorphRenderPolygon(MorphBitmap& bmp, const std::vector<Point>& pts, bool fill, const Color& c)
{
    if(pts.empty()) return;
    if(fill)
    {
        std::vector<MorphPt> f;
        for(const Point& p : pts)
        {
            MorphPt q;
            q.X = p.X;
            q.Y = p.Y;
            f.push_back(q);
        }
        MorphGdiFill(bmp, f, c);
    }
    for(size_t i = 0; i < pts.size(); i++)
    {
        const Point& a = pts[i];
        const Point& b = pts[(i + 1) % pts.size()];
        MorphGdiLine(bmp, a.X, a.Y, b.X, b.Y, c);
    }
}

/* Graphics.DrawLine as InitialRenderLine */
void MorphRenderLine(MorphBitmap& bmp, const std::vector<Point>& pts, const Color& c)
{
    if(pts.size() < 2) return;
    MorphGdiLine(bmp, pts[0].X, pts[0].Y, pts[1].X, pts[1].Y, c);
}

/*---------------------------------------------------------*\
| InitialRenderEllipse: translate to (int)centre, rotate,   |
| then Fill/DrawEllipse of the integer rectangle. GDI+      |
| builds an ellipse from four cubic Beziers; flattened here.|
\*---------------------------------------------------------*/
void MorphRenderEllipse(MorphBitmap& bmp, bool fill, const Color& c, double angle, const MorphShape& e)
{
    int    tx = MorphSatInt(e.Center.X);
    int    ty = MorphSatInt(e.Center.Y);
    int    rx0 = MorphSatInt(-e.Width / 2.0);
    int    ry0 = MorphSatInt(-e.Height / 2.0);
    int    rw  = MorphSatInt(e.Width);
    int    rh  = MorphSatInt(e.Height);

    double cx = rx0 + rw / 2.0;
    double cy = ry0 + rh / 2.0;
    double a  = rw / 2.0;
    double b  = rh / 2.0;
    const double k = 0.5522847498;

    /* Four Bezier quarters, clockwise (Y down) from 0 degrees */
    MorphPt q[13];
    q[0].X  = cx + a;      q[0].Y  = cy;
    q[1].X  = cx + a;      q[1].Y  = cy + b * k;
    q[2].X  = cx + a * k;  q[2].Y  = cy + b;
    q[3].X  = cx;          q[3].Y  = cy + b;
    q[4].X  = cx - a * k;  q[4].Y  = cy + b;
    q[5].X  = cx - a;      q[5].Y  = cy + b * k;
    q[6].X  = cx - a;      q[6].Y  = cy;
    q[7].X  = cx - a;      q[7].Y  = cy - b * k;
    q[8].X  = cx - a * k;  q[8].Y  = cy - b;
    q[9].X  = cx;          q[9].Y  = cy - b;
    q[10].X = cx + a * k;  q[10].Y = cy - b;
    q[11].X = cx + a;      q[11].Y = cy - b * k;
    q[12]   = q[0];

    double rad = angle * PI / 180.0;
    double cs = std::cos(rad);
    double sn = std::sin(rad);

    std::vector<MorphPt> path;
    const int steps = 32;
    for(int seg = 0; seg < 4; seg++)
    {
        const MorphPt& p0 = q[seg * 3];
        const MorphPt& p1 = q[seg * 3 + 1];
        const MorphPt& p2 = q[seg * 3 + 2];
        const MorphPt& p3 = q[seg * 3 + 3];
        for(int i = 0; i < steps; i++)
        {
            double t = (double)i / steps;
            double u = 1 - t;
            double x = u * u * u * p0.X + 3 * u * u * t * p1.X + 3 * u * t * t * p2.X + t * t * t * p3.X;
            double y = u * u * u * p0.Y + 3 * u * u * t * p1.Y + 3 * u * t * t * p2.Y + t * t * t * p3.Y;
            MorphPt w;
            w.X = x * cs - y * sn + tx;
            w.Y = x * sn + y * cs + ty;
            path.push_back(w);
        }
    }

    if(fill)
    {
        MorphGdiFill(bmp, path, c);
    }
    else
    {
        for(size_t i = 0; i < path.size(); i++)
        {
            const MorphPt& p = path[i];
            const MorphPt& n = path[(i + 1) % path.size()];
            MorphGdiLine(bmp, MorphPixRound(p.X), MorphPixRound(p.Y), MorphPixRound(n.X), MorphPixRound(n.Y), c);
        }
    }
}

/* CalculatePixelFlip over the whole (virtual) buffer */
void MorphCopyBitmap(const MorphBitmap& bmp, PixelFrameBuffer& fb, int bufWi, int bufHt)
{
    for(int x = 0; x < bufWi; x++)
    {
        for(int y = 0; y < bufHt; y++)
        {
            Color c = bmp.Get(x, bufHt - y - 1);
            if(!c.IsEmpty()) fb.SetPixel(x, y, c);
        }
    }
}

/* Vixen's ColorEquals(c, _emptyColor) */
bool MorphIsEmpty(const Color& c)
{
    return c.a == 0 && c.r == 0 && c.g == 0 && c.b == 0;
}

/* Mask lookup: Vixen's GetColorAt has no bounds check (it  */
/* throws); out of range is treated as not in the mask.     */
bool MorphMaskSet(const PixelFrameBuffer* mask, int x, int y)
{
    if(x < 0 || y < 0 || x >= mask->Width() || y >= mask->Height()) return false;
    return !MorphIsEmpty(mask->GetColorAt(x, y));
}

}

/*---------------------------------------------------------*\
| Morph effect                                              |
\*---------------------------------------------------------*/
class FxMorph : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Horizontal, true);

        auto isPattern   = [](const PropertyBag& b) { return b.I("PolygonType") == PtPattern; };
        auto isTimeBased = [](const PropertyBag& b) { return b.I("PolygonType") == PtTimeBased; };
        auto patternWipe = [](const PropertyBag& b) { return b.I("PolygonType") == PtPattern && b.I("FillType") == FtWipe; };

        /*-------------------------------------------------*\
        | Polygon Configuration                             |
        \*-------------------------------------------------*/
        const std::string pc = "Polygon Configuration";
        s.Enum("PolygonType", "Polygon Type", pc, PtPattern, {"Pattern", "Free Form", "Time Based"}).description =
            "Pattern repeats one shape; Free Form draws every shape independently; Time Based morphs one shape between snapshots placed on the timeline.";

        PropDesc& ft = s.Enum("FillType", "Fill Type", pc, FtWipe, {"Wipe", "Solid", "Outline"});
        ft.description = "How the polygon/line is filled (Wipe, Solid, or Outline).";
        ft.visible = isPattern;

        PropDesc& pl = s.ObjectList("MorphPolygons", "Polygons", pc, "Polygon", MorphPolygonSchema);
        pl.description = "The shapes (stands in for Vixen's polygon editor). Pattern mode uses the first shape; "
                         "Time Based mode morphs between shapes ordered by their Time.";
        {
            BagList def;
            def.items.push_back(MakeItem(SkPolygon, MorphDefaultPoints));
            pl.def = def;
        }

        s.Int("Margin", "Margin", pc, 0, 0, 100).description =
            "Margin (percent of the display element) added on every side of the drawing surface so shapes can start off the display element.";

        PropDesc& fc = s.Gradient("FillColor", "Polygon Colour", pc, ColorGradient(Colors::Red));
        fc.description = "Colour of the polygon or line.";
        fc.visible = [](const PropertyBag& b)
        {
            int t = b.I("PolygonType");
            int f = b.I("FillType");
            return t == PtTimeBased || (t == PtPattern && (f == FtSolid || f == FtOutline));
        };

        PropDesc& fb = s.CurveP("FillBrightness", "Fill Brightness", pc, Curve(Curve::Type::Flat100));
        fb.visible = isTimeBased;

        PropDesc& fp = s.Bool("FillPolygon", "Fill Polygon", pc, true);
        fp.description = "Fill the polygon (Solid) or draw only its outline.";
        fp.visible = isTimeBased;

        /*-------------------------------------------------*\
        | Pattern Configuration                             |
        \*-------------------------------------------------*/
        const std::string pat = "Pattern Configuration";
        PropDesc& rc = s.Int("RepeatCount", "Repeat Count", pat, 0, 0, 50);
        rc.description = "How many times to repeat the polygon/line.";
        rc.visible = isPattern;

        PropDesc& rd = s.Enum("RepeatDirection", "Repeat Direction", pat, RdUp, {"Left", "Right", "Up", "Down"});
        rd.description = "Direction of the repeating pattern.";
        rd.visible = isPattern;

        PropDesc& rs = s.Int("RepeatSkip", "Repeat Skip", pat, 0, 1, 100);
        rs.description = "Spacing between the repeating polygons/lines.";
        rs.visible = isPattern;

        PropDesc& st = s.Int("Stagger", "Stagger", pat, 0, 0, 100);
        st.description = "Staggers the start of the wipe of each repeated polygon/line (percent of the effect).";
        st.visible = patternWipe;

        /*-------------------------------------------------*\
        | Wipe Configuration                                |
        \*-------------------------------------------------*/
        const std::string wc = "Wipe Configuration";
        PropDesc& hl = s.Int("HeadLength", "Head Length", wc, 4, 0, 100);
        hl.description = "Length of the wipe head.";
        hl.visible = patternWipe;

        PropDesc& hd = s.Int("HeadDuration", "Head Duration", wc, 20, 0, 100);
        hd.description = "Percentage of the effect it takes the wipe head to travel across the polygon/line.";
        hd.visible = patternWipe;

        PropDesc& hc = s.Gradient("HeadColor", "Head Colour", wc, ColorGradient(Colors::White));
        hc.description = "Wipe head colour over the duration of the effect.";
        hc.visible = patternWipe;

        PropDesc& hb = s.CurveP("HeadBrightness", "Head Brightness", wc, Curve(Curve::Type::Flat100));
        hb.visible = isPattern;

        PropDesc& tc = s.Gradient("TailColor", "Tail Colour", wc, ColorGradient(Colors::Red));
        tc.description = "Wipe tail colour over the duration of the effect.";
        tc.visible = patternWipe;

        PropDesc& tb = s.CurveP("TailBrightness", "Tail Brightness", wc, Curve(Curve::Type::Flat100));
        tb.visible = isPattern;

        PropDesc& ac = s.Int("Acceleration", "Acceleration", wc, 0, -10, 10);
        ac.description = "Acceleration (positive) or deceleration (negative) of the wipe.";
        ac.visible = patternWipe;

        /*-------------------------------------------------*\
        | Hidden: display element size the shapes were      |
        | drawn for (MorphData.DisplayElementWidth/Height)  |
        \*-------------------------------------------------*/
        PropDesc& dw = s.Int("DisplayElementWidth", "Display Element Width", "Config", 0, 0, 100000);
        dw.visible = [](const PropertyBag&) { return false; };
        PropDesc& dh = s.Int("DisplayElementHeight", "Display Element Height", "Config", 0, 0, 100000);
        dh.visible = [](const PropertyBag&) { return false; };
    }

    /*-----------------------------------------------------*\
    | Morph.TargetNodesChanged for a freshly placed effect: |
    | default to a shape that fills the display element.    |
    \*-----------------------------------------------------*/
    void InitForTarget(PropertyBag& props, const ElementTree& tree, const NodeId& target) override
    {
        PixelEffect::InitForTarget(props, tree, target);

        int wi = 0, ht = 0;
        if(!ComputeBufferSize(props, tree, target, wi, ht)) return;

        const BagList& list = props.L("MorphPolygons");
        bool untouched = list.items.empty() ||
                         (list.items.size() == 1 && list.items[0] &&
                          list.items[0]->I("ShapeType") == SkPolygon &&
                          list.items[0]->S("Points") == MorphDefaultPoints);
        if(untouched)
        {
            BagList def;
            if(wi == 1 || ht == 1)
            {
                if(wi > ht)
                {
                    std::vector<MorphPt> pts(2);
                    pts[1].X = wi - 1;
                    def.items.push_back(MakeItem(SkLine, MorphFormatPoints(pts)));
                }
                else
                {
                    /* Vixen never assigns the vertical line it builds, */
                    /* so the MorphPolygon keeps its default polygon.   */
                    def.items.push_back(MakeItem(SkPolygon, MorphDefaultPoints));
                }
            }
            else
            {
                std::vector<MorphPt> pts(4);
                pts[1].X = wi - 1;
                pts[2].X = wi - 1; pts[2].Y = ht - 1;
                pts[3].Y = ht - 1;
                def.items.push_back(MakeItem(SkPolygon, MorphFormatPoints(pts)));
            }
            props.Set("MorphPolygons", def);
        }

        props.Set("DisplayElementWidth", wi);
        props.Set("DisplayElementHeight", ht);
    }

protected:
    /*-----------------------------------------------------*\
    | Settings                                              |
    \*-----------------------------------------------------*/
    int             PolygonType   = PtPattern;
    int             FillType      = FtWipe;
    int             Margin        = 0;
    int             RepeatCount   = 0;
    int             RepeatDirection = RdUp;
    int             RepeatSkip    = 0;
    int             Stagger       = 0;
    int             HeadLength    = 4;
    int             HeadDuration  = 20;
    int             Acceleration  = 0;
    ColorGradient   HeadColor;
    ColorGradient   TailColor;
    ColorGradient   FillColor;
    Curve           HeadBrightness;
    Curve           TailBrightness;
    Curve           FillBrightness;
    bool            FillPolygon   = true;

    /*-----------------------------------------------------*\
    | Render state                                          |
    \*-----------------------------------------------------*/
    std::vector<MorphPolygonModel>  MorphPolygons;
    std::vector<int>                WipePolygonIdx;
    std::vector<MorphWipeRenderData> WipeRenderData;
    std::vector<MorphPolygonModel>  PatternExpanded;
    bool                            PatternExpandedValid = false;
    int                             bufWi = 0;      /* _bufferWi (virtual, with margin) */
    int                             bufHt = 0;
    int                             marginOffsetX = 0;
    int                             marginOffsetY = 0;

    /*-----------------------------------------------------*\
    | Helpers for the schema / InitForTarget                |
    \*-----------------------------------------------------*/
    static BagPtr MakeItem(int kind, const std::string& points)
    {
        auto sub = std::make_shared<PropertySchema>();
        MorphPolygonSchema(*sub);
        BagPtr b = std::make_shared<PropertyBag>(sub);
        b->Set("ShapeType", kind);
        b->Set("Points", std::string(points));
        return b;
    }

    static bool ComputeBufferSize(const PropertyBag& props, const ElementTree& tree, const NodeId& target, int& wi, int& ht)
    {
        int positioning = props.Has("TargetPositioning") ? props.I("TargetPositioning") : 0;
        if(positioning == (int)TargetPositioning::Strings)
        {
            std::vector<NodeId> strings = tree.LeafParents({target});
            if(strings.empty()) strings = {target};
            int count = (int)strings.size();
            int maxPx = 0;
            for(const NodeId& s : strings) maxPx = std::max(maxPx, (int)tree.LeafNodes(s).size());
            int orient = props.Has("Orientation") ? props.I("Orientation") : 0;
            wi = orient == (int)StringOrientation::Horizontal ? maxPx : count;
            ht = orient == (int)StringOrientation::Horizontal ? count : maxPx;
        }
        else
        {
            int xMin = INT_MAX, xMax = INT_MIN, yMin = INT_MAX, yMax = INT_MIN;
            for(int leaf : tree.LeafIndices(target))
            {
                if(leaf < 0 || leaf >= (int)tree.leaves.size()) continue;
                const ElementNode* n = tree.Find(tree.leaves[leaf]);
                if(!n) continue;
                xMin = std::min(xMin, n->locX); xMax = std::max(xMax, n->locX);
                yMin = std::min(yMin, n->locY); yMax = std::max(yMax, n->locY);
            }
            if(xMin == INT_MAX) return false;
            wi = xMax - xMin + 1;
            ht = yMax - yMin + 1;
        }
        return wi > 0 && ht > 0;
    }

    /*-----------------------------------------------------*\
    | Build the MorphPolygon models from the property list  |
    \*-----------------------------------------------------*/
    static bool LoadItem(const PropertyBag& b, MorphPolygonModel& m)
    {
        m.Shape.kind = b.I("ShapeType");
        if(m.Shape.kind == SkEllipse)
        {
            m.Shape.Center.X = b.D("CenterX");
            m.Shape.Center.Y = b.D("CenterY");
            m.Shape.Width    = b.D("Width");
            m.Shape.Height   = b.D("Height");
            m.Shape.Angle    = b.D("Angle");
            m.Shape.Points   = MorphEllipseCorners(m.Shape.Center, m.Shape.Width, m.Shape.Height, m.Shape.Angle, b.I("StartSideRotation"));
        }
        else
        {
            m.Shape.Points = MorphParsePoints(b.S("Points"));
            if(m.Shape.kind == SkLine)
            {
                if(m.Shape.Points.size() < 2) return false;
                m.Shape.Points.resize(2);
            }
            else if(m.Shape.Points.size() < 2)
            {
                return false;
            }
        }

        m.FillType       = b.I("FillType");
        m.HeadLength     = b.I("HeadLength");
        m.HeadDuration   = b.I("HeadDuration");
        m.Acceleration   = b.I("Acceleration");
        m.HeadColor      = b.G("HeadColor");
        m.TailColor      = b.G("TailColor");
        m.FillColor      = b.G("FillColor");
        m.HeadBrightness = b.Cv("HeadBrightness");
        m.TailBrightness = b.Cv("TailBrightness");
        m.FillBrightness = b.Cv("FillBrightness");
        m.Time           = b.D("Time");
        m.StartOffset    = b.I("StartOffset");

        /* Polygon editor rule: a wipe needs 3 or 4 points */
        if(m.IsPolygon() && m.FillType == FtWipe && !(m.Shape.Points.size() == 4 || m.Shape.Points.size() == 3))
        {
            m.FillType = FtSolid;
        }
        return true;
    }

    void LoadSettings()
    {
        PolygonType     = P->I("PolygonType");
        FillType        = P->I("FillType");
        Margin          = P->I("Margin");
        RepeatCount     = P->I("RepeatCount");
        RepeatDirection = P->I("RepeatDirection");
        RepeatSkip      = P->I("RepeatSkip");
        Stagger         = P->I("Stagger");
        HeadLength      = P->I("HeadLength");
        HeadDuration    = P->I("HeadDuration");
        Acceleration    = P->I("Acceleration");
        HeadColor       = P->G("HeadColor");
        TailColor       = P->G("TailColor");
        FillColor       = P->G("FillColor");
        HeadBrightness  = P->Cv("HeadBrightness");
        TailBrightness  = P->Cv("TailBrightness");
        FillBrightness  = P->Cv("FillBrightness");
        FillPolygon     = P->B("FillPolygon");

        /* Vixen resets RepeatCount when switching to Free Form */
        if(PolygonType == PtFreeForm) RepeatCount = 0;

        MorphPolygons.clear();
        for(const BagPtr& b : P->L("MorphPolygons").items)
        {
            if(!b) continue;
            MorphPolygonModel m;
            if(LoadItem(*b, m)) MorphPolygons.push_back(std::move(m));
        }

        if(PolygonType == PtPattern)
        {
            /* Pattern mode keeps only the one user drawn shape */
            if(MorphPolygons.size() > 1) MorphPolygons.resize(1);
            if(!MorphPolygons.empty())
            {
                MorphPolygonModel& m = MorphPolygons[0];

                /* The editor pushes the shape's (possibly coerced) */
                /* fill type back to the effect's FillType.         */
                if(m.IsPolygon() && FillType == FtWipe && !(m.Shape.Points.size() == 4 || m.Shape.Points.size() == 3))
                {
                    FillType = FtSolid;
                }

                /* Top level settings forwarded to the morph polygon */
                m.FillType       = FillType;
                m.HeadLength     = HeadLength;
                m.HeadDuration   = HeadDuration;
                m.Acceleration   = Acceleration;
                m.HeadColor      = HeadColor;
                m.TailColor      = TailColor;
                m.HeadBrightness = HeadBrightness;
                m.TailBrightness = TailBrightness;
                m.FillBrightness = FillBrightness;
            }
        }
        else if(PolygonType == PtTimeBased)
        {
            /* The editor sorts the snapshots by time */
            std::stable_sort(MorphPolygons.begin(), MorphPolygons.end(),
                             [](const MorphPolygonModel& a, const MorphPolygonModel& b) { return a.Time < b.Time; });

            /* FillBrightness setter is forwarded to every polygon */
            for(MorphPolygonModel& m : MorphPolygons) m.FillBrightness = FillBrightness;

            /* One snapshot: rendered as Free Form (RenderEffectInternal) */
            if(MorphPolygons.size() == 1)
            {
                MorphPolygons[0].FillColor = FillColor;
                MorphPolygons[0].FillType  = FillPolygon ? FtSolid : FtOutline;
            }
        }
    }

    /*-----------------------------------------------------*\
    | SetupRender                                           |
    \*-----------------------------------------------------*/
    void SetupRender() override
    {
        LoadSettings();

        int dew = P->I("DisplayElementWidth");
        int deh = P->I("DisplayElementHeight");

        /* Previous virtual size (stored display element + margin) */
        int pmx = (int)BankersRound(dew * Margin / 100.0);
        int pmy = (int)BankersRound(deh * Margin / 100.0);
        int previousBufferWi = dew + 2 * pmx;
        int previousBufferHt = deh + 2 * pmy;

        UpdateVirtualFrameBufferSize();
        ScaleShapesToFitDisplayElement(previousBufferWi, previousBufferHt);

        WipeRenderData.clear();
        WipePolygonIdx.clear();
        SetupRenderPattern();

        PatternExpanded.clear();
        PatternExpandedValid = false;
    }

    void UpdateVirtualFrameBufferSize()
    {
        marginOffsetX = (int)BankersRound(BufferWi * Margin / 100.0);
        marginOffsetY = (int)BankersRound(BufferHt * Margin / 100.0);
        bufWi = BufferWi + 2 * marginOffsetX;
        bufHt = BufferHt + 2 * marginOffsetY;
    }

    void ScaleShapesToFitDisplayElement(int previousBufferWidth, int previousBufferHeight)
    {
        if((previousBufferWidth != bufWi || previousBufferHeight != bufHt) &&
           previousBufferHeight != 0 && previousBufferWidth != 0 && bufWi != 0 && bufHt != 0)
        {
            for(MorphPolygonModel& m : MorphPolygons)
            {
                double wd = previousBufferWidth - 1.0;
                if(wd == 0.0) wd = 1.0;
                double hd = previousBufferHeight - 1.0;
                if(hd == 0.0) hd = 1.0;
                m.Shape.Scale((bufWi - 1.0) / wd, (bufHt - 1.0) / hd, bufWi, bufHt);
            }
        }
    }

    /*-----------------------------------------------------*\
    | GetWipePolygons                                       |
    \*-----------------------------------------------------*/
    std::vector<int> GetWipePolygons() const
    {
        std::vector<int> out;
        for(int i = 0; i < (int)MorphPolygons.size(); i++)
        {
            const MorphPolygonModel& mp = MorphPolygons[i];
            if(mp.FillType != FtWipe) continue;
            if((mp.IsPolygon() && (mp.Shape.Points.size() == 4 || mp.Shape.Points.size() == 3)) ||
               mp.IsLine() || mp.IsEllipse())
            {
                out.push_back(i);
            }
        }
        return out;
    }

    /*-----------------------------------------------------*\
    | SetupRenderPattern: per wipe polygon side point lists,|
    | direction and wipe kinematics.                        |
    \*-----------------------------------------------------*/
    void SetupRenderPattern()
    {
        /* Time Based with several snapshots never wipes */
        if(PolygonType == PtTimeBased && MorphPolygons.size() > 1) return;

        WipePolygonIdx = GetWipePolygons();
        double total = TimeSpanMs;

        for(size_t pi = 0; pi < WipePolygonIdx.size(); pi++)
        {
            const MorphPolygonModel& mp = MorphPolygons[WipePolygonIdx[pi]];
            MorphWipeRenderData rd;

            if(PolygonType == PtPattern)
            {
                for(int i = 0; i < RepeatCount + 1; i++) rd.HeadIsDone.push_back(false);
                rd.Stagger = Stagger;
                if(total * (rd.Stagger / 100.0) * RepeatCount > total)
                {
                    rd.Stagger = (int)(((total / RepeatCount) / total) * 100);
                }
            }
            else
            {
                rd.HeadIsDone.push_back(false);
                rd.Stagger = mp.StartOffset;
            }

            /* Polygon model: triangle, ellipse and line become 4 points */
            const std::vector<MorphPt>& sp = mp.Shape.Points;
            std::vector<MorphPt> model;
            if(mp.IsPolygon() && sp.size() == 3)
            {
                model = {sp[0], sp[1], sp[2], sp[2]};
            }
            else if(mp.IsEllipse())
            {
                model = {sp[0], sp[1], sp[2], sp[3]};
            }
            else if(mp.IsLine())
            {
                model = {sp[0], sp[0], sp[1], sp[1]};
            }
            else
            {
                model = sp;
            }

            StoreLine(MorphSatInt(model[1].X), bufHt - MorphSatInt(model[1].Y) - 1,
                      MorphSatInt(model[2].X), bufHt - MorphSatInt(model[2].Y) - 1,
                      rd.X1Points, rd.Y1Points);
            StoreLine(MorphSatInt(model[0].X), bufHt - MorphSatInt(model[0].Y) - 1,
                      MorphSatInt(model[3].X), bufHt - MorphSatInt(model[3].Y) - 1,
                      rd.X2Points, rd.Y2Points);

            rd.Direction = CalculateDirection(model);

            int length = GetLengthOfWipePolygon(rd);

            double time;
            if(RepeatCount == 0 && mp.StartOffset != 0)
            {
                time = total - total * (rd.Stagger / 100.0);
            }
            else
            {
                time = total - total * (rd.Stagger / 100.0) * RepeatCount;
            }

            int polygonLengthForHead = length + mp.HeadLength;

            if(mp.Acceleration != 0)
            {
                if(mp.Acceleration < 0)
                {
                    rd.HeadAcceleration = GetNegativeAcceleration(polygonLengthForHead, time * (mp.HeadDuration / 100.0), mp) * std::fabs(mp.Acceleration / MorphMaxAcceleration);
                    rd.TailAcceleration = GetNegativeAcceleration(length, time, mp) * std::fabs(mp.Acceleration / MorphMaxAcceleration);
                }
                else
                {
                    rd.HeadAcceleration = GetPositiveAcceleration(length, time * (mp.HeadDuration / 100.0)) * mp.Acceleration / MorphMaxAcceleration;
                    rd.TailAcceleration = GetPositiveAcceleration(length, time) * mp.Acceleration / MorphMaxAcceleration;
                }
            }
            else
            {
                rd.HeadAcceleration = 0;
                rd.TailAcceleration = 0;
            }

            rd.HeadVelocityZero = GetIncreasingVelocityZero(rd.HeadAcceleration, polygonLengthForHead, time * (mp.HeadDuration / 100.0));
            rd.TailVelocityZero = GetIncreasingVelocityZero(rd.TailAcceleration, length, time);

            WipeRenderData.push_back(std::move(rd));
        }
    }

    bool CalculateDirection(const std::vector<MorphPt>& m) const
    {
        int x1A = MorphSatInt(m[1].X);
        int y1A = bufHt - MorphSatInt(m[1].Y);
        int x1B = MorphSatInt(m[0].X);
        int y1B = bufHt - MorphSatInt(m[0].Y);
        int x2A = MorphSatInt(m[2].X);
        int y2A = bufHt - MorphSatInt(m[2].Y);
        int x2B = MorphSatInt(m[3].X);
        int y2B = bufHt - MorphSatInt(m[3].Y);
        int direction = (x2A - x1A) + (x2B - x1B) + (y2A - y1A) + (y2B - y1B);
        return direction >= 0;
    }

    static void StoreLine(int x0, int y0, int x1, int y1, std::vector<int>& vx, std::vector<int>& vy)
    {
        int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = (dx > dy ? dx : -dy) / 2, e2;
        int guard = 0;
        for(;;)
        {
            vx.push_back(x0);
            vy.push_back(y0);
            if(x0 == x1 && y0 == y1) break;
            if(++guard > 1000000) break;
            e2 = err;
            if(e2 > -dx) { err -= dy; x0 += sx; }
            if(e2 < dy)  { err += dx; y0 += sy; }
        }
    }

    static int GetLengthOfWipePolygon(const MorphWipeRenderData& rd)
    {
        int length = (int)rd.X1Points.size();
        if((int)rd.X2Points.size() > length) length = (int)rd.X2Points.size();
        return length;
    }

    /*-----------------------------------------------------*\
    | Wipe kinematics (math.stackexchange 1777751)          |
    \*-----------------------------------------------------*/
    static double GetIncreasingVelocityZero(double acceleration, double length, double time)
    {
        double t = time;
        double i = acceleration;
        return (length - 1.0 / 6.0 * i * t * t * t) / t;
    }

    static double GetIncreasingHeadPosition(double acceleration, double time, double velocityZero)
    {
        double t = time;
        double i = acceleration;
        double v = velocityZero;
        return 1.0 / 6.0 * (i * t * t * t) + (v * t);
    }

    static double GetPositiveAcceleration(int length, double time)
    {
        return length / (time * time * time) * 6.0;
    }

    bool IsIncreasingAccelerationValid(double acceleration, double length, double time) const
    {
        double t = time;
        double i = acceleration;
        double v = (length - 1.0 / 6.0 * i * t * t * t) / t;
        bool valid = true;
        double xPrevious = 0;
        for(double ti = 0; ti < t; ti += FrameTime)
        {
            double x = GetIncreasingHeadPosition(i, ti, v);
            if(x < xPrevious)
            {
                valid = false;
                break;
            }
            xPrevious = x;
        }
        return (v > 0.0) && valid;
    }

    double RefineAcceleration(double invalidAcceleration, double validAcceleration, int length, double time) const
    {
        const int MaxIterations = 10000;
        int iterations = 0;
        while(invalidAcceleration != validAcceleration && iterations < MaxIterations)
        {
            double test = (invalidAcceleration + validAcceleration) / 2.0;
            if(IsIncreasingAccelerationValid(test, length, time)) validAcceleration = test;
            else                                                  invalidAcceleration = test;
            iterations++;
        }
        return validAcceleration;
    }

    double GetNegativeAcceleration(int length, double time, const MorphPolygonModel& mp) const
    {
        double tailAcceleration = mp.Acceleration;
        double previousAcceleration = 0.0;
        int guard = 0;
        while(!IsIncreasingAccelerationValid(tailAcceleration, length, time) && guard++ < 4000)
        {
            previousAcceleration = tailAcceleration;
            tailAcceleration = tailAcceleration / 2.0;
        }
        return RefineAcceleration(previousAcceleration, tailAcceleration, length, time);
    }

    /*-----------------------------------------------------*\
    | Colours                                               |
    \*-----------------------------------------------------*/
    static Color ScaleBrightness(const Color& c, const Curve& curve, double intervalPos)
    {
        HSV hsv = HSV::FromRGB(c);
        hsv.V *= curve.GetValue(intervalPos * 100) / 100;
        return hsv.ToRGB();
    }

    static Color GetHeadColor(double intervalPos, const MorphPolygonModel& mp)
    {
        return ScaleBrightness(mp.HeadColor.GetColorAt(intervalPos), mp.HeadBrightness, intervalPos);
    }

    static Color GetTailColor(double intervalPos, const MorphPolygonModel& mp)
    {
        return ScaleBrightness(mp.TailColor.GetColorAt(intervalPos), mp.TailBrightness, intervalPos);
    }

    Color GetFillColor(double intervalPos, const Curve& intensity) const
    {
        return ScaleBrightness(FillColor.GetColorAt(intervalPos), intensity, intervalPos);
    }

    static Color GetFillColor(double intervalPos, const MorphPolygonModel& mp)
    {
        return ScaleBrightness(mp.FillColor.GetColorAt(intervalPos), mp.FillBrightness, intervalPos);
    }

    /*-----------------------------------------------------*\
    | RenderEffect: margin => virtual frame buffer          |
    | (Locations mode maps to the same virtual pixels, see  |
    | UpdateFrameBufferForLocationPixel).                   |
    \*-----------------------------------------------------*/
    void RenderEffect(int frameNum, PixelFrameBuffer& frameBuffer) override
    {
        if(Margin != 0)
        {
            PixelFrameBuffer virt(bufWi, bufHt, Colors::Empty);
            RenderEffectInternal(frameNum, virt);
            for(int x = 0; x < BufferWi; x++)
            {
                for(int y = 0; y < BufferHt; y++)
                {
                    frameBuffer.SetPixel(x, y, virt.GetColorAt(x + marginOffsetX, y + marginOffsetY));
                }
            }
        }
        else
        {
            RenderEffectInternal(frameNum, frameBuffer);
        }
    }

    void RenderEffectInternal(int frameNum, PixelFrameBuffer& fb)
    {
        double intervalPos = GetEffectTimeIntervalPosition(frameNum);
        switch(PolygonType)
        {
            case PtTimeBased:
                if(MorphPolygons.size() > 1)      RenderEffectTimeBased(frameNum, fb, intervalPos);
                else if(MorphPolygons.size() == 1) RenderEffectFreeForm(frameNum, fb, intervalPos);
                break;
            case PtPattern:
                RenderEffectPattern(frameNum, fb, intervalPos);
                break;
            case PtFreeForm:
                RenderEffectFreeForm(frameNum, fb, intervalPos);
                break;
            default:
                break;
        }
    }

    /*-----------------------------------------------------*\
    | Free Form                                             |
    \*-----------------------------------------------------*/
    void RenderEffectFreeForm(int frameNum, PixelFrameBuffer& fb, double intervalPos)
    {
        RenderEffectWipes(frameNum, fb, intervalPos);

        std::vector<const MorphPolygonModel*> statics;
        std::vector<const MorphPolygonModel*> ellipses;
        for(const MorphPolygonModel& mp : MorphPolygons)
        {
            if(mp.FillType == FtWipe) continue;
            if(mp.IsPolygon() || mp.IsLine()) statics.push_back(&mp);
            else if(mp.IsEllipse())          ellipses.push_back(&mp);
        }
        RenderStaticPolygons(fb, intervalPos, statics);
        RenderStaticEllipses(fb, intervalPos, ellipses);
    }

    /*-----------------------------------------------------*\
    | Pattern                                               |
    \*-----------------------------------------------------*/
    void ExpandPatternMorphPolygons()
    {
        PatternExpanded.clear();
        if(MorphPolygons.empty()) return;

        MorphPolygons[0].FillType  = FillType;
        MorphPolygons[0].FillColor = FillColor;
        MorphPolygons[0].StartOffset = 0;
        PatternExpanded.push_back(MorphPolygons[0]);

        for(int index = 0; index < RepeatCount; index++)
        {
            MorphPolygonModel mp = PatternExpanded.back();
            mp.StartOffset = Stagger * (index + 1);
            switch(RepeatDirection)
            {
                case RdDown:
                    mp.Shape.MovePoints(0, RepeatSkip);
                    UpdateEllipseForYOffset(mp, RepeatSkip);
                    break;
                case RdUp:
                    mp.Shape.MovePoints(0, -RepeatSkip);
                    UpdateEllipseForYOffset(mp, -RepeatSkip);
                    break;
                case RdLeft:
                    mp.Shape.MovePoints(-RepeatSkip, 0);
                    UpdateEllipseForXOffset(mp, -RepeatSkip);
                    break;
                case RdRight:
                    mp.Shape.MovePoints(RepeatSkip, 0);
                    UpdateEllipseForXOffset(mp, RepeatSkip);
                    break;
                default:
                    break;
            }
            PatternExpanded.push_back(std::move(mp));
        }
    }

    static void UpdateEllipseForYOffset(MorphPolygonModel& mp, int yOffset)
    {
        if(!mp.IsEllipse()) return;
        for(MorphPt& p : mp.Shape.Points) p.Y += yOffset;
        mp.Shape.Center.Y += yOffset;
    }

    static void UpdateEllipseForXOffset(MorphPolygonModel& mp, int xOffset)
    {
        if(!mp.IsEllipse()) return;
        for(MorphPt& p : mp.Shape.Points) p.X += xOffset;
        mp.Shape.Center.X += xOffset;
    }

    void RenderEffectPattern(int frameNum, PixelFrameBuffer& fb, double intervalPos)
    {
        if(MorphPolygons.empty()) return;

        if(FillType == FtWipe)
        {
            RenderEffectWipes(frameNum, fb, intervalPos);
        }
        else
        {
            if(!PatternExpandedValid)
            {
                ExpandPatternMorphPolygons();
                PatternExpandedValid = true;
            }

            std::vector<const MorphPolygonModel*> list;
            for(const MorphPolygonModel& mp : PatternExpanded) list.push_back(&mp);

            if(MorphPolygons[0].IsPolygon() || MorphPolygons[0].IsLine()) RenderStaticPolygons(fb, intervalPos, list);
            else                                                         RenderStaticEllipses(fb, intervalPos, list);
        }
    }

    /*-----------------------------------------------------*\
    | Static shapes (GDI+ bitmap, then flipped copy)        |
    \*-----------------------------------------------------*/
    void RenderStaticPolygons(PixelFrameBuffer& fb, double intervalPos, const std::vector<const MorphPolygonModel*>& list)
    {
        if(list.empty()) return;
        MorphBitmap bmp(bufWi, bufHt);
        for(const MorphPolygonModel* mp : list)
        {
            std::vector<Point> points;
            for(const MorphPt& p : mp->GetPolygonPoints())
            {
                Point q;
                q.X = MorphSatInt(std::round(p.X));     /* MidpointRounding.AwayFromZero */
                q.Y = MorphSatInt(std::round(p.Y));
                points.push_back(q);
            }
            if(points.size() > 2) MorphRenderPolygon(bmp, points, mp->FillType == FtSolid, GetFillColor(intervalPos, *mp));
            else                  MorphRenderLine(bmp, points, GetFillColor(intervalPos, *mp));
        }
        MorphCopyBitmap(bmp, fb, bufWi, bufHt);
    }

    void RenderStaticEllipses(PixelFrameBuffer& fb, double intervalPos, const std::vector<const MorphPolygonModel*>& list)
    {
        if(list.empty()) return;
        MorphBitmap bmp(bufWi, bufHt);
        for(const MorphPolygonModel* mp : list)
        {
            if(!mp->IsEllipse()) continue;
            MorphRenderEllipse(bmp, mp->FillType == FtSolid || mp->FillType == FtWipe,
                               GetFillColor(intervalPos, *mp), mp->Shape.Angle, mp->Shape);
        }
        MorphCopyBitmap(bmp, fb, bufWi, bufHt);
    }

    void RenderStaticPolygon(PixelFrameBuffer& fb, double intervalPos, const std::vector<Point>& points, const Curve& intensity)
    {
        MorphBitmap bmp(bufWi, bufHt);
        if(points.size() > 2) MorphRenderPolygon(bmp, points, FillPolygon, GetFillColor(intervalPos, intensity));
        else                  MorphRenderLine(bmp, points, GetFillColor(intervalPos, intensity));
        MorphCopyBitmap(bmp, fb, bufWi, bufHt);
    }

    void RenderStaticEllipse(PixelFrameBuffer& fb, double angle, const MorphShape& ellipse, bool fill, const Color& color)
    {
        MorphBitmap bmp(bufWi, bufHt);
        MorphRenderEllipse(bmp, fill, color, angle, ellipse);
        MorphCopyBitmap(bmp, fb, bufWi, bufHt);
    }

    /*-----------------------------------------------------*\
    | Time Based                                            |
    \*-----------------------------------------------------*/
    void RenderEffectTimeBased(int frameNum, PixelFrameBuffer& fb, double intervalPos)
    {
        if(MorphPolygons.empty()) return;
        const MorphPolygonModel& first = MorphPolygons[0];

        std::vector<int> filtered;
        if(first.IsPolygon())
        {
            size_t n = first.Shape.Points.size();
            for(int i = 0; i < (int)MorphPolygons.size(); i++)
            {
                if(MorphPolygons[i].IsPolygon() && MorphPolygons[i].Shape.Points.size() == n) filtered.push_back(i);
            }
            RenderEffectTimeBasedMorphPolygon(frameNum, filtered, fb, intervalPos);
        }
        else if(first.IsLine())
        {
            for(int i = 0; i < (int)MorphPolygons.size(); i++)
            {
                if(MorphPolygons[i].IsLine()) filtered.push_back(i);
            }
            RenderEffectTimeBasedMorphPolygon(frameNum, filtered, fb, intervalPos);
        }
        else if(first.IsEllipse())
        {
            for(int i = 0; i < (int)MorphPolygons.size(); i++)
            {
                if(MorphPolygons[i].IsEllipse()) filtered.push_back(i);
            }
            RenderEffectTimeBasedMorphEllipse(frameNum, filtered, fb);
            (void)intervalPos;
        }
    }

    /*-----------------------------------------------------*\
    | Vixen loops over the filtered list's count but reads  |
    | the full MorphPolygons list - kept as is.             |
    \*-----------------------------------------------------*/
    int FindTwoPolygonsOnTimeline(double time, const std::vector<int>& filtered) const
    {
        int polygonIndex = -1;
        double timeFraction = time / TimeSpanMs;
        for(int index = (int)filtered.size() - 1; index >= 1; index--)
        {
            if(index >= (int)MorphPolygons.size()) continue;
            const MorphPolygonModel& a = MorphPolygons[index - 1];
            const MorphPolygonModel& b = MorphPolygons[index];
            if(a.Time < timeFraction && timeFraction <= b.Time)
            {
                polygonIndex = index - 1;
                break;
            }
        }
        return polygonIndex;
    }

    Point CalculateIntermediatePoint(double time, const MorphPt& s, const MorphPt& e, double startTime, double endTime) const
    {
        double totalTimeOnLine = (endTime - startTime) * TimeSpanMs;
        double velocityX = (e.X - s.X) / totalTimeOnLine;
        double velocityY = (e.Y - s.Y) / totalTimeOnLine;
        double current = time - (startTime * TimeSpanMs);
        double x = s.X + velocityX * current;
        double y = s.Y + velocityY * current;
        Point p;
        p.X = MorphSatInt(BankersRound(x));
        p.Y = MorphSatInt(BankersRound(y));
        return p;
    }

    double CalculateIntermediateValue(double time, double startValue, double endValue, double startTime, double endTime) const
    {
        double totalTimeOnLine = (endTime - startTime) * TimeSpanMs;
        double velocity = (endValue - startValue) / totalTimeOnLine;
        double current = time - (startTime * TimeSpanMs);
        return startValue + velocity * current;
    }

    void RenderEffectTimeBasedMorphPolygon(int frameNum, const std::vector<int>& filtered, PixelFrameBuffer& fb, double intervalPos)
    {
        double time = (double)frameNum * FrameTime;
        int polygonIndex = FindTwoPolygonsOnTimeline(time, filtered);
        if(polygonIndex < (int)MorphPolygons.size() - 1 && polygonIndex != -1)
        {
            const MorphPolygonModel& sp = MorphPolygons[polygonIndex];
            const MorphPolygonModel& ep = MorphPolygons[polygonIndex + 1];
            size_t count = std::min(sp.GetPolygonPoints().size(), ep.GetPolygonPoints().size());
            std::vector<Point> points;
            for(size_t i = 0; i < count; i++)
            {
                points.push_back(CalculateIntermediatePoint(time, sp.GetPolygonPoints()[i], ep.GetPolygonPoints()[i], sp.Time, ep.Time));
            }
            RenderStaticPolygon(fb, intervalPos, points, FillBrightness);
        }
    }

    void RenderEffectTimeBasedMorphEllipse(int frameNum, const std::vector<int>& filtered, PixelFrameBuffer& fb)
    {
        double time = (double)frameNum * FrameTime;
        double intervalPos = GetEffectTimeIntervalPosition(frameNum);
        int polygonIndex = FindTwoPolygonsOnTimeline(time, filtered);
        if(polygonIndex < (int)MorphPolygons.size() - 1 && polygonIndex != -1)
        {
            const MorphPolygonModel& sp = MorphPolygons[polygonIndex];
            const MorphPolygonModel& ep = MorphPolygons[polygonIndex + 1];
            if(!sp.IsEllipse() || !ep.IsEllipse()) return;

            Point c = CalculateIntermediatePoint(time, sp.Shape.Center, ep.Shape.Center, sp.Time, ep.Time);
            MorphShape e = sp.Shape;
            e.Center.X = c.X;
            e.Center.Y = c.Y;
            e.Angle  = CalculateIntermediateValue(time, sp.Shape.Angle,  ep.Shape.Angle,  sp.Time, ep.Time);
            e.Width  = CalculateIntermediateValue(time, sp.Shape.Width,  ep.Shape.Width,  sp.Time, ep.Time);
            e.Height = CalculateIntermediateValue(time, sp.Shape.Height, ep.Shape.Height, sp.Time, ep.Time);

            RenderStaticEllipse(fb, e.Angle, e, FillPolygon, GetFillColor(intervalPos, FillBrightness));
        }
    }

    /*-----------------------------------------------------*\
    | Wipes                                                 |
    \*-----------------------------------------------------*/
    static std::vector<int> UpdatePointList(const std::vector<int>& pts, int offset)
    {
        std::vector<int> out;
        out.reserve(pts.size());
        for(int p : pts) out.push_back(p + offset);
        return out;
    }

    void RenderEffectWipes(int frameNum, PixelFrameBuffer& fb, double intervalPos)
    {
        for(size_t pi = 0; pi < WipePolygonIdx.size() && pi < WipeRenderData.size(); pi++)
        {
            const MorphPolygonModel& mp = MorphPolygons[WipePolygonIdx[pi]];
            MorphWipeRenderData& rd = WipeRenderData[pi];

            /* Vixen re-filters at render; a shape whose fill type */
            /* changed since setup (Time Based) no longer wipes.   */
            if(mp.FillType != FtWipe) continue;

            int length = GetLengthOfWipePolygon(rd);
            double time = TimeSpanMs;

            std::vector<int> x1 = rd.X1Points;
            std::vector<int> x2 = rd.X2Points;
            std::vector<int> y1 = rd.Y1Points;
            std::vector<int> y2 = rd.Y2Points;

            bool hasMask = mp.IsEllipse();
            MorphPolygonModel ellipseMask = mp;

            for(int index = 0; index < RepeatCount + 1; index++)
            {
                double timeInWipe = (double)frameNum * FrameTime;
                if(RepeatCount == 0 && mp.StartOffset != 0)
                {
                    timeInWipe = timeInWipe - ((rd.Stagger / 100.0) * time);
                }
                else
                {
                    timeInWipe = timeInWipe - (index * (rd.Stagger / 100.0) * time);
                }

                if(timeInWipe >= 0.0)
                {
                    double headPosition = GetIncreasingHeadPosition(rd.HeadAcceleration, timeInWipe, rd.HeadVelocityZero);

                    if(headPosition > length + mp.HeadLength - 1)
                    {
                        if(index < (int)rd.HeadIsDone.size()) rd.HeadIsDone[index] = true;
                    }
                    if(index < (int)rd.HeadIsDone.size() && rd.HeadIsDone[index])
                    {
                        headPosition = length + mp.HeadLength;
                    }

                    int tailPosition = MorphSatInt(GetIncreasingHeadPosition(rd.TailAcceleration, timeInWipe, rd.TailVelocityZero));

                    double intervalHeadPos = headPosition / length;

                    Color headColor = GetHeadColor(intervalPos, mp);
                    Color tailColor = GetTailColor(intervalPos, mp);

                    PixelFrameBuffer* mask = nullptr;
                    PixelFrameBuffer maskBuffer(hasMask ? bufWi : 0, hasMask ? bufHt : 0, Colors::Empty);
                    if(hasMask)
                    {
                        mask = &maskBuffer;
                        RenderStaticEllipse(maskBuffer, mp.Shape.Angle, ellipseMask.Shape, true, Colors::Red);
                    }

                    if(rd.X1Points.size() > rd.X2Points.size())
                    {
                        DrawWipe(intervalHeadPos, fb, mask, tailPosition, x2, y2, x1, y1, length, rd.Direction, headColor, tailColor, mp.HeadLength);
                    }
                    else
                    {
                        DrawWipe(intervalHeadPos, fb, mask, tailPosition, x1, y1, x2, y2, length, rd.Direction, headColor, tailColor, mp.HeadLength);
                    }
                }

                /*-----------------------------------------*\
                | Next repeat. Point lists are in frame     |
                | buffer space (Y up); Vixen moves the      |
                | ellipse mask (editor space, Y down) by    |
                | the same signed offset - kept as is.      |
                \*-----------------------------------------*/
                switch(RepeatDirection)
                {
                    case RdDown:
                        y1 = UpdatePointList(y1, -RepeatSkip);
                        y2 = UpdatePointList(y2, -RepeatSkip);
                        UpdateEllipseForYOffset(ellipseMask, -RepeatSkip);
                        break;
                    case RdUp:
                        y1 = UpdatePointList(y1, RepeatSkip);
                        y2 = UpdatePointList(y2, RepeatSkip);
                        UpdateEllipseForYOffset(ellipseMask, RepeatSkip);
                        break;
                    case RdLeft:
                        x1 = UpdatePointList(x1, -RepeatSkip);
                        x2 = UpdatePointList(x2, -RepeatSkip);
                        UpdateEllipseForXOffset(ellipseMask, -RepeatSkip);
                        break;
                    case RdRight:
                        x1 = UpdatePointList(x1, RepeatSkip);
                        x2 = UpdatePointList(x2, RepeatSkip);
                        UpdateEllipseForXOffset(ellipseMask, RepeatSkip);
                        break;
                    default:
                        break;
                }
            }
        }
    }

    static double GetTailIntensity(int x, int tailStartPosition, int tailEndPosition)
    {
        double intensity = (x - tailStartPosition + 1.0) / ((double)(tailEndPosition - tailStartPosition));
        if(intensity > .5) intensity = 1.0;
        else               intensity = intensity / .5;
        return intensity;
    }

    void DrawWipe(double intervalHeadPos, PixelFrameBuffer& fb, const PixelFrameBuffer* mask, int tailPosition,
                  const std::vector<int>& xShort, const std::vector<int>& yShort,
                  const std::vector<int>& xLong, const std::vector<int>& yLong,
                  int length, bool direction, const Color& headColor, const Color& tailColor, int headLength)
    {
        int endOfHead   = MorphSatInt(BankersRound(length * intervalHeadPos));
        int startOfHead = MorphWrapSub(endOfHead, headLength);
        if(startOfHead < 0) startOfHead = 0;
        if(startOfHead > length - 1) startOfHead = length;

        /*-------------------------------------------------*\
        | Tail. Indices below zero throw in Vixen; those    |
        | steps are skipped here (and not iterated one by   |
        | one when the tail starts far off the polygon).    |
        \*-------------------------------------------------*/
        double xStart = tailPosition;
        if(xStart <= -1.0)
        {
            double k = std::ceil((-1.0 - xStart) / 0.1);
            xStart = xStart + k * 0.1;
            while(xStart <= -1.0) xStart += 0.1;
        }
        for(double x = xStart; x < startOfHead; x += 0.1)
        {
            HSV hsv = HSV::FromRGB(tailColor);
            int index = MorphSatInt(x);
            hsv.V *= GetTailIntensity(index, tailPosition, startOfHead);
            DrawThickLine(x, length, xShort, yShort, xLong, yLong, hsv.ToRGB(), direction, fb, mask);
        }

        /* Head last so it wins where head and tail overlap */
        if(startOfHead < length)
        {
            if(endOfHead > length - 1) endOfHead = length - 1;
            for(double x = startOfHead; x < endOfHead; x += 0.1)
            {
                DrawThickLine(x, length, xShort, yShort, xLong, yLong, headColor, direction, fb, mask);
            }
        }
    }

    void DrawThickLine(double longIndex, int length,
                       const std::vector<int>& xShort, const std::vector<int>& yShort,
                       const std::vector<int>& xLong, const std::vector<int>& yLong,
                       const Color& color, bool direction, PixelFrameBuffer& fb, const PixelFrameBuffer* mask)
    {
        int shortLength = (int)xShort.size();
        double pct = longIndex / length;
        int shortIndex = MorphSatInt(shortLength * pct);
        int longI = MorphSatInt(longIndex);
        if(shortIndex < 0 || shortIndex >= shortLength || longI < 0 || longI >= (int)xLong.size()) return;
        DrawThickLine(xShort[shortIndex], yShort[shortIndex], xLong[longI], yLong[longI], color, direction, fb, mask);
    }

    /* Vixen's thick Bresenham line (fills diagonal gaps) */
    void DrawThickLine(int x0_, int y0_, int x1_, int y1_, const Color& color, bool direction,
                       PixelFrameBuffer& fb, const PixelFrameBuffer* mask)
    {
        int x0 = x0_;
        int x1 = x1_;
        int y0 = y0_;
        int y1 = y1_;
        int lastx = x0;
        int lasty = y0;

        int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = (dx > dy ? dx : -dy) / 2, e2;
        int guard = 0;

        for(;;)
        {
            if(mask == nullptr || (y0 >= 0 && x0 >= 0 && MorphMaskSet(mask, x0, y0)))
            {
                fb.SetPixel(x0, y0, color);
            }

            if((x0 != lastx) && (y0 != lasty) && (x0_ != x1_) && (y0_ != y1_))
            {
                int fix = 0;
                if(x0 > lastx) fix += 1;
                if(y0 > lasty) fix += 2;
                if(direction)  fix += 4;
                switch(fix)
                {
                    case 2:
                    case 4:
                        if(x0 < bufWi - 2)
                        {
                            if(mask == nullptr || MorphMaskSet(mask, x0 + 1, y0)) fb.SetPixel(x0 + 1, y0, color);
                        }
                        break;
                    case 3:
                    case 5:
                        if(x0 > 0)
                        {
                            if(mask == nullptr || MorphMaskSet(mask, x0 - 1, y0)) fb.SetPixel(x0 - 1, y0, color);
                        }
                        break;
                    case 0:
                    case 1:
                        if(y0 < bufHt - 2)
                        {
                            if(mask == nullptr || MorphMaskSet(mask, x0, y0 + 1)) fb.SetPixel(x0, y0 + 1, color);
                        }
                        break;
                    case 6:
                    case 7:
                        if(y0 > 0)
                        {
                            if(mask == nullptr || MorphMaskSet(mask, x0, y0 - 1)) fb.SetPixel(x0, y0 - 1, color);
                        }
                        break;
                    default:
                        break;
                }
            }
            lastx = x0;
            lasty = y0;
            if(x0 == x1 && y0 == y1) break;
            if(++guard > 1000000) break;
            e2 = err;
            if(e2 > -dx) { err -= dy; x0 += sx; }
            if(e2 < dy)  { err += dx; y0 += sy; }
        }
    }
};

SEQ_REGISTER_EFFECT(FxMorph, "Morph", "Morph", "Pixel Lighting", 190, 120, 255,
                    "Applies a Morph effect to pixel elements: wiped, filled or outlined polygons, lines and ellipses, repeated as a pattern, free form, or morphing over time.")

}
