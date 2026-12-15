/*---------------------------------------------------------*\
| FxShapes.cpp                                              |
|                                                           |
|   Port of Vixen 3's Shapes pixel effect (Shapes.cs,       |
|   ShapesData.cs, ShapeType.cs, ShapeMode.cs,              |
|   GeometricShapes.cs and the embedded SVGShapes/*.xml).   |
|                                                           |
|   Vixen draws each shape as an Svg.NET document into a    |
|   GDI+ bitmap. Here a small SVG reader (QXmlStreamReader  |
|   + QPainterPath) reproduces the subset Svg.NET renders   |
|   for these shapes and for user SVG files, and the        |
|   document/viewBox/transform maths of Svg.NET is mirrored |
|   so shapes land at the same size and position.           |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <QByteArray>
#include <QColor>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QTransform>
#include <QXmlStreamReader>

#include "FxShapesSvgData.h"

namespace Seq
{

namespace
{

/*---------------------------------------------------------*\
| Enums (ShapeMode.cs, ShapeType.cs)                        |
\*---------------------------------------------------------*/
enum ShpMode    { ShpModeNone = 0, ShpModeCreateMarks = 1, ShpModeRemoveMarks = 2 };
enum ShpList    { ShpListGeometric = 0, ShpListChristmas = 1, ShpListHalloween = 2, ShpListFile = 3 };
enum ShpMove    { ShpMoveNone = 0, ShpMoveBounce = 1, ShpMoveWrap = 2 };
enum ShpFade    { ShpFadeNone = 0, ShpFadeIn = 1, ShpFadeOut = 2, ShpFadeRandom = 3 };
enum ShpSize    { ShpSizeIn = 0, ShpSizeOut = 1, ShpSizeRandom = 2 };

enum ShpGeo
{
    GeoRandom = 0, GeoArrow, GeoCircle, GeoCross, GeoEllipse, GeoPolygon, GeoRectangle, GeoSquare,
    GeoStar, GeoConcaveStar, GeoNonIntersectingStar, GeoNorthStar, GeoTriangle, GeoHeart
};

/* Enum member names (what Vixen's ToString() gives) */
const std::vector<std::string>& GeoIds()
{
    static const std::vector<std::string> n = {
        "Random", "Arrow", "Circle", "Cross", "Ellipse", "Polygon", "Rectangle", "Square",
        "Star", "ConcaveStar", "NonIntersectingStar", "NorthStar", "Triangle", "Heart"};
    return n;
}

const std::vector<std::string>& GeoNames()
{
    static const std::vector<std::string> n = {
        "Random", "Arrow", "Circle", "Cross", "Ellipse", "Polygon", "Rectangle", "Square",
        "Star", "Star-Concave", "Star-NonIntersecting", "Star-North", "Triangle", "Heart"};
    return n;
}

const std::vector<std::string>& XmasIds()
{
    static const std::vector<std::string> n = {
        "Random", "Balloon", "Balloon2", "Bauble", "Bauble2", "Bow", "CandyCane", "GingerBreadMan",
        "GingerBreadMan2", "Mistletoe", "Present", "SantasHat", "Sleigh", "SnowFlake", "SnowFlake2",
        "SnowMan", "SnowMan2", "Star", "Stocking", "Tree", "Tree2", "Reindeer", "Wreath"};
    return n;
}

const std::vector<std::string>& XmasNames()
{
    static const std::vector<std::string> n = {
        "Random", "Balloon", "Balloon2", "Bauble", "Bauble2", "Bow", "Candy Cane", "Gingerbread Man",
        "Gingerbread Man2", "Mistletoe", "Present", "Santa's Hat", "Sleigh", "SnowFlake", "SnowFlake2",
        "SnowMan", "SnowMan2", "Star", "Stocking", "Tree", "Tree2", "Reindeer", "Wreath"};
    return n;
}

const std::vector<std::string>& HallowIds()
{
    static const std::vector<std::string> n = {
        "Random", "Coffin", "Cross", "Cross2", "Ghost", "Ghost2", "Hand", "Knife", "Skull",
        "HauntedHouse", "Pumpkin", "SkullandBone", "SkullandBone1", "Spider", "Tombstone",
        "Tombstone2", "Web"};
    return n;
}

const std::vector<std::string>& HallowNames()
{
    static const std::vector<std::string> n = {
        "Random", "Coffin", "Cross", "Cross2", "Ghost", "Ghost2", "Hand", "Knife", "Skull",
        "Haunted House", "Pumpkin", "Skull & Bone", "Skull & Bone1", "Spider", "Tombstone",
        "Tombstone2", "Web"};
    return n;
}

constexpr int XmasSnowFlake  = 13;
constexpr int XmasSnowFlake2 = 14;
constexpr int HallowWeb      = 16;

/*---------------------------------------------------------*\
| Minimal SVG document model                                |
\*---------------------------------------------------------*/
struct SvgPaint
{
    enum Kind { NotSet, None, Colour };
    Kind    kind = NotSet;
    QColor  colour = QColor(0, 0, 0);

    static SvgPaint Of(const QColor& c) { SvgPaint p; p.kind = Colour; p.colour = c; return p; }
};

struct SvgItem
{
    std::string         id;
    QPainterPath        path;               /* in document user units */
    double              xfScale       = 1;  /* element/group transform scale, for widths */
    SvgPaint            fill;
    SvgPaint            stroke;
    bool                hasStrokeWidth = false;
    double              strokeWidth   = 1;
    double              fillOpacity   = 1;
    double              strokeOpacity = 1;
    bool                hasJoin       = false;
    Qt::PenJoinStyle    join          = Qt::MiterJoin;
    Qt::PenCapStyle     cap           = Qt::FlatCap;
    double              miterLimit    = 4;
    bool                hasDash       = false;
    std::vector<double> dash;
};

struct SvgDoc
{
    float               vbX = 0, vbY = 0, vbW = 0, vbH = 0;
    float               width  = 100;       /* width/height attribute values */
    float               height = 100;
    std::vector<SvgItem> items;

    /* document (root) level presentation, inherited by items */
    SvgPaint            fill;
    SvgPaint            stroke;
    bool                hasStrokeWidth = false;
    double              strokeWidth    = 1;
    std::vector<double> dash;
    bool                roundJoin      = false;
};

/*---------------------------------------------------------*\
| Number / list parsing                                     |
\*---------------------------------------------------------*/
bool IsWs(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

class NumReader
{
public:
    explicit NumReader(const std::string& s) : str(s) {}

    void SkipWsComma()
    {
        while(i < str.size() && (IsWs(str[i]) || str[i] == ',')) i++;
    }
    void SkipWs()
    {
        while(i < str.size() && IsWs(str[i])) i++;
    }
    bool AtEnd() { SkipWs(); return i >= str.size(); }
    char Peek() { SkipWs(); return i < str.size() ? str[i] : '\0'; }
    char Take() { SkipWs(); return i < str.size() ? str[i++] : '\0'; }

    bool PeekIsNumber()
    {
        SkipWsComma();
        if(i >= str.size()) return false;
        char c = str[i];
        return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
    }

    bool Number(double& out)
    {
        SkipWsComma();
        size_t start = i;
        if(i < str.size() && (str[i] == '+' || str[i] == '-')) i++;
        bool digits = false;
        while(i < str.size() && str[i] >= '0' && str[i] <= '9') { i++; digits = true; }
        if(i < str.size() && str[i] == '.')
        {
            i++;
            while(i < str.size() && str[i] >= '0' && str[i] <= '9') { i++; digits = true; }
        }
        if(!digits) { i = start; return false; }
        if(i < str.size() && (str[i] == 'e' || str[i] == 'E'))
        {
            size_t save = i;
            i++;
            if(i < str.size() && (str[i] == '+' || str[i] == '-')) i++;
            bool ed = false;
            while(i < str.size() && str[i] >= '0' && str[i] <= '9') { i++; ed = true; }
            if(!ed) i = save;
        }
        const char* b = str.data() + start;
        if(*b == '+') b++;
        double v = 0;
        auto res = std::from_chars(b, str.data() + i, v);
        if(res.ec != std::errc()) { i = start; return false; }
        out = v;
        return true;
    }

    /* arc flags may be written without separators ("a1 1 0 01 5 5") */
    bool Flag(double& out)
    {
        SkipWsComma();
        if(i < str.size() && (str[i] == '0' || str[i] == '1'))
        {
            out = str[i] == '1' ? 1 : 0;
            i++;
            return true;
        }
        return false;
    }

    size_t      i = 0;
    const std::string& str;
};

std::vector<double> ParseNumberList(const std::string& s)
{
    std::vector<double> v;
    NumReader r(s);
    double d;
    while(r.Number(d)) v.push_back(d);
    return v;
}

double ParseLength(const std::string& s, double def)
{
    NumReader r(s);
    double d;
    return r.Number(d) ? d : def;
}

std::string Trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while(a < b && IsWs(s[a])) a++;
    while(b > a && IsWs(s[b - 1])) b--;
    return s.substr(a, b - a);
}

