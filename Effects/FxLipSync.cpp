/*---------------------------------------------------------*\
| FxLipSync.cpp                                             |
|                                                           |
|   Lip sync: shows a mouth shape (phoneme) either from a   |
|   static phoneme or from a Phoneme mark collection.       |
|   Face Mapping lights chosen elements per phoneme (the    |
|   Vixen Face property, held here in the effect itself);   |
|   Image Mapping draws one picture per phoneme on a pixel  |
|   matrix (Vixen's LipSync map library + FastPicture).     |
|                                                           |
|   Ported from Vixen 3 LipSync, FastPictureEffect,         |
|   LipSyncMapData and Property.Face (Copyright Vixen Team, |
|   BSD-style licence; see THIRD_PARTY_NOTICES.md).         |
\*---------------------------------------------------------*/

#include "EffectBase.h"

#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QString>

#include <algorithm>
#include <cctype>
#include <climits>
#include <map>

namespace Seq
{

namespace
{

/*---------------------------------------------------------*\
| Enums (LipSyncMode, MappingType, EyeMode, PhonemeType)    |
\*---------------------------------------------------------*/
enum LsMode    { LsModePhoneme = 0, LsModeMarkCollection = 1 };
enum LsMapping { LsMapImage = 0, LsMapFace = 1 };
enum LsEyeMode { LsEyeOff = 0, LsEyeOpen = 1, LsEyeClosed = 2 };

/* VixenModules.App.LipSyncApp.PhonemeType, in enum order */
const std::vector<std::string>& LsPhonemeNames()
{
    static const std::vector<std::string> n = {
        "AI", "E", "O", "U", "FV", "L", "MBP", "WQ", "ETC", "REST", "Unknown"};
    return n;
}
constexpr int kPhonemeRest = 9;

/* Phonemes a face element can be switched on for (Face setup) */
const std::vector<std::string>& LsFacePhonemes()
{
    static const std::vector<std::string> n = {
        "AI", "E", "ETC", "FV", "L", "MBP", "O", "REST", "U", "WQ"};
    return n;
}

std::string LsUpper(std::string s)
{
    for(char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}

std::string LsTrim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if(a == std::string::npos) return std::string();
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

/*---------------------------------------------------------*\
| Object list schemas                                       |
\*---------------------------------------------------------*/
void LsImageItemSchema(PropertySchema& s)
{
    s.Enum("Phoneme", "Phoneme", "Image", kPhonemeRest, LsPhonemeNames()).description =
        "The phoneme (mouth shape) this picture is shown for.";
    s.File("Image", "Image", "Image",
           "Images (*.bmp *.png *.jpg *.jpeg *.gif *.tif *.tiff);;All files (*.*)").description =
        "The picture drawn on the matrix while this phoneme is active.";
}

BagPtr LsMakeImageItem(int phoneme)
{
    auto sub = std::make_shared<PropertySchema>();
    LsImageItemSchema(*sub);
    BagPtr b = std::make_shared<PropertyBag>(sub);
    b->Set("Phoneme", phoneme);
    return b;
}

void LsFaceItemSchema(PropertySchema& s)
{
    s.String("Element", "Element", "Element", std::string("")).description =
        "Node id or name of the element (string, group or LED) under the effect's target.";
    s.ColorP("DefaultColor", "Color", "Element", Colors::White).description =
        "The colour the element lights in.";

    s.Bool("Mouth", "Mouth", "Face Component", false).description =
        "Marks the element as part of the mouth.";
    s.Bool("Outlines", "Outlines", "Face Component", false).description =
        "Marks the element as a face outline (lit for the whole effect when Show Outline is on).";
    s.Bool("EyesOpen", "Eyes Open", "Face Component", false).description =
        "Marks the element as the open eyes (lit for the whole effect when Eye Mode is Open).";
    s.Bool("EyesClosed", "Eyes Closed", "Face Component", false).description =
        "Marks the element as the closed eyes (lit for the whole effect when Eye Mode is Closed).";

    for(const std::string& ph : LsFacePhonemes())
    {
        s.Bool(ph, ph, "Phonemes", false).description = "Light this element for the " + ph + " phoneme.";
    }
}

/*---------------------------------------------------------*\
| Convert.ToInt32(double): round half to even               |
\*---------------------------------------------------------*/
int LsToInt32(double v) { return (int)BankersRound(v); }

QImage LsToArgb(const QImage& img)
{
    return img.format() == QImage::Format_ARGB32 ? img : img.convertToFormat(QImage::Format_ARGB32);
}

QImage LsDrawScaled(const QImage& img, int w, int h)
{
    w = std::max(1, w);
    h = std::max(1, h);
    if(img.width() == w && img.height() == h) return LsToArgb(img);
    return LsToArgb(img.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
}

/* Picture.ScalePictureImage */
QImage LsScalePictureImage(const QImage& image, int maxWidth, int maxHeight)
{
    double ratioX = (double)maxWidth / image.width();
    double ratioY = (double)maxHeight / image.height();
    double ratio  = std::min(ratioX, ratioY);
    int newWidth  = (int)(image.width() * ratio);
    int newHeight = (int)(image.height() * ratio);
    if(newHeight <= 0) newHeight = 1;
    if(newWidth <= 0) newWidth = 1;
    return LsDrawScaled(image, newWidth, newHeight);
}

/* Picture.ScaleImage */
QImage LsScaleImage(const QImage& image, double scale)
{
    int maxWidth  = LsToInt32(image.width() * scale);
    int maxHeight = LsToInt32(image.height() * scale);
    double ratioX = (double)maxWidth / image.width();
    double ratioY = (double)maxHeight / image.height();
    double ratio  = std::min(ratioX, ratioY);
    int newWidth  = std::max(1, (int)(image.width() * ratio));
    int newHeight = std::max(1, (int)(image.height() * ratio));
    return LsDrawScaled(image, newWidth, newHeight);
}

struct LsFaceItem
{
    NodeId                          node;
    Color                           color;
    bool                            outlines   = false;
    bool                            eyesOpen   = false;
    bool                            eyesClosed = false;
    std::map<std::string, bool>     phonemes;       /* upper-case keys */

    /* FaceModule.PhonemeState: case-insensitive lookup */
    bool PhonemeState(const std::string& name) const
    {
        auto it = phonemes.find(LsUpper(name));
        return it != phonemes.end() && it->second;
    }
};

}   /* anonymous namespace */

/*---------------------------------------------------------*\
| FxLipSync                                                 |
\*---------------------------------------------------------*/
class FxLipSync : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        auto isMap  = [](const PropertyBag& b) { return b.I("MappingType") == LsMapImage; };
        auto isFace = [](const PropertyBag& b) { return b.I("MappingType") == LsMapFace; };

        /*-------------------------------------------------*\
        | Setup                                             |
        \*-------------------------------------------------*/
        PropDesc& o = s.Enum("Orientation", "Orientation", "Setup", (int)StringOrientation::Horizontal, OrientationNames());
        o.description = "Orientation of the strings that make up the matrix the phoneme pictures are drawn on.";
        o.visible = isMap;

        /*-------------------------------------------------*\
        | Config                                            |
        \*-------------------------------------------------*/
        s.Enum("LipSyncMode", "Lip Sync Mode", "Config", LsModeMarkCollection, {"Phoneme", "Mark Collection"}).description =
            "Phoneme shows one static phoneme for the whole effect; Mark Collection follows the phoneme marks "
            "of a Phoneme mark collection.";

        PropDesc& mc = s.MarkCollection("MarkCollectionId", "Mark Collection", "Config");
        mc.description = "The Phoneme mark collection whose mark text (AI, E, O, U, FV, L, MBP, WQ, ETC, REST) "
                         "drives the mouth.";
        mc.visible = [](const PropertyBag& b) { return b.I("LipSyncMode") == LsModeMarkCollection; };

        s.Enum("MappingType", "Mapping Type", "Config", LsMapFace, {"Image Mapping", "Face Mapping"}).description =
            "Image Mapping draws a picture per phoneme on a pixel matrix; Face Mapping lights the elements "
            "assigned to each phoneme.";

        /* Vixen picks a named map from its global LipSync map library; here the map lives in the effect. */
        PropDesc& pm = s.ObjectList("PhonemeMapping", "Phoneme Mapping", "Config", "Phoneme Image", LsImageItemSchema);
        pm.description = "One picture per phoneme (the equivalent of a Vixen LipSync image map).";
        {
            BagList def;
            for(int i = 0; i < kPhonemeRest + 1; i++) def.items.push_back(LsMakeImageItem(i));
            pm.def = def;
        }
        pm.visible = isMap;

        PropDesc& pd = s.String("PictureDirectory", "Picture Folder", "Config", std::string(""));
        pd.description = "Optional folder holding <PHONEME>.bmp pictures, laid out like a Vixen LipSync map "
                         "folder. Used for any phoneme without an image in Phoneme Mapping.";
        pd.visible = isMap;

        PropDesc& fm = s.ObjectList("FaceMapping", "Face Mapping", "Config", "Face Element", LsFaceItemSchema);
        fm.description = "Elements of the face, their colour, face component and the phonemes they light for "
                         "(the equivalent of Vixen's Face property on each element).";
        fm.visible = isFace;

        PropDesc& ld = s.String("LyricData", "Lyric Data", "Config", std::string(""));
        ld.description = "Lyric text for this phoneme (shown for reference only).";
        ld.visible = [](const PropertyBag& b) { return b.I("LipSyncMode") == LsModePhoneme; };

        PropDesc& sp = s.Enum("StaticPhoneme", "Static Phoneme", "Config", kPhonemeRest, LsPhonemeNames());
        sp.description = "The phoneme shown for the whole effect.";
        sp.visible = [](const PropertyBag& b) { return b.I("LipSyncMode") == LsModePhoneme; };

        Curve flat50(std::vector<double>{0.0, 100.0}, std::vector<double>{50.0, 50.0});
        PropDesc& xo = s.CurveP("XOffsetCurve", "X Offset", "Config", flat50);
        xo.description = "Horizontal position of the picture over the effect.";
        xo.visible = isMap;
        PropDesc& yo = s.CurveP("YOffsetCurve", "Y Offset", "Config", flat50);
        yo.description = "Vertical position of the picture over the effect.";
        yo.visible = isMap;

        PropDesc& sg = s.Bool("ScaleToGrid", "Scale To Grid", "Config", true);
        sg.description = "Scales each picture to fit the matrix.";
        sg.visible = isMap;

        PropDesc& sc = s.Int("ScalePercent", "Scale Percent", "Config", 100, 1, 100);
        sc.description = "Picture size as a percentage of its original size.";
        sc.visible = [](const PropertyBag& b) { return b.I("MappingType") == LsMapImage && !b.B("ScaleToGrid"); };

        PropDesc& em = s.Enum("EyeMode", "Eye Mode", "Config", LsEyeOpen, {"Off", "Open", "Closed"});
        em.description = "Which eye elements are lit for the whole effect.";
        em.visible = isFace;

        PropDesc& so = s.Bool("ShowOutline", "Show Outline", "Config", true);
        so.description = "Lights the outline elements for the whole effect.";
        so.visible = isFace;

        PropDesc& ag = s.Bool("AllowMarkGaps", "Allow Mark Gaps", "Config", false);
        ag.description = "When off, gaps between phoneme marks are filled with the REST phoneme.";
        ag.visible = [](const PropertyBag& b) { return b.I("LipSyncMode") == LsModeMarkCollection; };

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        PropDesc& lv = s.Int("IntensityLevel", "Brightness", "Brightness", 100, 1, 100);
        lv.description = "Brightness of the phoneme pictures.";
        lv.visible = isMap;
    }

    void InitForTarget(PropertyBag& props, const ElementTree& tree, const NodeId& target) override
    {
        /* TargetNodesChanged -> SetOrientation */
        const ElementNode* n = tree.Find(target);
        if(n && n->orientation != NodeOrientation::None)
        {
            props.Set("Orientation", n->orientation == NodeOrientation::Horizontal ? 0 : 1);
        }
    }

protected:
    void DoRender() override
    {
        lipSyncMode  = P->I("LipSyncMode");
        allowGaps    = P->B("AllowMarkGaps");
        marks.clear();

        if(lipSyncMode == LsModeMarkCollection)
        {
            SetupMarks();
        }

        int phoneme = P->I("StaticPhoneme");
        const std::vector<std::string>& names = LsPhonemeNames();
        std::string phonemeName = (phoneme >= 0 && phoneme < (int)names.size()) ? names[phoneme] : std::string("REST");

        if(P->I("MappingType") == LsMapImage)
        {
            RenderMapMatrix(phonemeName);
        }
        else
        {
            for(const BagPtr& b : P->L("FaceMapping").items)
            {
                if(!b || Cancelled()) continue;
                LsFaceItem item;
                if(!ResolveNode(b->S("Element"), item.node)) continue;
                item.color      = b->C("DefaultColor");
                item.outlines   = b->B("Outlines");
                item.eyesOpen   = b->B("EyesOpen");
                item.eyesClosed = b->B("EyesClosed");
                for(const std::string& ph : LsFacePhonemes()) item.phonemes[ph] = b->B(ph);
                RenderPropertyMapElements(item, phonemeName);
            }
        }
    }

private:
    int                 lipSyncMode = LsModeMarkCollection;
    bool                allowGaps   = false;
    std::vector<Mark>   marks;