std::string Lower(std::string s)
{
    for(char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

/*---------------------------------------------------------*\
| Paint / colour parsing                                    |
\*---------------------------------------------------------*/
bool ParsePaint(const std::string& raw, SvgPaint& out)
{
    std::string v = Lower(Trim(raw));
    if(v.empty() || v == "inherit") return false;
    if(v == "none")         { out.kind = SvgPaint::None; return true; }
    if(v == "currentcolor") { out = SvgPaint::Of(QColor(0, 0, 0)); return true; }
    if(v.rfind("url(", 0) == 0)
    {
        /* Gradients/patterns are not supported: use a fallback colour if given */
        size_t close = v.find(')');
        if(close != std::string::npos && close + 1 < v.size())
        {
            return ParsePaint(v.substr(close + 1), out);
        }
        out.kind = SvgPaint::None;
        return true;
    }
    if(v.rfind("rgb", 0) == 0)
    {
        size_t open = v.find('(');
        if(open == std::string::npos) return false;
        std::string inner = v.substr(open + 1);
        int ch[4] = {0, 0, 0, 255};
        NumReader r(inner);
        for(int k = 0; k < 4; k++)
        {
            double d;
            if(!r.Number(d)) break;
            bool pct = r.i < inner.size() && inner[r.i] == '%';
            if(pct) r.i++;
            if(k == 3) ch[k] = (int)std::lround((pct ? d / 100.0 : d) * 255.0);
            else       ch[k] = (int)std::lround(pct ? d * 2.55 : d);
        }
        out = SvgPaint::Of(QColor(std::clamp(ch[0], 0, 255), std::clamp(ch[1], 0, 255),
                                  std::clamp(ch[2], 0, 255), std::clamp(ch[3], 0, 255)));
        return true;
    }
    QColor c = QColor::fromString(QString::fromStdString(v));
    if(!c.isValid()) return false;
    out = SvgPaint::Of(c);
    return true;
}

/*---------------------------------------------------------*\
| Transform list ("matrix(..) translate(..) ...")           |
\*---------------------------------------------------------*/
QTransform ParseTransform(const std::string& s)
{
    QTransform m;
    size_t p = 0;
    while(p < s.size())
    {
        size_t open = s.find('(', p);
        if(open == std::string::npos) break;
        size_t close = s.find(')', open);
        if(close == std::string::npos) break;
        std::string name = Lower(Trim(s.substr(p, open - p)));
        while(!name.empty() && (name[0] == ',' || IsWs(name[0]))) name.erase(0, 1);
        std::vector<double> a = ParseNumberList(s.substr(open + 1, close - open - 1));
        QTransform t;
        if(name == "matrix" && a.size() >= 6)
        {
            t = QTransform(a[0], a[1], a[2], a[3], a[4], a[5]);
        }
        else if(name == "translate" && !a.empty())
        {
            t = QTransform::fromTranslate(a[0], a.size() > 1 ? a[1] : 0);
        }
        else if(name == "scale" && !a.empty())
        {
            t = QTransform::fromScale(a[0], a.size() > 1 ? a[1] : a[0]);
        }
        else if(name == "rotate" && !a.empty())
        {
            double cx = a.size() > 2 ? a[1] : 0;
            double cy = a.size() > 2 ? a[2] : 0;
            t.translate(cx, cy);
            t.rotate(a[0]);
            t.translate(-cx, -cy);
        }
        else if(name == "skewx" && !a.empty())
        {
            t = QTransform(1, 0, std::tan(DegToRad(a[0])), 1, 0, 0);
        }
        else if(name == "skewy" && !a.empty())
        {
            t = QTransform(1, std::tan(DegToRad(a[0])), 0, 1, 0, 0);
        }
        /* SVG "A B" means A(B(p)); Qt composes left-to-right */
        m = t * m;
        p = close + 1;
    }
    return m;
}

/*---------------------------------------------------------*\
| Path data ("d")                                           |
\*---------------------------------------------------------*/
double VecAngle(double ux, double uy, double vx, double vy)
{
    return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
}

void ArcTo(QPainterPath& path, double x0, double y0, double rx, double ry, double phiDeg,
           bool largeArc, bool sweep, double x, double y)
{
    if(x0 == x && y0 == y) return;
    rx = std::fabs(rx);
    ry = std::fabs(ry);
    if(rx == 0 || ry == 0)
    {
        path.lineTo(x, y);
        return;
    }
    double phi  = DegToRad(phiDeg);
    double cphi = std::cos(phi), sphi = std::sin(phi);
    double dx2  = (x0 - x) / 2, dy2 = (y0 - y) / 2;
    double x1p  =  cphi * dx2 + sphi * dy2;
    double y1p  = -sphi * dx2 + cphi * dy2;

    double lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if(lambda > 1)
    {
        double sl = std::sqrt(lambda);
        rx *= sl;
        ry *= sl;
    }
    double num  = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
    double den  = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
    double coef = den == 0 ? 0 : std::sqrt(std::max(0.0, num / den));
    if(largeArc == sweep) coef = -coef;
    double cxp = coef *  rx * y1p / ry;
    double cyp = coef * -ry * x1p / rx;
    double cx  = cphi * cxp - sphi * cyp + (x0 + x) / 2;
    double cy  = sphi * cxp + cphi * cyp + (y0 + y) / 2;

    double ux = (x1p - cxp) / rx,  uy = (y1p - cyp) / ry;
    double vx = (-x1p - cxp) / rx, vy = (-y1p - cyp) / ry;
    double theta1 = VecAngle(1, 0, ux, uy);
    double dtheta = VecAngle(ux, uy, vx, vy);
    if(!sweep && dtheta > 0) dtheta -= PI2;
    if(sweep && dtheta < 0)  dtheta += PI2;

    int    n     = std::max(1, (int)std::ceil(std::fabs(dtheta) / (PI / 2) - 1e-9));
    double delta = dtheta / n;
    double t     = 4.0 / 3.0 * std::tan(delta / 4);
    auto map = [&](double ex, double ey) {
        ex *= rx;
        ey *= ry;
        return QPointF(cphi * ex - sphi * ey + cx, sphi * ex + cphi * ey + cy);
    };
    double a1 = theta1;
    for(int k = 0; k < n; k++)
    {
        double a2 = a1 + delta;
        double c1 = std::cos(a1), s1 = std::sin(a1), c2 = std::cos(a2), s2 = std::sin(a2);
        QPointF p1 = map(c1 - t * s1, s1 + t * c1);
        QPointF p2 = map(c2 + t * s2, s2 - t * c2);
        QPointF p3 = (k == n - 1) ? QPointF(x, y) : map(c2, s2);
        path.cubicTo(p1, p2, p3);
        a1 = a2;
    }
}

QPainterPath ParsePathData(const std::string& d)
{
    QPainterPath path;
    NumReader r(d);
    double cx = 0, cy = 0;          /* current point        */
    double sx = 0, sy = 0;          /* subpath start        */
    double lcx = 0, lcy = 0;        /* last control point   */
    char   prev = 0;
    char   cmd  = 0;

    while(!r.AtEnd())
    {
        char c = r.Peek();
        if(std::isalpha((unsigned char)c))
        {
            cmd = r.Take();
        }
        else if(!cmd)
        {
            break;
        }
        bool rel = std::islower((unsigned char)cmd) != 0;
        char up  = (char)std::toupper((unsigned char)cmd);
        double ox = rel ? cx : 0, oy = rel ? cy : 0;

        switch(up)
        {
        case 'Z':
            path.closeSubpath();
            cx = sx; cy = sy;
            prev = 'Z';
            cmd = 0;
            continue;
        case 'M':
        {
            double x, y;
            if(!r.Number(x) || !r.Number(y)) return path;
            cx = ox + x; cy = oy + y;
            sx = cx; sy = cy;
            path.moveTo(cx, cy);
            prev = 'M';
            cmd = rel ? 'l' : 'L';      /* further pairs are line-tos */
            continue;
        }
        case 'L':
        {
            double x, y;
            if(!r.Number(x) || !r.Number(y)) return path;
            cx = ox + x; cy = oy + y;
            path.lineTo(cx, cy);
            break;
        }
        case 'H':
        {
            double x;
            if(!r.Number(x)) return path;
            cx = ox + x;
            path.lineTo(cx, cy);
            break;
        }
        case 'V':
        {
            double y;
            if(!r.Number(y)) return path;
            cy = (rel ? cy : 0) + y;
            path.lineTo(cx, cy);
            break;
        }
        case 'C':
        {
            double x1, y1, x2, y2, x, y;
            if(!r.Number(x1) || !r.Number(y1) || !r.Number(x2) || !r.Number(y2) || !r.Number(x) || !r.Number(y)) return path;
            path.cubicTo(ox + x1, oy + y1, ox + x2, oy + y2, ox + x, oy + y);
            lcx = ox + x2; lcy = oy + y2;
            cx = ox + x; cy = oy + y;
            prev = 'C';
            continue;
        }
        case 'S':
        {
            double x2, y2, x, y;
            if(!r.Number(x2) || !r.Number(y2) || !r.Number(x) || !r.Number(y)) return path;
            double x1 = cx, y1 = cy;
            if(prev == 'C') { x1 = 2 * cx - lcx; y1 = 2 * cy - lcy; }
            path.cubicTo(x1, y1, ox + x2, oy + y2, ox + x, oy + y);
            lcx = ox + x2; lcy = oy + y2;
            cx = ox + x; cy = oy + y;
            prev = 'C';
            continue;
        }
        case 'Q':
        {
            double x1, y1, x, y;
            if(!r.Number(x1) || !r.Number(y1) || !r.Number(x) || !r.Number(y)) return path;
            path.quadTo(ox + x1, oy + y1, ox + x, oy + y);
            lcx = ox + x1; lcy = oy + y1;
            cx = ox + x; cy = oy + y;
            prev = 'Q';
            continue;
        }
        case 'T':
        {
            double x, y;
            if(!r.Number(x) || !r.Number(y)) return path;
            double x1 = cx, y1 = cy;
            if(prev == 'Q') { x1 = 2 * cx - lcx; y1 = 2 * cy - lcy; }
            path.quadTo(x1, y1, ox + x, oy + y);
            lcx = x1; lcy = y1;
            cx = ox + x; cy = oy + y;
            prev = 'Q';
            continue;
        }
        case 'A':
        {
            double arx, ary, rot, fa, fs, x, y;
            if(!r.Number(arx) || !r.Number(ary) || !r.Number(rot) || !r.Flag(fa) || !r.Flag(fs) ||
               !r.Number(x) || !r.Number(y)) return path;
            ArcTo(path, cx, cy, arx, ary, rot, fa != 0, fs != 0, ox + x, oy + y);
            cx = ox + x; cy = oy + y;
            break;
        }
        default:
            return path;
        }
        prev = up;
    }
    return path;
}

/*---------------------------------------------------------*\
| Style state while walking the XML tree                    |
\*---------------------------------------------------------*/
struct StyleState
{
    SvgPaint            fill;
    SvgPaint            stroke;
    bool                hasStrokeWidth = false;
    double              strokeWidth    = 1;
    double              fillOpacity    = 1;
    double              strokeOpacity  = 1;
    bool                hasJoin        = false;
    Qt::PenJoinStyle    join           = Qt::MiterJoin;
    Qt::PenCapStyle     cap            = Qt::FlatCap;
    double              miterLimit     = 4;
    Qt::FillRule        rule           = Qt::WindingFill;
    bool                hasDash        = false;
    std::vector<double> dash;
    bool                hidden         = false;
    QTransform          xf;
};

void ApplyProp(StyleState& st, const std::string& keyRaw, const std::string& valRaw)
{
    std::string key = Lower(Trim(keyRaw));
    std::string val = Trim(valRaw);
    std::string lv  = Lower(val);
    if(key == "fill")                   ParsePaint(val, st.fill);
    else if(key == "stroke")            ParsePaint(val, st.stroke);
    else if(key == "stroke-width")      { st.hasStrokeWidth = true; st.strokeWidth = ParseLength(val, 1); }
    else if(key == "fill-opacity")      st.fillOpacity = std::clamp(ParseLength(val, 1), 0.0, 1.0);
    else if(key == "stroke-opacity")    st.strokeOpacity = std::clamp(ParseLength(val, 1), 0.0, 1.0);
    else if(key == "opacity")
    {
        double o = std::clamp(ParseLength(val, 1), 0.0, 1.0);
        st.fillOpacity   *= o;
        st.strokeOpacity *= o;
    }
    else if(key == "fill-rule")         st.rule = lv == "evenodd" ? Qt::OddEvenFill : Qt::WindingFill;
    else if(key == "stroke-linejoin")
    {
        st.hasJoin = true;
        st.join = lv == "round" ? Qt::RoundJoin : (lv == "bevel" ? Qt::BevelJoin : Qt::MiterJoin);
    }
    else if(key == "stroke-linecap")
    {
        st.cap = lv == "round" ? Qt::RoundCap : (lv == "square" ? Qt::SquareCap : Qt::FlatCap);
    }
    else if(key == "stroke-miterlimit") st.miterLimit = ParseLength(val, 4);
    else if(key == "stroke-dasharray")
    {
        st.hasDash = true;
        st.dash = lv == "none" ? std::vector<double>() : ParseNumberList(val);
    }
    else if(key == "display")           { if(lv == "none") st.hidden = true; }
    else if(key == "visibility")        { if(lv == "hidden" || lv == "collapse") st.hidden = true; }
}

void ApplyStyle(StyleState& st, const QXmlStreamAttributes& attrs)
{
    static const char* presentation[] = {
        "fill", "stroke", "stroke-width", "fill-opacity", "stroke-opacity", "opacity", "fill-rule",
        "stroke-linejoin", "stroke-linecap", "stroke-miterlimit", "stroke-dasharray", "display", "visibility"};
    for(const char* name : presentation)
    {
        QString key = QString::fromLatin1(name);
        if(attrs.hasAttribute(key)) ApplyProp(st, name, attrs.value(key).toString().toStdString());
    }
    if(attrs.hasAttribute(QStringLiteral("style")))
    {
        std::string style = attrs.value(QStringLiteral("style")).toString().toStdString();
        size_t p = 0;
        while(p < style.size())
        {
            size_t semi = style.find(';', p);
            if(semi == std::string::npos) semi = style.size();
            std::string decl = style.substr(p, semi - p);
            size_t colon = decl.find(':');
            if(colon != std::string::npos) ApplyProp(st, decl.substr(0, colon), decl.substr(colon + 1));
            p = semi + 1;
        }
    }
}

double Attr(const QXmlStreamAttributes& a, const char* name, double def = 0)
{
    QString key = QString::fromLatin1(name);
    if(!a.hasAttribute(key)) return def;
    return ParseLength(a.value(key).toString().toStdString(), def);
}

bool BuildElementPath(const QString& tag, const QXmlStreamAttributes& a, QPainterPath& path)
{
    if(tag == u"path")
    {
        path = ParsePathData(a.value(QStringLiteral("d")).toString().toStdString());
        return true;
    }
    if(tag == u"rect")
    {
        double x = Attr(a, "x"), y = Attr(a, "y"), w = Attr(a, "width"), h = Attr(a, "height");
        if(w <= 0 || h <= 0) return false;
        bool hasRx = a.hasAttribute(QStringLiteral("rx")), hasRy = a.hasAttribute(QStringLiteral("ry"));
        double rx = Attr(a, "rx"), ry = Attr(a, "ry");
        if(hasRx && !hasRy) ry = rx;
        if(hasRy && !hasRx) rx = ry;
        rx = std::min(std::fabs(rx), w / 2);
        ry = std::min(std::fabs(ry), h / 2);
        if(rx > 0 && ry > 0) path.addRoundedRect(QRectF(x, y, w, h), rx, ry);
        else                 path.addRect(QRectF(x, y, w, h));
        return true;
    }
    if(tag == u"circle")
    {
        double r = Attr(a, "r");
        if(r <= 0) return false;
        path.addEllipse(QPointF(Attr(a, "cx"), Attr(a, "cy")), r, r);
        return true;
    }
    if(tag == u"ellipse")
    {
        double rx = Attr(a, "rx"), ry = Attr(a, "ry");
        if(rx <= 0 || ry <= 0) return false;
        path.addEllipse(QPointF(Attr(a, "cx"), Attr(a, "cy")), rx, ry);
        return true;
    }
    if(tag == u"line")
    {
        path.moveTo(Attr(a, "x1"), Attr(a, "y1"));
        path.lineTo(Attr(a, "x2"), Attr(a, "y2"));
        return true;
    }
    if(tag == u"polyline" || tag == u"polygon")
    {
        std::vector<double> v = ParseNumberList(a.value(QStringLiteral("points")).toString().toStdString());
        if(v.size() < 4) return false;
        path.moveTo(v[0], v[1]);
        for(size_t k = 2; k + 1 < v.size(); k += 2) path.lineTo(v[k], v[k + 1]);
        if(tag == u"polygon") path.closeSubpath();
        return true;
    }
    return false;
}

double TransformScale(const QTransform& t)
{
    return std::sqrt(std::fabs(t.m11() * t.m22() - t.m12() * t.m21()));
}

/*---------------------------------------------------------*\
| SvgDocument.Open equivalent                               |
\*---------------------------------------------------------*/
bool ParseSvg(const QByteArray& data, SvgDoc& doc)
{
    QXmlStreamReader xr(data);
    std::vector<StyleState> stack;
    int  skipDepth = 0;
    bool gotRoot   = false;

    while(!xr.atEnd())
    {
        QXmlStreamReader::TokenType tt = xr.readNext();
        if(tt == QXmlStreamReader::StartElement)
        {
            if(skipDepth > 0) { skipDepth++; continue; }
            QString tag = xr.name().toString();
            QXmlStreamAttributes attrs = xr.attributes();

            if(!gotRoot)
            {
                if(tag != u"svg") return false;
                gotRoot = true;
                if(attrs.hasAttribute(QStringLiteral("viewBox")))
                {
                    std::vector<double> vb = ParseNumberList(attrs.value(QStringLiteral("viewBox")).toString().toStdString());
                    if(vb.size() >= 4)
                    {
                        doc.vbX = (float)vb[0]; doc.vbY = (float)vb[1];
                        doc.vbW = (float)vb[2]; doc.vbH = (float)vb[3];
                    }
                }
                /* Svg.NET defaults width/height to 100% (value 100) */
                doc.width  = (float)Attr(attrs, "width", 100);
                doc.height = (float)Attr(attrs, "height", 100);

                /* Root presentation stays at document level so the */
                /* effect can override it like Vixen does.          */
                StyleState root;
                ApplyStyle(root, attrs);
                doc.fill           = root.fill;
                doc.stroke         = root.stroke;
                doc.hasStrokeWidth = root.hasStrokeWidth;
                doc.strokeWidth    = root.strokeWidth;
                if(root.hasDash) doc.dash = root.dash;
                if(root.hasJoin) doc.roundJoin = root.join == Qt::RoundJoin;

                StyleState child = root;
                child.fill = SvgPaint();
                child.stroke = SvgPaint();
                child.hasStrokeWidth = false;
                child.hasDash = false;
                child.dash.clear();
                child.hasJoin = false;
                child.xf = QTransform();
                stack.push_back(child);
                continue;
            }

            StyleState st = stack.back();
            st.hidden = false;
            ApplyStyle(st, attrs);
            if(attrs.hasAttribute(QStringLiteral("transform")))
            {
                st.xf = ParseTransform(attrs.value(QStringLiteral("transform")).toString().toStdString()) * stack.back().xf;
            }
            if(st.hidden) { skipDepth = 1; continue; }

            if(tag == u"g" || tag == u"svg" || tag == u"a" || tag == u"switch")
            {
                stack.push_back(st);
                continue;
            }

            QPainterPath path;
            if(BuildElementPath(tag, attrs, path))
            {
                SvgItem it;
                it.id             = attrs.value(QStringLiteral("id")).toString().toStdString();
                path.setFillRule(st.rule);
                it.path           = st.xf.isIdentity() ? path : st.xf.map(path);
                it.path.setFillRule(st.rule);
                it.xfScale        = TransformScale(st.xf);
                it.fill           = st.fill;
                it.stroke         = st.stroke;
                it.hasStrokeWidth = st.hasStrokeWidth;
                it.strokeWidth    = st.strokeWidth;
                it.fillOpacity    = st.fillOpacity;
                it.strokeOpacity  = st.strokeOpacity;
                it.hasJoin        = st.hasJoin;
                it.join           = st.join;
                it.cap            = st.cap;
                it.miterLimit     = st.miterLimit;
                it.hasDash        = st.hasDash;
                it.dash           = st.dash;
                doc.items.push_back(std::move(it));
                stack.push_back(st);
                continue;
            }

            /* defs, gradients, text, images, ... are not drawn */
            skipDepth = 1;
        }
        else if(tt == QXmlStreamReader::EndElement)
        {
            if(skipDepth > 0) { skipDepth--; continue; }
            if(!stack.empty()) stack.pop_back();
        }
    }
    return gotRoot;
}

/* Embedded shapes, parsed once (getXMLShape) */
const SvgDoc* EmbeddedShape(const std::string& name)
{
    static const std::map<std::string, SvgDoc> docs = [] {
        std::map<std::string, SvgDoc> m;
        for(const ShapesEmbeddedSvg& e : kShapesEmbeddedSvgs)
        {
            SvgDoc d;
            if(ParseSvg(QByteArray(e.xml), d)) m[e.name] = std::move(d);
        }
        return m;
    }();
    auto it = docs.find(name);
    return it == docs.end() ? nullptr : &it->second;
}

/*---------------------------------------------------------*\
| GeometricShapes.cs                                        |
\*---------------------------------------------------------*/
constexpr int GeoRadius = 100;  /* SvgDocument size is 200 */

struct PtF { float X; float Y; };

SvgItem PolygonItem(const std::vector<int>& pts)
{
    SvgItem it;
    if(pts.size() >= 2)
    {
        it.path.moveTo(pts[0], pts[1]);
        for(size_t k = 2; k + 1 < pts.size(); k += 2) it.path.lineTo(pts[k], pts[k + 1]);
        it.path.closeSubpath();
    }
    it.path.setFillRule(Qt::WindingFill);
    return it;
}

/* ConvertFloatSVGPoints: points are truncated to int */
SvgItem FloatPolygon(const std::vector<PtF>& pts)
{
    std::vector<int> v;
    for(const PtF& p : pts)
    {
        v.push_back((int)p.X);
        v.push_back((int)p.Y);
    }
    return PolygonItem(v);
}

SvgItem DoublePolygon(const std::vector<double>& pts)
{
    std::vector<int> v;
    for(double d : pts) v.push_back((int)d);
    return PolygonItem(v);
}

SvgItem CreateSvgCircle(int radius)
{
    SvgItem it;
    it.path.addEllipse(QPointF(GeoRadius, GeoRadius), radius, radius);
    it.path.setFillRule(Qt::WindingFill);
    return it;
}

SvgItem CreateSvgEllipse(int radius, float ratio)
{
    SvgItem it;
    it.path.addEllipse(QPointF(GeoRadius, GeoRadius), (double)radius, (double)(radius * ratio));
    it.path.setFillRule(Qt::WindingFill);
    return it;
}

SvgItem CreateSvgRectangle(int size, float ratio)
{
    int width  = size;
    int height = (int)(size * ratio);
    SvgItem it;
    if(width > 0 && height > 0) it.path.addRect(QRectF(GeoRadius - width, GeoRadius - height, width * 2, height * 2));
    it.path.setFillRule(Qt::WindingFill);
    return it;
}

PtF DegreesToXY(float degrees, float radius)
{
    double radians = degrees * PI / 180.0;
    PtF xy;
    xy.X = (float)std::cos(radians) * radius + GeoRadius;
    xy.Y = (float)std::sin(-radians) * radius + GeoRadius;
    return xy;
}

std::vector<PtF> CalculateVertices(int radius, int sides)
{
    std::vector<PtF> points;
    float step  = 360.0f / sides;
    float angle = 0;
    for(double i = 0; i < 360.0; i += step)
    {
        points.push_back(DegreesToXY(angle, (float)radius));
        angle += step;
    }
    return points;
}

std::vector<PtF> NonIntersectingStarPoints(int radius, int numPoints, int insideDistance, bool northStar)
{
    std::vector<PtF> pts((size_t)(2 * numPoints));
    double rad2   = radius * ((double)insideDistance / (radius * 2));
    double theta  = -PI / 2;
    double dtheta = PI / numPoints;
    int newRadius = radius;
    for(int i = 0; i < 2 * numPoints; i += 2)
    {
        if(northStar)
        {
            switch(i)
            {
            case 2: case 6: case 10: case 14: newRadius = (int)(radius * 0.5);  break;
            case 4: case 12:                  newRadius = (int)(radius * 0.75); break;
            default:                          newRadius = radius;               break;
            }
        }
        pts[i] = {(float)(GeoRadius + newRadius * std::cos(theta)), (float)(GeoRadius + newRadius * std::sin(theta))};
        theta += dtheta;
        pts[i + 1] = {(float)(GeoRadius + rad2 * std::cos(theta)), (float)(GeoRadius + rad2 * std::sin(theta))};
        theta += dtheta;
    }
    return pts;
}

PtF FindIntersection(PtF p1, PtF p2, PtF p3, PtF p4)
{
    float dx12 = p2.X - p1.X;
    float dy12 = p2.Y - p1.Y;
    float dx34 = p4.X - p3.X;
    float dy34 = p4.Y - p3.Y;
    float denominator = (dy12 * dx34 - dx12 * dy34);
    float t1 = ((p1.X - p3.X) * dy34 + (p3.Y - p1.Y) * dx34) / denominator;
    if(std::isinf(t1)) return {NAN, NAN};
    return {p1.X + dx12 * t1, p1.Y + dy12 * t1};
}

double CalculateConcaveRadius(int numPoints, int skip)
{
    if(numPoints < 5) return 0.33f;
    double dtheta  = 2 * PI / numPoints;
    double theta00 = -PI / 2;
    double theta01 = theta00 + dtheta * skip;
    double theta10 = theta00 + dtheta;
    double theta11 = theta10 - dtheta * skip;
    PtF pt00 = {(float)std::cos(theta00), (float)std::sin(theta00)};
    PtF pt01 = {(float)std::cos(theta01), (float)std::sin(theta01)};
    PtF pt10 = {(float)std::cos(theta10), (float)std::sin(theta10)};
    PtF pt11 = {(float)std::cos(theta11), (float)std::sin(theta11)};
    PtF in = FindIntersection(pt00, pt01, pt10, pt11);
    return std::sqrt(in.X * in.X + in.Y * in.Y);
}

std::vector<PtF> MakeStarPoints(int radius, int numPoints, int skip)
{
    double concaveRadius = CalculateConcaveRadius(numPoints, skip);
    std::vector<PtF> result((size_t)(2 * numPoints));
    double theta  = -PI / 2;
    double dtheta = PI / numPoints;
    for(int i = 0; i < numPoints; i++)
    {
        result[2 * i] = {(float)(GeoRadius + radius * std::cos(theta)), (float)(GeoRadius + radius * std::sin(theta))};
        theta += dtheta;
        result[2 * i + 1] = {(float)(GeoRadius + radius * std::cos(theta) * concaveRadius),
                             (float)(GeoRadius + radius * std::sin(theta) * concaveRadius)};
        theta += dtheta;
    }
    return result;
}

SvgItem CreateSvgCross(float ratio)
{
    std::vector<double> pts = {
        70, 130, 199 - 199 * ratio, 130, 199 - 199 * ratio, 70, 70, 70, 70, 1, 130, 1, 130, 70, 199 * ratio, 70,
        199 * ratio, 130, 130, 130, 130, 199, 70, 199, 70, 199, 70, 130};
    return DoublePolygon(pts);
}

SvgItem CreateSvgArrow()
{
    std::vector<double> pts = {1, 70, 110, 70, 110, 1, 199, 100, 110, 199, 110, 130, 1, 130, 1, 70};
    return DoublePolygon(pts);
}

/*---------------------------------------------------------*\
| Shapes.ShapesClass                                        |
\*---------------------------------------------------------*/
struct ShapeObj
{
    double      LocationX = 0;
    double      LocationY = 0;
    double      VelocityX = 0;
    double      VelocityY = 0;
    int         FirstFillColorIndex  = 0;
    int         SecondFillColorIndex = 0;
    int         StrokeColorIndex     = 0;
    double      Size = 0;
    float       Scale = 1;
    std::string Shape;
    int         RotateAngle = 0;
    int         RotateCW    = 0;
    SvgDoc      Svg;
    float       LocationRatio  = 0;
    float       LocationRatio1 = 0;
    float       Fade     = 0;
    std::string FadeType;
    float       FadeStep = 0;
    std::string SizeMode;

    /* Svg.NET document state set by the effect */
    bool        widthIsPercent = true;  /* Width/Height as percentage of the viewBox */
    float       docWidth  = 100;        /* percentage value, or user units           */
    float       docHeight = 100;
    bool        aspectNone = false;
    bool        hasTransforms = false;
    float       rotAngle = 0, rotCx = 0, rotCy = 0;
    float       scaleX = 1, scaleY = 1;
};

using ShapePtr = std::shared_ptr<ShapeObj>;

QColor ToQ(const Color& c) { return QColor(c.r, c.g, c.b, c.a); }

/* ColorTranslator.FromHtml(paint.ToString()) -> HSV, V *= fade */
SvgPaint FadePaint(const SvgPaint& p, float fade)
{
    Color c = Colors::Black;
    if(p.kind == SvgPaint::Colour) c = Color(255, (uint8_t)p.colour.red(), (uint8_t)p.colour.green(), (uint8_t)p.colour.blue());
    HSV hsv = HSV::FromRGB(c);
    hsv.V *= fade;
    Color o = hsv.ToRGB();
    return SvgPaint::Of(QColor(o.r, o.g, o.b));
}

Color GradColor(const std::vector<ColorGradient>& list, int index, double pos)
{
    if(index < 0 || index >= (int)list.size()) return Colors::White;
    return list[(size_t)index].GetColorAt(pos);
}

}

/*---------------------------------------------------------*\
| Shapes effect                                             |
\*---------------------------------------------------------*/
class FxShapes : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        auto sg = [](const PropertyBag& b) { return b.B("ScaleToGrid") && b.I("ShapeMode") == ShpModeNone; };
        auto geo = [](const PropertyBag& b, int g) {
            return b.I("ShapeList") == ShpListGeometric && b.I("GeometricShapesList") == g;
        };

        /*-------------------------------------------------*\
        | Configuration                                     |
        \*-------------------------------------------------*/
        const std::string cfg = "Configuration";
        s.Enum("ShapeMode", "Shape Source", cfg, ShpModeNone,
               {"None", "Create Shapes from Mark Collection", "Remove Shapes from Mark Collection"})
            .description = "Selects what source is used to determine Shapes.";

        PropDesc& mc = s.MarkCollection("MarkCollectionId", "Mark Collection", cfg);
        mc.description = "Mark collection whose marks create or remove shapes.";
        mc.visible = [](const PropertyBag& b) { return b.I("ShapeMode") != ShpModeNone; };

        s.Enum("ShapeList", "Type", cfg, ShpListGeometric, {"Geometric", "Christmas", "Halloween", "File"})
            .description = "Selects Shape category.";

        PropDesc& gl = s.Enum("GeometricShapesList", "Geometric Shapes", cfg, GeoSquare, GeoNames());
        gl.description = "Select from a list of Geometric shapes.";
        gl.visible = [](const PropertyBag& b) { return b.I("ShapeList") == ShpListGeometric; };

        PropDesc& cl = s.Enum("ChristmasShapesList", "Christmas Shapes", cfg, 15 /* SnowMan */, XmasNames());
        cl.description = "Select from a list of Christmas shapes.";
        cl.visible = [](const PropertyBag& b) { return b.I("ShapeList") == ShpListChristmas; };

        PropDesc& hl = s.Enum("HalloweenShapesList", "Halloween Shapes", cfg, 8 /* Skull */, HallowNames());
        hl.description = "Select from a list of Halloween shapes.";
        hl.visible = [](const PropertyBag& b) { return b.I("ShapeList") == ShpListHalloween; };

        PropDesc& fn = s.File("FileName", "File Name", cfg, "SVG files (*.svg);;All files (*.*)");
        fn.description = "The selected file name.";
        fn.visible = [](const PropertyBag& b) { return b.I("ShapeList") == ShpListFile; };

        PropDesc& st = s.Enum("ShapeType", "Movement", cfg, ShpMoveWrap, {"None", "Bounce", "Wrap"});
        st.description = "Controls variance of the motion over time.";
        st.visible = [sg](const PropertyBag& b) { return !sg(b); };

        PropDesc& ft = s.Enum("FadeType", "Fade Type", cfg, ShpFadeNone, {"None", "In", "Out", "Random"});
        ft.description = "Type of Fade applied to each Shape.";
        ft.visible = [sg](const PropertyBag& b) { return b.I("ShapeList") != ShpListFile && !sg(b); };

        PropDesc& sm = s.Enum("SizeMode", "Size Mode", cfg, ShpSizeOut, {"Shrink", "Grow", "Random"});
        sm.description = "Determines how the shapes size changes.";
        sm.visible = [sg](const PropertyBag& b) { return !sg(b) && b.B("RemoveShape"); };

        PropDesc& yo = s.CurveP("YOffsetCurve", "Vertical Offset", cfg, Curve({0.0, 100.0}, {50.0, 50.0}));
        yo.description = "Controls the center positioning of the effect in the vertical plane.";
        yo.visible = [sg](const PropertyBag& b) { return !sg(b) && b.I("ShapeType") == ShpMoveNone; };

        PropDesc& xo = s.CurveP("XOffsetCurve", "Horizontal Offset", cfg, Curve({0.0, 100.0}, {50.0, 50.0}));
        xo.description = "Controls the center positioning of the effect in the horizontal plane.";
        xo.visible = [sg](const PropertyBag& b) { return !sg(b) && b.I("ShapeType") == ShpMoveNone; };

        PropDesc& sz = s.CurveP("SizeCurve", "Size", cfg, Curve({0.0, 100.0}, {40.0, 40.0}));
        sz.description = "Size of the shape.";
        sz.visible = [sg](const PropertyBag& b) { return !sg(b) && !b.B("RemoveShape") && !b.B("RandomSize"); };

        PropDesc& cs = s.CurveP("CenterSizeCurve", "Size", cfg, Curve({0.0, 100.0}, {20.0, 20.0}));
        cs.description = "Randomly adjust the Shape size around the Size level by the amount of variation.";
        cs.visible = [sg](const PropertyBag& b) { return !sg(b) && (b.B("RemoveShape") || b.B("RandomSize")); };

        PropDesc& sv = s.CurveP("SizeVariationCurve", "Size Variation", cfg, Curve({0.0, 100.0}, {30.0, 30.0}));
        sv.description = "Randomly adjust the shape size around the size level by the amount of variation.";
        sv.visible = [sg](const PropertyBag& b) { return !sg(b) && (b.B("RemoveShape") || b.B("RandomSize")); };

        PropDesc& scc = s.CurveP("ShapeCountCurve", "Count", cfg, Curve({0.0, 100.0}, {6.0, 6.0}));
        scc.description = "Adjusts the number of shapes to be created.";
        scc.visible = [sg](const PropertyBag& b) { return !sg(b) && b.I("ShapeMode") != ShpModeRemoveMarks; };

        PropDesc& sc = s.Int("ShapeCount", "Count", cfg, 10, 1, 50);
        sc.description = "Adjusts the number of shapes to be created.";
        sc.visible = [](const PropertyBag& b) { return b.I("ShapeMode") == ShpModeRemoveMarks; };

        PropDesc& rs = s.Bool("RemoveShape", "Size Change", cfg, false);
        rs.description = "Enable increase/decrease of shape size based on size variation.";
        rs.visible = [sg](const PropertyBag& b) { return !sg(b); };

        PropDesc& stg = s.Bool("ScaleToGrid", "Scale To Grid", cfg, false);
        stg.description = "Automatically sets the scaling to match the grid size.";
        stg.visible = [](const PropertyBag& b) { return b.I("ShapeMode") == ShpModeNone; };

        PropDesc& ra = s.Bool("RandomAngle", "Random Angle", cfg, true);
        ra.description = "Randomly sets initial shape angle.";
        ra.visible = [sg](const PropertyBag& b) { return !sg(b); };

        PropDesc& rsz = s.Bool("RandomSize", "Random Size", cfg, true);
        rsz.description = "Randomly adjust the shape size.";
        rsz.visible = [sg](const PropertyBag& b) { return !sg(b) && !b.B("RemoveShape"); };

        PropDesc& fl = s.Bool("Fill", "Fill Color", cfg, false);
        fl.description = "Fills the shape with the fill color.";
        fl.visible = [](const PropertyBag& b) { return b.I("ShapeList") != ShpListFile; };

        /*-------------------------------------------------*\
        | Shape Settings                                    |
        \*-------------------------------------------------*/
        const std::string shp = "Shape Settings";
        PropDesc& ol = s.CurveP("ShapeOutLineCurve", "OutLine Dash Length", shp, Curve(Curve::Type::Flat100));
        ol.description = "Adjusts the outline dash length of the shape, used with the line spacing.";
        ol.visible = [](const PropertyBag& b) { return b.B("StrokeFill"); };

        PropDesc& os = s.CurveP("ShapeOutLineSpaceCurve", "OutLine Space Length", shp, Curve({0.0, 100.0}, {0.0, 0.0}));
        os.description = "Adjusts the outline space length between dashes of the shape, used with the dash length.";
        os.visible = [](const PropertyBag& b) { return b.B("StrokeFill"); };

        PropDesc& sis = s.Int("StarInsideSize", "Star Center Radius", shp, 50, 5, 200);
        sis.description = "Adjusts inside radius of Star.";
        sis.visible = [geo](const PropertyBag& b) { return geo(b, GeoNonIntersectingStar); };

        PropDesc& sp = s.Int("StarPoints", "Star Points", shp, 7, 3, 20);
        sp.description = "Adjusts the number of points on the star.";
        sp.visible = [geo](const PropertyBag& b) { return geo(b, GeoStar); };

        PropDesc& nsp = s.Int("NonIntersectingStarPoints", "Star Points", shp, 6, 3, 20);
        nsp.description = "Adjusts the number of points on the star.";
        nsp.visible = [geo](const PropertyBag& b) { return geo(b, GeoNonIntersectingStar); };

        PropDesc& ps = s.Int("PolygonSides", "Polygon Sides", shp, 6, 3, 15);
        ps.description = "Adjusts number of Polygon sides.";
        ps.visible = [geo](const PropertyBag& b) { return geo(b, GeoPolygon); };

        PropDesc& skp = s.Int("SkipPoints", "Star Skip Points", shp, 3, 2, 5);
        skp.description = "Adjusts the skip point for star.";
        skp.visible = [geo](const PropertyBag& b) { return geo(b, GeoStar); };

        PropDesc& ssr = s.Int("ShapeSizeRatio", "Size Ratio", shp, 50, 1, 100);
        ssr.description = "Adjust the Height to Width ratio.";
        ssr.visible = [sg, geo](const PropertyBag& b) {
            return !sg(b) && (geo(b, GeoRectangle) || geo(b, GeoEllipse));
        };

        PropDesc& csr = s.Int("CrossSizeRatio", "Cross Size Ratio", shp, 100, 50, 100);
        csr.description = "Adjusts the cross Height to Width ratio.";
        csr.visible = [sg, geo](const PropertyBag& b) { return !sg(b) && geo(b, GeoCross); };

        PropDesc& sw = s.Int("StrokeWidth", "Outline Thickness", shp, 1, 0, 20);
        sw.description = "Adjusts the thickness of the shape outline.";
        sw.visible = [](const PropertyBag& b) { return b.B("StrokeFill"); };

        PropDesc& rc = s.Bool("RoundedCorner", "Rounded Corners", shp, false);
        rc.description = "Add rounded corners to the Geometric shapes.";
        rc.visible = [](const PropertyBag& b) { return b.I("ShapeList") == ShpListGeometric; };

        /*-------------------------------------------------*\
        | Speed Settings                                    |
        \*-------------------------------------------------*/
        const std::string spd = "Speed Settings";
        PropDesc& csp = s.CurveP("CenterSpeedCurve", "Speed", spd, Curve({0.0, 100.0}, {20.0, 20.0}));
        csp.description = "Adjusts the speed of the shapes.";
        csp.visible = [sg](const PropertyBag& b) { return !sg(b) && b.I("ShapeType") != ShpMoveNone; };

        PropDesc& svc = s.CurveP("SpeedVariationCurve", "Speed Variation", spd, Curve({0.0, 100.0}, {5.0, 5.0}));
        svc.description = "Randomly adjust the Speed around the Speed level by the amount of variation.";
        svc.visible = [sg](const PropertyBag& b) { return !sg(b) && b.I("ShapeType") != ShpMoveNone; };

        PropDesc& css = s.CurveP("CenterSizeSpeedCurve", "Size Speed", spd, Curve({0.0, 100.0}, {20.0, 20.0}));
        css.description = "Adjusts the size speed of the shape.";
        css.visible = [sg](const PropertyBag& b) { return !sg(b) && (b.B("RemoveShape") || b.B("RandomSize")); };

        PropDesc& ssv = s.CurveP("SizeSpeedVariationCurve", "Size Speed Variation", spd, Curve({0.0, 100.0}, {5.0, 5.0}));
        ssv.description = "Randomly adjust the size speed around the size speed level by the amount of variation.";
        ssv.visible = [sg](const PropertyBag& b) { return !sg(b) && (b.B("RemoveShape") || b.B("RandomSize")); };

        PropDesc& cas = s.CurveP("CenterAngleSpeedCurve", "Angle Speed", spd, Curve({0.0, 100.0}, {20.0, 20.0}));
        cas.description = "Adjusts the angle speed of the shape.";
        cas.visible = [sg](const PropertyBag& b) { return !sg(b) && b.B("RandomAngle"); };

        PropDesc& asv = s.CurveP("AngleSpeedVariationCurve", "Angle Speed Variation", spd, Curve({0.0, 100.0}, {5.0, 5.0}));
        asv.description = "Randomly adjust the angle speed around the angle speed level by the amount of variation.";
        asv.visible = [sg](const PropertyBag& b) { return !sg(b) && b.B("RandomAngle"); };

        PropDesc& ang = s.CurveP("AngleCurve", "Angle", spd, Curve({0.0, 100.0}, {0.0, 100.0}));
        ang.description = "Controls the rotation angle.";
        ang.visible = [sg](const PropertyBag& b) { return !sg(b) && !b.B("RandomAngle"); };

        /*-------------------------------------------------*\
        | Color                                             |
        \*-------------------------------------------------*/
        PropDesc& sf = s.Bool("StrokeFill", "Outline Fill", "Color", true);
        sf.description = "Shows the shape outline.";
        sf.visible = [](const PropertyBag& b) { return b.I("ShapeList") == ShpListFile; };

        PropDesc& ffc = s.GradientList("FirstFillColors", "Fill Colors 1", "Color", {ColorGradient(Colors::Blue)});
        ffc.description = "Fills the shape.";
        ffc.visible = [](const PropertyBag& b) { return b.I("ShapeList") != ShpListFile && b.B("Fill"); };

        PropDesc& sfc = s.GradientList("SecondFillColors", "Fill Colors 2", "Color", {ColorGradient(Colors::Green)});
        sfc.description = "Fills the shape.";
        /* Vixen's expression, including its && / || precedence */
        sfc.visible = [](const PropertyBag& b) {
            int list = b.I("ShapeList");
            return (list != ShpListFile && b.B("Fill") && list != ShpListGeometric &&
                    (list == ShpListChristmas && b.I("ChristmasShapesList") != XmasSnowFlake &&
                     b.I("ChristmasShapesList") != XmasSnowFlake2)) ||
                   (list == ShpListHalloween && b.I("HalloweenShapesList") != HallowWeb);
        };

        PropDesc& oc = s.GradientList("OutlineColors", "Outline Colors", "Color", {ColorGradient(Colors::Red)});
        oc.description = "Adjusts the outline color.";
        oc.visible = [](const PropertyBag& b) { return b.B("StrokeFill"); };

        s.CurveP("LevelCurve", "Intensity", "Brightness", Curve(Curve::Type::Flat100)).description =
            "Controls the brightness of the effect.";
    }

protected:
    /*-----------------------------------------------------*\
    | Cached properties                                     |
    \*-----------------------------------------------------*/
    int     ShapeMode_ = 0;
    int     ShapeList_ = 0;
    int     GeoList_ = 0, XmasList_ = 0, HallowList_ = 0;
    int     ShapeType_ = 0;
    int     FadeType_ = 0;
    int     SizeMode_ = 0;
    int     ShapeCount_ = 10;
    bool    RemoveShape_ = false, ScaleToGrid_ = false, RandomAngle_ = true, RandomSize_ = true, Fill_ = false;
    bool    StrokeFill_ = true, RoundedCorner_ = false;
    int     StarInsideSize_ = 50, StarPoints_ = 7, NonIntersectingStarPoints_ = 6, PolygonSides_ = 6;
    int     SkipPoints_ = 3, ShapeSizeRatio_ = 50, CrossSizeRatio_ = 100, StrokeWidth_ = 1;
    Curve   YOffsetCurve_, XOffsetCurve_, SizeCurve_, CenterSizeCurve_, SizeVariationCurve_, ShapeCountCurve_;
    Curve   ShapeOutLineCurve_, ShapeOutLineSpaceCurve_;
    Curve   CenterSpeedCurve_, SpeedVariationCurve_, CenterSizeSpeedCurve_, SizeSpeedVariationCurve_;
    Curve   CenterAngleSpeedCurve_, AngleSpeedVariationCurve_, AngleCurve_, LevelCurve_;
    std::vector<ColorGradient> FirstFillColors_, SecondFillColors_, OutlineColors_;

    /*-----------------------------------------------------*\
    | Render state (Shapes.cs fields)                       |
    \*-----------------------------------------------------*/
    std::vector<ShapePtr> _shapes;
    std::vector<ShapePtr> _removeShapes;
    int     _shapesCount = 0;
    double  _intervalPosFactor = 0;
    double  _centerAngleSpeed = 0, _angleSpeedVariation = 0, _centerSizeSpeed = 0, _sizeSpeedVariation = 0;
    int     _minBuffer = 0, _maxBuffer = 0;
    double  _centerSpeed = 0, _speedVariation = 0, _minSpeed = 0, _maxSpeed = 0;
    int     _angle = 0;
    static constexpr int _svgViewBoxSize = 200;
    float   _scaleShapeWidth = 0, _scaleShapeHeight = 0;
    int     _totalFrames = 0;
    std::vector<int> _shapeFrame;
    bool    _fileOk = false;
    SvgDoc  _fileDoc;
    QImage  _bitmap;

    void SetupRender() override
    {
        ShapeMode_   = P->I("ShapeMode");
        ShapeList_   = P->I("ShapeList");
        GeoList_     = P->I("GeometricShapesList");
        XmasList_    = P->I("ChristmasShapesList");
        HallowList_  = P->I("HalloweenShapesList");
        ShapeType_   = P->I("ShapeType");
        FadeType_    = P->I("FadeType");
        SizeMode_    = P->I("SizeMode");
        ShapeCount_  = P->I("ShapeCount");
        RemoveShape_ = P->B("RemoveShape");
        /* Vixen forces ScaleToGrid off whenever a mark collection drives the shapes */
        ScaleToGrid_ = P->B("ScaleToGrid") && ShapeMode_ == ShpModeNone;
        RandomAngle_ = P->B("RandomAngle");
        RandomSize_  = P->B("RandomSize");
        Fill_        = P->B("Fill");
        StrokeFill_  = P->B("StrokeFill");
        RoundedCorner_ = P->B("RoundedCorner");
        StarInsideSize_ = P->I("StarInsideSize");
        StarPoints_     = P->I("StarPoints");
        NonIntersectingStarPoints_ = P->I("NonIntersectingStarPoints");
        PolygonSides_   = std::max(1, P->I("PolygonSides"));
        SkipPoints_     = P->I("SkipPoints");
        ShapeSizeRatio_ = P->I("ShapeSizeRatio");
        CrossSizeRatio_ = P->I("CrossSizeRatio");
        StrokeWidth_    = P->I("StrokeWidth");
        YOffsetCurve_   = P->Cv("YOffsetCurve");
        XOffsetCurve_   = P->Cv("XOffsetCurve");
        SizeCurve_      = P->Cv("SizeCurve");
        CenterSizeCurve_ = P->Cv("CenterSizeCurve");
        SizeVariationCurve_ = P->Cv("SizeVariationCurve");
        ShapeCountCurve_ = P->Cv("ShapeCountCurve");
        ShapeOutLineCurve_ = P->Cv("ShapeOutLineCurve");
        ShapeOutLineSpaceCurve_ = P->Cv("ShapeOutLineSpaceCurve");
        CenterSpeedCurve_ = P->Cv("CenterSpeedCurve");
        SpeedVariationCurve_ = P->Cv("SpeedVariationCurve");
        CenterSizeSpeedCurve_ = P->Cv("CenterSizeSpeedCurve");
        SizeSpeedVariationCurve_ = P->Cv("SizeSpeedVariationCurve");
        CenterAngleSpeedCurve_ = P->Cv("CenterAngleSpeedCurve");
        AngleSpeedVariationCurve_ = P->Cv("AngleSpeedVariationCurve");
        AngleCurve_     = P->Cv("AngleCurve");
        LevelCurve_     = P->Cv("LevelCurve");
        FirstFillColors_  = P->GL("FirstFillColors");
        SecondFillColors_ = P->GL("SecondFillColors");
        OutlineColors_    = P->GL("OutlineColors");

        _minBuffer = std::min(BufferHt, BufferWi);
        _maxBuffer = std::max(BufferHt, BufferWi);
        _shapes.clear();
        _removeShapes.clear();
        _shapeFrame.clear();
        _shapesCount = 0;
        _scaleShapeWidth = 0;
        _scaleShapeHeight = 0;
        _angle = 0;
        _intervalPosFactor = 0;
        _totalFrames = GetNumberFrames();

        _fileOk = false;
        _fileDoc = SvgDoc();
        if(ShapeList_ == ShpListFile)
        {
            QFile f(QString::fromStdString(P->S("FileName")));
            if(!P->S("FileName").empty() && f.open(QIODevice::ReadOnly))
            {
                _fileOk = ParseSvg(f.readAll(), _fileDoc);
            }
        }

        if(ShapeMode_ != ShpModeNone)
        {
            /* MarksInclusiveOfTime, with Vixen's first-collection fallback */
            const MarkCollection* mc = Ctx->FindMarks(P->S("MarkCollectionId"));
            if(!mc && !Ctx->marks.empty()) mc = &Ctx->marks.front();
            if(mc)
            {
                std::vector<Mark> marks = mc->marks;
                std::stable_sort(marks.begin(), marks.end(), [](const Mark& a, const Mark& b) { return a.startMs < b.startMs; });
                double start = Ctx->startMs, end = Ctx->startMs + TimeSpanMs;
                for(const Mark& m : marks)
                {
                    if(m.startMs + m.durationMs < start) continue;
                    if(m.startMs > end) break;
                    _shapeFrame.push_back((int)((m.startMs - start) / FrameTime));
                }
            }
        }

        _bitmap = QImage(BufferWi, BufferHt, QImage::Format_ARGB32);
    }

    void CleanUpRender() override
    {
        _shapes.clear();
        _removeShapes.clear();
        _shapeFrame.clear();
        _fileDoc = SvgDoc();
        _bitmap = QImage();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        int bufferHt = BufferHt;
        int bufferWi = BufferWi;
        _bitmap.fill(0);
        InitialRender(frame, bufferHt, bufferWi);
        double level = LevelCurve_.GetValue(GetEffectTimeIntervalPosition(frame) * 100) / 100;

        /* CalculatePixel: Locations are already mapped into buffer space by the framework */
        for(int x = 0; x < bufferWi; x++)
        {
            for(int y = 0; y < bufferHt; y++)
            {
                QRgb px = _bitmap.pixel(x, bufferHt - y - 1);
                Color color(255, (uint8_t)qRed(px), (uint8_t)qGreen(px), (uint8_t)qBlue(px));
                if(color.r != 0 || color.g != 0 || color.b != 0)
                {
                    if(level < 1)
                    {
                        HSV hsv = HSV::FromRGB(color);
                        hsv.V = hsv.V * level;
                        color = hsv.ToRGB();
                    }
                    frameBuffer.SetPixel(x, y, color);
                }
            }
        }
    }