    /* picture state */
    std::vector<std::pair<int,int>>     pixelXY;
    int                                 bufWi = 0;
    int                                 bufHt = 0;
    std::map<std::string, QImage>       imageCache;     /* upper-case phoneme -> scaled image */
    std::map<std::string, std::string>  imageFiles;     /* upper-case phoneme -> file */

    /*-----------------------------------------------------*\
    | SetupMarks                                            |
    \*-----------------------------------------------------*/
    void SetupMarks()
    {
        bool allGeneric = true;
        for(const MarkCollection& m : Ctx->marks)
        {
            if(m.type != MarkCollectionType::Generic) { allGeneric = false; break; }
        }
        if(Ctx->marks.empty() || allGeneric)
        {
            lipSyncMode = LsModePhoneme;
            return;
        }

        const MarkCollection* mc = Ctx->FindMarks(P->S("MarkCollectionId"));
        if(!mc) return;     /* empty list */

        /* IMarkCollection.MarksInclusiveOfTime(StartTime, StartTime + TimeSpan) */
        std::vector<Mark> sorted = mc->marks;
        std::stable_sort(sorted.begin(), sorted.end(), [](const Mark& a, const Mark& b) { return a.startMs < b.startMs; });
        double start = Ctx->startMs;
        double end   = Ctx->startMs + TimeSpanMs;
        for(const Mark& m : sorted)
        {
            if(m.startMs + m.durationMs < start) continue;
            if(m.startMs > end) break;
            marks.push_back(m);
        }
    }