private:
    /*-----------------------------------------------------*\
    | Curve helpers (Shapes.cs Calculate*)                  |
    \*-----------------------------------------------------*/
    int CalculateShapeCount(double f) const
    {
        int value = (int)ScaleCurveToValue(ShapeCountCurve_.GetValue(f), 50, 1);
        return value < 1 ? 1 : value;
    }
    double CalculateCenterAngleSpeed(double f) const   { return ScaleCurveToValue(CenterAngleSpeedCurve_.GetValue(f), 45, 0); }
    double CalculateAngleSpeedVariation(double f) const { return ScaleCurveToValue(AngleSpeedVariationCurve_.GetValue(f), 45, 0); }
    double CalculateCenterSizeSpeed(double f) const    { return ScaleCurveToValue(CenterSizeSpeedCurve_.GetValue(f), 16, 10); }
    double CalculateSizeSpeedVariation(double f) const { return ScaleCurveToValue(SizeSpeedVariationCurve_.GetValue(f), 4, 0); }
    double CalculateCenterSpeed(double f) const
    {
        return ScaleCurveToValue(CenterSpeedCurve_.GetValue(f), (double)_maxBuffer / 10, 0) * FrameTime / 50.0;
    }
    double CalculateSpeedVariation(double f) const
    {
        return ScaleCurveToValue(SpeedVariationCurve_.GetValue(f), (double)_maxBuffer / 10, 0) * FrameTime / 50.0;
    }
    int SizeRangeMax(float locationRatio1) const { return (int)(_minBuffer * 2 / locationRatio1); }
    int CalculateSize(double f, float lr1) const
    {
        int value = (int)ScaleCurveToValue(SizeCurve_.GetValue(f), SizeRangeMax(lr1), 1);
        return value < 1 ? 1 : value;
    }
    int CalculateSizeVariation(double f, float lr1) const
    {
        int value = (int)ScaleCurveToValue(SizeVariationCurve_.GetValue(f), SizeRangeMax(lr1), 1);
        return value < 1 ? 1 : value;
    }
    int CalculateCenterSize(double f, float lr1) const
    {
        int value = (int)ScaleCurveToValue(CenterSizeCurve_.GetValue(f), SizeRangeMax(lr1), 4);
        return value < 1 ? 1 : value;
    }
    int CalculateXOffset(double f, int width) const  { return (int)ScaleCurveToValue(XOffsetCurve_.GetValue(f), width, -width); }
    int CalculateYOffset(double f, int height) const { return (int)ScaleCurveToValue(YOffsetCurve_.GetValue(f), -height, height); }
    int CalculateAngle(double f) const               { return (int)ScaleCurveToValue(AngleCurve_.GetValue(f), 360, 0); }
    int CalculateShapeOutLine(double f) const        { return (int)ScaleCurveToValue(ShapeOutLineCurve_.GetValue(f), 100, 0); }
    int CalculateShapeOutLineSpace(double f) const   { return (int)ScaleCurveToValue(ShapeOutLineSpaceCurve_.GetValue(f), 100, 0); }

    int RandI(int mn, int mx) { return Rand.Next(mn, mx); }
    double RandD() { return Rand.NextDouble(); }

    /*-----------------------------------------------------*\
    | InitialRender                                         |
    \*-----------------------------------------------------*/
    void InitialRender(int frame, int bufferHt, int bufferWi)
    {
        _intervalPosFactor   = GetEffectTimeIntervalPosition(frame) * 100;
        _centerAngleSpeed    = CalculateCenterAngleSpeed(_intervalPosFactor);
        _angleSpeedVariation = CalculateAngleSpeedVariation(_intervalPosFactor);
        _centerSizeSpeed     = CalculateCenterSizeSpeed(_intervalPosFactor);
        _sizeSpeedVariation  = CalculateSizeSpeedVariation(_intervalPosFactor);
        _centerSpeed         = CalculateCenterSpeed(_intervalPosFactor);
        _speedVariation      = CalculateSpeedVariation(_intervalPosFactor);
        _angle               = CalculateAngle(_intervalPosFactor);
        double pos = GetEffectTimeIntervalPosition(frame);

        double minAngleSpeed = _centerAngleSpeed - (_angleSpeedVariation / 2);
        double maxAngleSpeed = _centerAngleSpeed + (_angleSpeedVariation / 2);
        double minSizeSpeed  = _centerSizeSpeed - (_sizeSpeedVariation / 2);
        double maxSizeSpeed  = _centerSizeSpeed + (_sizeSpeedVariation / 2);
        _minSpeed = _centerSpeed - (_speedVariation / 2);
        _maxSpeed = _centerSpeed + (_speedVariation / 2);

        /* Create new shapes and maintain maximum number as per users selection. */
        int adjustedPixelCount = 0;
        switch(ShapeMode_)
        {
        case ShpModeNone:
            if(ScaleToGrid_)
            {
                adjustedPixelCount = _shapesCount = 1;
            }
            else
            {
                _shapesCount = CalculateShapeCount(_intervalPosFactor);
                if(frame / 3 >= _shapesCount || !RemoveShape_)
                {
                    adjustedPixelCount = _shapesCount;
                }
                else
                {
                    if(frame % 3 == 0) adjustedPixelCount = 1;
                }
            }
            for(int i = 0; i < adjustedPixelCount; i++)
            {
                if((int)_shapes.size() < _shapesCount) CreateShapes(bufferHt, bufferWi);
                else break;
            }
            break;
        case ShpModeCreateMarks:
            for(int shapeFrame : _shapeFrame)
            {
                if(frame == shapeFrame)
                {
                    CreateShapes(bufferHt, bufferWi);
                    _shapesCount = (int)_shapes.size();
                }
            }
            break;
        case ShpModeRemoveMarks:
            if(frame == 0)
            {
                _shapesCount = ShapeCount_;
                for(int i = 0; i < ShapeCount_; i++)
                {
                    if((int)_shapes.size() < ShapeCount_) CreateShapes(bufferHt, bufferWi);
                    else break;
                }
            }
            break;
        }

        UpdateShapes(minAngleSpeed, maxAngleSpeed, minSizeSpeed, maxSizeSpeed, bufferHt, bufferWi);
        RemoveShapes(frame, bufferHt, bufferWi);

        QPainter painter(&_bitmap);
        painter.setRenderHint(QPainter::Antialiasing, false);   /* SvgShapeRendering.CrispEdges */

        for(const ShapePtr& sp : _shapes)
        {
            ShapeObj& shape = *sp;
            SvgDoc& svg = shape.Svg;
            _scaleShapeWidth  = (float)(((_maxBuffer * 2) / svg.vbW) * (shape.Size / (_maxBuffer * 2)));
            _scaleShapeHeight = (float)(((_minBuffer * 2) / svg.vbH) * (shape.Size / (_minBuffer * 2)));

            int outLine = CalculateShapeOutLine(_intervalPosFactor);
            int outSpace = CalculateShapeOutLineSpace(_intervalPosFactor);
            bool dashed = outLine < 100 || outSpace > 0;

            if(ShapeList_ != ShpListFile)
            {
                for(size_t ci = 0; ci < svg.items.size(); ci++)
                {
                    SvgItem& child = svg.items[ci];
                    if(Fill_)
                    {
                        for(SvgItem& d : svg.items)
                        {
                            if(d.id.empty()) continue;
                            if(d.id.find("firstFill") != std::string::npos)
                                d.fill = SvgPaint::Of(ToQ(GradColor(FirstFillColors_, shape.FirstFillColorIndex, pos)));
                            if(d.id.find("secondFill") != std::string::npos)
                                d.fill = SvgPaint::Of(ToQ(GradColor(SecondFillColors_, shape.SecondFillColorIndex, pos)));
                            /* Fade adjusts the assigned colours' brightness */
                            if(FadeType_ != ShpFadeNone && d.fill.kind != SvgPaint::None)
                            {
                                d.fill = FadePaint(d.fill, shape.Fade);
                            }
                        }
                    }
                    else
                    {
                        /* No colour fill lets other shapes show through */
                        if(!svg.items.empty()) svg.items[0].fillOpacity = 0;
                    }

                    if(StrokeFill_)
                    {
                        child.stroke = SvgPaint::Of(ToQ(GradColor(OutlineColors_, shape.StrokeColorIndex, pos)));
                        child.hasStrokeWidth = true;
                        child.strokeWidth = Positioning == TargetPositioning::Locations
                            ? (double)(float)(StrokeWidth_ / _scaleShapeWidth) * _minBuffer / StringCount / shape.LocationRatio1
                            : (double)(float)(StrokeWidth_ / _scaleShapeWidth);
                        if(FadeType_ != ShpFadeNone)
                        {
                            child.stroke = FadePaint(child.stroke, shape.Fade);
                        }
                        if(dashed)
                        {
                            child.hasDash = true;
                            child.dash = {(double)outLine, (double)outSpace};
                        }
                    }
                }
            }
            else
            {
                /* Stroke fill and width for imported SVG files */
                if(StrokeFill_)
                {
                    svg.stroke = SvgPaint::Of(ToQ(GradColor(OutlineColors_, shape.StrokeColorIndex, pos)));
                    svg.hasStrokeWidth = true;
                    svg.strokeWidth = (double)(float)(StrokeWidth_ / _scaleShapeWidth) * _minBuffer / StringCount / shape.LocationRatio1;
                    if(dashed) svg.dash = {(double)outLine, (double)outSpace};
                }
            }

            if(!ScaleToGrid_)
            {
                shape.hasTransforms = true;
                shape.rotAngle = (float)shape.RotateAngle;
                shape.rotCx    = svg.vbW * shape.LocationRatio1 * _scaleShapeWidth / 2;
                shape.rotCy    = svg.vbH * shape.LocationRatio1 * _scaleShapeHeight / 2;
                shape.scaleX   = _scaleShapeWidth;
                shape.scaleY   = _scaleShapeHeight;
            }

            double locationX, locationY;
            if(_shapes.size() == 1 && ShapeType_ == ShpMoveNone && !ScaleToGrid_)
            {
                locationX = (double)bufferWi / 2;
                locationY = (double)bufferHt / 2;
            }
            else
            {
                locationX = shape.LocationX;
                locationY = shape.LocationY;
            }

            int xOffset = 0, yOffset = 0;
            if(ShapeType_ == ShpMoveNone && !ScaleToGrid_)
            {
                xOffset = CalculateXOffset(_intervalPosFactor, bufferWi);
                yOffset = CalculateYOffset(_intervalPosFactor, bufferHt);
            }

            double px = 0, py = 0;
            if(!ScaleToGrid_)
            {
                px = locationX + xOffset - std::ceil(svg.vbW * shape.LocationRatio1 * _scaleShapeWidth / 2);
                py = locationY + yOffset - std::ceil(svg.vbH * shape.LocationRatio1 * _scaleShapeHeight / 2);
            }
            if(!std::isfinite(px) || !std::isfinite(py) || std::fabs(px) > 1e6 || std::fabs(py) > 1e6) continue;
            DrawSvg(painter, shape, (int)px, (int)py);
        }
    }

    /*-----------------------------------------------------*\
    | SvgDocument.Draw() + Graphics.DrawImage(img, point)   |
    \*-----------------------------------------------------*/
    void DrawSvg(QPainter& painter, const ShapeObj& shape, int ox, int oy)
    {
        const SvgDoc& svg = shape.Svg;
        if(svg.vbW <= 0 || svg.vbH <= 0) return;

        /* GetDimensions() and the bitmap it renders into */
        float w, h;
        if(shape.widthIsPercent)
        {
            w = (svg.vbW + svg.vbX) * (shape.docWidth * 0.01f);
            h = (svg.vbH + svg.vbY) * (shape.docHeight * 0.01f);
        }
        else
        {
            w = shape.docWidth;
            h = shape.docHeight;
        }
        int bw = (int)BankersRound(w);
        int bh = (int)BankersRound(h);
        if(bw <= 0 || bh <= 0) return;

        /* SvgViewBox.AddViewBoxTransform with the bitmap as the boundable */
        float fragW = shape.widthIsPercent ? (float)(bw / 100.0 * shape.docWidth) : shape.docWidth;
        float fragH = shape.widthIsPercent ? (float)(bh / 100.0 * shape.docHeight) : shape.docHeight;
        float fScaleX = fragW / svg.vbW;
        float fScaleY = fragH / svg.vbH;
        float fMinX = -svg.vbX * fScaleX;
        float fMinY = -svg.vbY * fScaleY;
        if(!shape.aspectNone)
        {
            fScaleX = std::min(fScaleX, fScaleY);
            fScaleY = fScaleX;
            float fViewMidX = (svg.vbW / 2) * fScaleX;
            float fViewMidY = (svg.vbH / 2) * fScaleY;
            fMinX = -svg.vbX * fScaleX + (fragW / 2 - fViewMidX);
            fMinY = -svg.vbY * fScaleY + (fragH / 2 - fViewMidY);
        }
        QTransform viewBox(fScaleX, 0, 0, fScaleY, fMinX, fMinY);

        /* Document transforms: rotate(angle, cx, cy) scale(sx, sy) */
        QTransform docXf;
        if(shape.hasTransforms)
        {
            QTransform rot;
            rot.translate(shape.rotCx, shape.rotCy);
            rot.rotate(shape.rotAngle);
            rot.translate(-shape.rotCx, -shape.rotCy);
            docXf = QTransform::fromScale(shape.scaleX, shape.scaleY) * rot;
        }
        QTransform full = viewBox * docXf * QTransform::fromTranslate(ox, oy);
        double devScale = TransformScale(full);
        if(!std::isfinite(devScale) || devScale <= 0) return;

        painter.save();
        painter.setClipRect(QRect(ox, oy, bw, bh));
        painter.setWorldTransform(full);

        for(const SvgItem& it : svg.items)
        {
            /* Fill */
            SvgPaint fp = it.fill.kind != SvgPaint::NotSet ? it.fill : svg.fill;
            if(fp.kind != SvgPaint::None)
            {
                QColor fc = fp.kind == SvgPaint::Colour ? fp.colour : QColor(0, 0, 0);
                double a = fc.alphaF() * it.fillOpacity;
                if(a > 0)
                {
                    fc.setAlphaF(std::clamp(a, 0.0, 1.0));
                    painter.fillPath(it.path, fc);
                }
            }

            /* Stroke */
            SvgPaint sp = it.stroke.kind != SvgPaint::NotSet ? it.stroke : svg.stroke;
            if(sp.kind != SvgPaint::Colour) continue;
            double sw = it.hasStrokeWidth ? it.strokeWidth : (svg.hasStrokeWidth ? svg.strokeWidth : 1.0);
            if(!(sw > 0) || !std::isfinite(sw)) continue;
            QRectF bounds = it.path.boundingRect();
            if(bounds.width() <= 0 && bounds.height() <= 0) continue;

            double scaled = sw * it.xfScale;
            QColor sc = sp.colour;
            double a = sc.alphaF() * it.strokeOpacity;
            if(a <= 0) continue;
            sc.setAlphaF(std::clamp(a, 0.0, 1.0));

            /* GDI+ draws thin pens at least one device pixel wide */
            double penW = std::max(scaled, 1.0 / devScale);
            QPen pen(QBrush(sc), penW, Qt::SolidLine, it.cap, it.hasJoin ? it.join : (svg.roundJoin ? Qt::RoundJoin : Qt::MiterJoin));
            pen.setMiterLimit(it.miterLimit);

            const std::vector<double>& dashSrc = it.hasDash ? it.dash : svg.dash;
            if(!dashSrc.empty())
            {
                std::vector<double> dash = dashSrc;
                if(dash.size() % 2 != 0) dash.insert(dash.end(), dashSrc.begin(), dashSrc.end());
                /* Svg.NET: values <= 0 become 1, divided by max(width, 1) */
                double unit = std::max(sw, 1.0);
                QList<qreal> pattern;
                for(double d : dash)
                {
                    double userLen = (d <= 0 ? 1.0 : d) / unit * sw * it.xfScale;
                    pattern.append(std::max(1e-3, userLen / penW));
                }
                pen.setDashPattern(pattern);
            }
            painter.strokePath(it.path, pen);
        }
        painter.restore();
    }

    /*-----------------------------------------------------*\
    | CreateShapes                                          |
    \*-----------------------------------------------------*/
    void CreateShapes(int bufferHt, int bufferWi)
    {
        ShapePtr mp = std::make_shared<ShapeObj>();
        ShapeObj& m = *mp;

        m.LocationX = RandI(0, bufferWi - 1);
        m.LocationY = RandI(0, bufferHt - 1);

        double speed = RandD() * (_maxSpeed - _minSpeed) + _minSpeed;
        double vx = RandD() * speed;
        double vy = RandD() * speed;
        if(RandI(0, 2) == 0) vx = -vx;
        if(RandI(0, 2) == 0) vy = -vy;
        if(ShapeType_ != ShpMoveNone)
        {
            m.VelocityX = vx;
            m.VelocityY = vy;
        }

        _angle = CalculateAngle(_intervalPosFactor);
        m.Scale = 1;

        if(ShapeList_ == ShpListGeometric)
        {
            m.Svg = SvgDoc();
            m.Svg.vbX = 0; m.Svg.vbY = 0;
            m.Svg.vbW = (float)_svgViewBoxSize; m.Svg.vbH = (float)_svgViewBoxSize;
        }

        switch(ShapeList_)
        {
        case ShpListGeometric:
        {
            int idx = GeoList_ == GeoRandom ? RandI(1, (int)GeoIds().size()) : GeoList_;
            idx = std::clamp(idx, 0, (int)GeoIds().size() - 1);
            m.Shape = GeoIds()[(size_t)idx];
            int radius = _svgViewBoxSize / 2 - (StrokeWidth_ + 1);
            switch(idx)
            {
            case GeoSquare:     m.Svg.items.push_back(CreateSvgRectangle(radius, 1)); break;
            case GeoArrow:      m.Svg.items.push_back(CreateSvgArrow()); break;
            case GeoTriangle:   m.Svg.items.push_back(FloatPolygon(CalculateVertices(radius, 3))); break;
            case GeoCircle:     m.Svg.items.push_back(CreateSvgCircle(radius)); break;
            case GeoRectangle:  m.Svg.items.push_back(CreateSvgRectangle(radius, (float)ShapeSizeRatio_ / 100)); break;
            case GeoEllipse:    m.Svg.items.push_back(CreateSvgEllipse(radius, (float)ShapeSizeRatio_ / 100)); break;
            case GeoCross:      m.Svg.items.push_back(CreateSvgCross((float)CrossSizeRatio_ / 100)); break;
            case GeoStar:       m.Svg.items.push_back(FloatPolygon(MakeStarPoints(radius, StarPoints_, SkipPoints_))); break;
            case GeoNonIntersectingStar:
                m.Svg.items.push_back(FloatPolygon(NonIntersectingStarPoints(radius, NonIntersectingStarPoints_, StarInsideSize_, false)));
                break;
            case GeoNorthStar:  m.Svg.items.push_back(FloatPolygon(NonIntersectingStarPoints(radius, 8, 42, true))); break;
            case GeoPolygon:    m.Svg.items.push_back(FloatPolygon(CalculateVertices(radius, PolygonSides_))); break;
            case GeoConcaveStar:
            case GeoHeart:
            {
                const SvgDoc* d = EmbeddedShape("Geometric." + m.Shape);
                if(d) m.Svg = *d;
                break;
            }
            default: break;
            }
            if(!m.Svg.items.empty()) m.Svg.items[0].id = "firstFillColor";
            break;
        }
        case ShpListChristmas:
        {
            int idx = XmasList_ == 0 ? RandI(1, (int)XmasIds().size()) : XmasList_;
            idx = std::clamp(idx, 0, (int)XmasIds().size() - 1);
            m.Shape = XmasIds()[(size_t)idx];
            const SvgDoc* d = EmbeddedShape("Christmas." + m.Shape);
            if(d) m.Svg = *d;
            break;
        }
        case ShpListHalloween:
        {
            int idx = HallowList_ == 0 ? RandI(1, (int)HallowIds().size()) : HallowList_;
            idx = std::clamp(idx, 0, (int)HallowIds().size() - 1);
            m.Shape = HallowIds()[(size_t)idx];
            const SvgDoc* d = EmbeddedShape("Halloween." + m.Shape);
            if(d) m.Svg = *d;
            break;
        }
        case ShpListFile:
            if(_fileOk) m.Svg = _fileDoc;
            break;
        }

        if((int)m.Svg.vbW == 0)
        {
            m.Svg.vbX = 0; m.Svg.vbY = 0;
            m.Svg.vbW = m.Svg.width; m.Svg.vbH = m.Svg.height;
        }

        if(!ScaleToGrid_)
        {
            float W = m.Svg.vbW, H = m.Svg.vbH;
            m.Svg.vbX = -((W * 1.42f - W) / 2);
            m.Svg.vbY = -((H * 1.42f - H) / 2);
            m.Svg.vbW = W * 1.42f;
            m.Svg.vbH = H * 1.42f;
            m.Scale = _svgViewBoxSize / m.Svg.vbH;
            m.LocationRatio  = StringCount / m.Svg.vbH * 2 * ((float)_minBuffer / StringCount);
            m.LocationRatio1 = m.LocationRatio * m.LocationRatio;
            m.widthIsPercent = true;
            m.docWidth  = m.LocationRatio * 100;
            m.docHeight = m.LocationRatio * 100;
        }
        else
        {
            m.widthIsPercent = false;
            m.docWidth  = (float)bufferWi;
            m.docHeight = (float)bufferHt;
            m.aspectNone = true;
            m.LocationRatio = m.LocationRatio1 = 1;
            m.LocationX = m.LocationY = 0;
        }

        if(RoundedCorner_ && ShapeList_ == ShpListGeometric) m.Svg.roundJoin = true;

        int centerSize    = CalculateCenterSize(_intervalPosFactor, m.LocationRatio1);
        int sizeVariation = CalculateSizeVariation(_intervalPosFactor, m.LocationRatio1);
        int minSize = centerSize - (sizeVariation / 2);
        int maxSize = centerSize + (sizeVariation / 2);
        if(minSize < 1) minSize = 1;

        switch(SizeMode_)
        {
        case ShpSizeIn:     m.SizeMode = "In"; break;
        case ShpSizeOut:    m.SizeMode = "Out"; break;
        case ShpSizeRandom: m.SizeMode = RandI(0, 2) == 0 ? "In" : "Out"; break;
        }

        if(RemoveShape_ && !ScaleToGrid_)
        {
            m.Size = m.SizeMode == "In" ? maxSize : minSize;
            m.FadeStep = 0.9f / (float)(maxSize - minSize);
        }
        else
        {
            m.FadeStep = 0.9f / (float)_totalFrames;
            m.Size = RandomSize_ ? RandI(minSize, maxSize) : CalculateSize(_intervalPosFactor, m.LocationRatio1);
        }

        if(ShapeType_ == ShpMoveBounce)
        {
            /* Ensure a new shape starts on the grid so it cannot get stuck */
            double locationOffset = (m.Svg.vbW / 1.42 * m.LocationRatio1 * _scaleShapeWidth / 2);
            bool notCreated;
            int i = 0;
            do
            {
                notCreated = false;
                m.LocationX = RandI(0, bufferWi - 1);
                m.LocationY = RandI(0, bufferHt - 1);
                if(m.LocationX - locationOffset < 0 || m.LocationY - locationOffset < 0 ||
                   m.LocationX + locationOffset >= BufferWi || m.LocationY + locationOffset >= bufferHt) notCreated = true;
                i++;
            } while(notCreated && i < 10000);
        }

        m.FirstFillColorIndex  = RandI(0, (int)FirstFillColors_.size());
        m.SecondFillColorIndex = RandI(0, (int)SecondFillColors_.size());
        m.StrokeColorIndex     = RandI(0, (int)OutlineColors_.size());

        m.RotateAngle = RandomAngle_ ? RandI(0, 360) : 0;
        m.RotateCW    = RandI(0, 2);
        if(ShapeList_ != ShpListFile)
        {
            switch(FadeType_)
            {
            case ShpFadeIn:
                m.Fade = 0.05f;
                m.FadeType = "In";
                break;
            case ShpFadeOut:
                m.Fade = 1;
                m.FadeType = "Out";
                break;
            case ShpFadeRandom:
                if(RandI(0, 2) == 0)
                {
                    m.FadeType = "In";
                    m.Fade = 0.05f;
                }
                else
                {
                    m.FadeType = "Out";
                    m.Fade = 1;
                }
                break;
            }
        }

        _shapes.push_back(mp);
    }

    /*-----------------------------------------------------*\
    | UpdateShapes                                          |
    \*-----------------------------------------------------*/
    void UpdateShapes(double minAngleSpeed, double maxAngleSpeed, double minSizeSpeed, double maxSizeSpeed,
                      int bufferHt, int bufferWi)
    {
        /* Remove shapes if the shape count has been reduced. */
        while(_shapesCount < (int)_shapes.size() - (int)_removeShapes.size())
        {
            _shapes.erase(_shapes.begin() + RandI(0, (int)_shapes.size()));
        }

        double angleStartSpeed = (maxAngleSpeed - minAngleSpeed) + minAngleSpeed;
        double sizeStartSpeed  = ((maxSizeSpeed - minSizeSpeed) + minSizeSpeed) / 10;

        for(const ShapePtr& sp : _shapes)
        {
            ShapeObj& shape = *sp;
            if(ShapeType_ != ShpMoveNone)
            {
                double prevCenter = CalculateCenterSpeed(_intervalPosFactor - 1);
                if(_centerSpeed > prevCenter || _centerSpeed < prevCenter)
                {
                    double ratio = CalculateCenterSpeed(_intervalPosFactor) / prevCenter;
                    shape.VelocityX *= ratio;
                    shape.VelocityY *= ratio;
                }
                double prevVar = CalculateSpeedVariation(_intervalPosFactor - 1);
                if(_speedVariation > prevVar || _speedVariation < prevVar)
                {
                    double ratio = CalculateSpeedVariation(_intervalPosFactor) / prevVar;
                    shape.VelocityX *= ratio;
                    shape.VelocityY *= ratio;
                }
            }

            double angleSpeed = RandD() * angleStartSpeed;
            double sizeSpeed  = RandD() * sizeStartSpeed;

            int centerSize    = CalculateCenterSize(_intervalPosFactor, shape.LocationRatio1);
            int sizeVariation = CalculateSizeVariation(_intervalPosFactor, shape.LocationRatio1);
            int minSize = centerSize - (sizeVariation / 2);
            int maxSize = centerSize + (sizeVariation / 2);

            if(RemoveShape_ && !ScaleToGrid_)
            {
                if(shape.SizeMode == "In") { if(sizeSpeed > 1) shape.Size /= sizeSpeed; }
                else                       { if(sizeSpeed > 1) shape.Size *= sizeSpeed; }

                /* Remove shape if its bigger or smaller than the limits, then create a new one. */
                if(shape.Size > maxSize || shape.Size < minSize) _removeShapes.push_back(sp);
            }
            else
            {
                if(!RandomSize_ && !RemoveShape_ && !ScaleToGrid_)
                {
                    shape.Size = CalculateSize(_intervalPosFactor, shape.LocationRatio1);
                }
            }

            if(RandomAngle_)
            {
                shape.RotateAngle = shape.RotateCW == 1
                    ? (shape.RotateAngle > 358 ? 0 : shape.RotateAngle + (int)angleSpeed)
                    : (shape.RotateAngle < 2 ? 360 : shape.RotateAngle - (int)angleSpeed);
            }
            else
            {
                shape.RotateAngle = _angle;
            }

            if(ShapeList_ != ShpListFile)
            {
                float span = (float)(maxSize - minSize / 2);
                double rel = 1 / span * (shape.Size - (float)minSize / 2);
                if(shape.FadeType == "In")
                {
                    if(RemoveShape_ && !ScaleToGrid_)
                    {
                        shape.Fade = shape.SizeMode == "In" ? (float)std::pow(1 - rel, 2) : (float)std::pow(rel, 2);
                    }
                    else
                    {
                        shape.Fade += shape.FadeStep;
                    }
                    if(shape.Fade > .95) _removeShapes.push_back(sp);
                }
                else if(shape.FadeType == "Out")
                {
                    if(RemoveShape_ && !ScaleToGrid_)
                    {
                        shape.Fade = shape.SizeMode == "In" ? (float)std::pow(rel, 2) : (float)std::pow(1 - rel, 2);
                    }
                    else
                    {
                        shape.Fade -= shape.FadeStep;
                    }
                    if(shape.Fade < 0.05) _removeShapes.push_back(sp);
                }
            }

            if(ShapeType_ != ShpMoveNone)
            {
                shape.LocationX = shape.LocationX + shape.VelocityX;
                shape.LocationY = shape.LocationY + shape.VelocityY;
                double locationOffset = (shape.Svg.vbW / 1.42 * shape.LocationRatio1 * _scaleShapeWidth / 2);

                switch(ShapeType_)
                {
                case ShpMoveBounce:
                    if(shape.LocationX - locationOffset < 0)              shape.VelocityX = -shape.VelocityX;
                    else if(shape.LocationX + locationOffset >= bufferWi) shape.VelocityX = -shape.VelocityX;
                    if(shape.LocationY - locationOffset < 0)              shape.VelocityY = -shape.VelocityY;
                    else if(shape.LocationY + locationOffset >= bufferHt) shape.VelocityY = -shape.VelocityY;
                    break;
                case ShpMoveWrap:
                    if(shape.LocationX + locationOffset < 0)        shape.LocationX = bufferWi + locationOffset;
                    if(shape.LocationY + locationOffset < 0)        shape.LocationY = bufferHt + locationOffset;
                    if(shape.LocationX - locationOffset > bufferWi) shape.LocationX = 0 - locationOffset;
                    if(shape.LocationY - locationOffset > bufferHt) shape.LocationY = 0 - locationOffset;
                    break;
                }
            }
        }
    }

    /*-----------------------------------------------------*\
    | RemoveShapes                                          |
    \*-----------------------------------------------------*/
    void RemoveShapes(int frame, int bufferHt, int bufferWi)
    {
        if(ShapeMode_ == ShpModeRemoveMarks && _removeShapes.empty())
        {
            /* Removes the oldest shape when a mark lands on this frame. */
            bool hit = false;
            for(int sf : _shapeFrame)
            {
                if(frame == sf && !_shapes.empty()) { hit = true; break; }
            }
            if(hit) _shapes.erase(_shapes.begin());
        }
        else
        {
            if(_shapesCount >= (int)_shapes.size() && _removeShapes.empty()) return;
            for(const ShapePtr& shape : _removeShapes)
            {
                auto it = std::find(_shapes.begin(), _shapes.end(), shape);
                if(it != _shapes.end()) _shapes.erase(it);
                if((int)_shapes.size() < _shapesCount) CreateShapes(bufferHt, bufferWi);
            }
            _removeShapes.clear();
        }
    }
};

SEQ_REGISTER_EFFECT(FxShapes, "Shapes", "Shapes", "Pixel Lighting", 140, 120, 255,
                    "Applies a Shape effect to pixel elements: geometric, Christmas, Halloween or SVG file shapes that move, spin, grow and fade.")

}