    /*-----------------------------------------------------*\
    | Find a face element by node id, else by name under    |
    | the target.                                           |
    \*-----------------------------------------------------*/
    bool ResolveNode(const std::string& raw, NodeId& out) const
    {
        std::string key = LsTrim(raw);
        if(key.empty()) return false;
        if(Tree->Find(key))
        {
            out = key;
            return true;
        }
        std::string up = LsUpper(key);
        std::vector<NodeId> candidates = Tree->NonLeafNodes(Ctx->target);
        std::vector<NodeId> leaves = Tree->LeafNodes(Ctx->target);
        candidates.insert(candidates.end(), leaves.begin(), leaves.end());
        for(const NodeId& id : candidates)
        {
            const ElementNode* n = Tree->Find(id);
            if(n && LsUpper(n->name) == up)
            {
                out = id;
                return true;
            }
        }
        return false;
    }

    /*-----------------------------------------------------*\
    | RenderPropertyMapElements (Face Mapping)              |
    \*-----------------------------------------------------*/
    void Light(const LsFaceItem& item, double startMs, double durMs)
    {
        /* FaceModule.ConfiguredColorAndIntensity: intensity 1, DefaultColor */
        AddIntent(item.node, startMs, durMs, item.color, item.color, 1.0, 1.0);
    }

    void RenderPropertyMapElements(const LsFaceItem& fm, const std::string& phoneme)
    {
        bool showOutline = P->B("ShowOutline");
        int  eyeMode     = P->I("EyeMode");

        if(fm.outlines && showOutline)
        {
            Light(fm, 0, TimeSpanMs);
        }
        else if(fm.eyesOpen && eyeMode == LsEyeOpen)
        {
            Light(fm, 0, TimeSpanMs);
        }

        if(fm.eyesClosed && eyeMode == LsEyeClosed)
        {
            Light(fm, 0, TimeSpanMs);
        }
        else
        {
            if(lipSyncMode == LsModeMarkCollection)
            {
                double lastMarkTime = 0;    /* relative to effect start */
                for(const Mark& mark : marks)
                {
                    double ms = mark.startMs - Ctx->startMs;
                    if(!allowGaps)
                    {
                        double gap = ms - lastMarkTime;
                        if(gap > 10 && fm.PhonemeState("REST"))
                        {
                            Light(fm, lastMarkTime, gap);
                        }
                        lastMarkTime = ms + mark.durationMs;
                    }
                    if(fm.PhonemeState(mark.text))
                    {
                        Light(fm, ms, mark.durationMs);
                    }
                }

                if(!allowGaps)
                {
                    double gap = TimeSpanMs - lastMarkTime;
                    if(gap > 10 && fm.PhonemeState("REST"))
                    {
                        Light(fm, lastMarkTime, gap);
                    }
                }
            }
            else
            {
                if(fm.PhonemeState(phoneme))
                {
                    Light(fm, 0, TimeSpanMs);
                }
            }
        }
    }

    /*-----------------------------------------------------*\
    | RenderMapMatrix (Image Mapping)                       |
    \*-----------------------------------------------------*/
    void RenderMapMatrix(const std::string& phoneme)
    {
        if(!SetupPictureEffect()) return;

        if(lipSyncMode == LsModeMarkCollection)
        {
            double lastMarkTime = 0;
            for(const Mark& mark : marks)
            {
                if(Cancelled()) break;
                double ms = mark.startMs - Ctx->startMs;
                if(!allowGaps)
                {
                    double gap = ms - lastMarkTime;
                    if(gap > 10)
                    {
                        const QImage* rest = ImageForPhoneme("REST");
                        if(rest) RenderPicture(*rest, lastMarkTime, gap);
                    }
                    lastMarkTime = ms + mark.durationMs;
                }

                const QImage* image = ImageForPhoneme(mark.text);
                if(image) RenderPicture(*image, ms, mark.durationMs);
            }

            if(!allowGaps)
            {
                double gap = TimeSpanMs - lastMarkTime;
                if(gap > 10)
                {
                    const QImage* rest = ImageForPhoneme("REST");
                    if(rest) RenderPicture(*rest, lastMarkTime, gap);
                }
            }
        }
        else
        {
            const QImage* image = ImageForPhoneme(phoneme);
            if(image) RenderPicture(*image, 0, TimeSpanMs);
        }

        imageCache.clear();
        imageFiles.clear();
        pixelXY.clear();
    }

    /* Buffer geometry exactly as PixelEffectBase (Strings positioning) */
    bool SetupPictureEffect()
    {
        StringOrientation orientation = (StringOrientation)P->I("Orientation");

        pixelXY.assign(Out->leaves.size(), {-1, -1});
        std::vector<NodeId> strings = Tree->LeafParents(TargetNodes);
        if(strings.empty()) strings = TargetNodes;

        std::vector<std::vector<int>> stringCols;
        int maxPixels = 0;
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
            maxPixels = std::max(maxPixels, (int)Tree->LeafNodes(s).size());
            stringCols.push_back(cols);
        }

        int stringCount = (int)strings.size();
        bufWi = orientation == StringOrientation::Horizontal ? maxPixels : stringCount;
        bufHt = orientation == StringOrientation::Horizontal ? stringCount : maxPixels;

        std::vector<bool> taken(Out->leaves.size(), false);
        for(int s = 0; s < stringCount; s++)
        {
            for(int p = 0; p < (int)stringCols[s].size(); p++)
            {
                int col = stringCols[s][p];
                if(col < 0 || taken[col]) continue;
                taken[col] = true;
                if(orientation == StringOrientation::Horizontal) pixelXY[col] = {p, s};
                else                                             pixelXY[col] = {s, p};
            }
        }

        /* phoneme -> file from the effect's map, then the picture folder */
        imageFiles.clear();
        imageCache.clear();
        const std::vector<std::string>& names = LsPhonemeNames();
        for(const BagPtr& b : P->L("PhonemeMapping").items)
        {
            if(!b) continue;
            int ph = b->I("Phoneme");
            std::string file = LsTrim(b->S("Image"));
            if(ph < 0 || ph >= (int)names.size() || file.empty()) continue;
            std::string key = LsUpper(names[ph]);
            if(!imageFiles.count(key)) imageFiles[key] = file;
        }

        return bufWi > 0 && bufHt > 0;
    }

    /* LipSyncMapData.ImageForPhoneme, scaled as FastPictureEffect.SetupRender */
    const QImage* ImageForPhoneme(const std::string& phoneme)
    {
        std::string key = LsUpper(LsTrim(phoneme));
        if(key.empty()) return nullptr;

        auto cached = imageCache.find(key);
        if(cached != imageCache.end()) return cached->second.isNull() ? nullptr : &cached->second;

        QImage img;
        auto it = imageFiles.find(key);
        if(it != imageFiles.end())
        {
            img = QImage(QString::fromUtf8(it->second.c_str()));
        }
        if(img.isNull())
        {
            std::string dir = LsTrim(P->S("PictureDirectory"));
            if(!dir.empty())
            {
                QDir d(QString::fromUtf8(dir.c_str()));
                /* Vixen stores <PHONEME>.bmp; also accept .png */
                for(const char* ext : {".bmp", ".png"})
                {
                    QString path = d.filePath(QString::fromUtf8((LsTrim(phoneme) + ext).c_str()));
                    if(QFileInfo::exists(path))
                    {
                        img = QImage(path);
                        if(!img.isNull()) break;
                    }
                }
            }
        }

        if(!img.isNull() && img.width() > 0 && img.height() > 0)
        {
            img = P->B("ScaleToGrid") ? LsScalePictureImage(img, bufWi, bufHt)
                                      : LsScaleImage(img, (double)P->I("ScalePercent") / 100);
        }
        else
        {
            img = QImage();
        }
        auto ins = imageCache.emplace(key, img);
        return ins.first->second.isNull() ? nullptr : &ins.first->second;
    }

    /*-----------------------------------------------------*\
    | FastPictureEffect render of one span. startMs is both |
    | the picture's StartTime and its intent offset, both   |
    | relative to the LipSync effect start.                 |
    \*-----------------------------------------------------*/
    void RenderPicture(const QImage& fp, double startMs, double durMs)
    {
        int nFrames = (int)(durMs / FrameTime);
        if(nFrames <= 0 || TimeSpanMs <= 0) return;

        const Curve& xCurve = P->Cv("XOffsetCurve");
        const Curve& yCurve = P->Cv("YOffsetCurve");
        int  level = P->I("IntensityLevel");
        int  fpW   = fp.width();
        int  fpH   = fp.height();

        PixelFrameBuffer buffer(bufWi, bufHt, Colors::Transparent);
        int rendered = -1;

        int k0 = std::max(0, (int)std::ceil(startMs / FrameTime - 1e-9));
        int k1 = std::min(Out->frames, (int)std::ceil((startMs + durMs) / FrameTime - 1e-9));
        for(int k = k0; k < k1; k++)
        {
            if(Cancelled()) return;
            double t = k * (double)FrameTime - startMs;
            if(t < 0 || t >= durMs) continue;
            /* StaticArrayIntent: one value per frame, last frame holds to the end */
            int frame = std::min((int)(t / FrameTime), nFrames - 1);

            if(frame != rendered)
            {
                rendered = frame;
                buffer.ClearBuffer();

                double intervalPosFactor = 100.0 / TimeSpanMs * (startMs + frame * (double)FrameTime);
                int yOffsetAdjust = (int)ScaleCurveToValue(yCurve.GetValue(intervalPosFactor),
                                                           bufHt / 2.0 + fpH / 2.0, -(bufHt / 2.0 + fpH / 2.0));
                int xOffsetAdjust = (int)ScaleCurveToValue(xCurve.GetValue(intervalPosFactor),
                                                           bufWi / 2.0 + fpW / 2.0, -(bufWi / 2.0 + fpW / 2.0));

                int yoffset = (int)(((double)(bufHt + fpH) / 2) + yOffsetAdjust - 1);
                int xoffset = (int)(xOffsetAdjust + ((double)bufWi - fpW) / 2);

                for(int x = 0; x < fpW; x++)
                {
                    for(int y = 0; y < fpH; y++)
                    {
                        QRgb p = fp.pixel(x, y);
                        Color fpColor(qAlpha(p), qRed(p), qGreen(p), qBlue(p));
                        if(level < 100)
                        {
                            HSV hsv = HSV::FromRGB(fpColor);
                            hsv.V = hsv.V * ((double)level / 100);
                            fpColor = hsv.ToRGB();
                        }
                        buffer.SetPixel(x + xoffset, yoffset - y, fpColor);
                    }
                }
            }

            for(size_t col = 0; col < pixelXY.size(); col++)
            {
                if(pixelXY[col].first < 0) continue;
                Put(k, (int)col, ToRgbValue(buffer.GetColorAt(pixelXY[col].first, pixelXY[col].second)));
            }
        }
    }
};

SEQ_REGISTER_EFFECT(FxLipSync, "LipSync", "LipSync", "Basic Lighting", 255, 160, 200,
                    "Incorporate lip sync files and data: shows mouth shapes from a static phoneme or a phoneme "
                    "mark collection, as lit face elements or pictures on a matrix.")

}
