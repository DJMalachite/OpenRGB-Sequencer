/*---------------------------------------------------------*\
| FxPicture.cpp                                             |
|                                                           |
|   Renders a picture (file, animated GIF or one of the     |
|   built-in tiles) onto a pixel grid, with movement,       |
|   scaling, recolouring and brightness options.            |
|                                                           |
|   Ported from Vixen 3 Picture module (Copyright Vixen     |
|   Team, BSD-style licence; see THIRD_PARTY_NOTICES.md).   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include "FxPictureTiles.h"

#include <QBuffer>
#include <QByteArray>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QString>

namespace Seq
{

namespace
{

enum class PicEffectType
{
    None = 0, Tiles, Left, Right, Up, Down, Upleft, Downleft, Upright, Downright,
    Peekaboo0, Peekaboo90, Peekaboo180, Peekaboo270, Wiggle, Resize
};

enum class PicColorEffect { None = 0, CustomColor, GreyScale };
enum class PicSource { File = 0, Embedded };

const std::vector<std::string>& PicTypeNames()
{
    static const std::vector<std::string> n = {
        "None", "Tiles", "Left", "Right", "Up", "Down", "Up & Left", "Down & Left", "Up & Right",
        "Down & Right", "Peekaboo 0", "Peekaboo 90", "Peekaboo 180", "Peekaboo 270", "Wiggle", "Resize"};
    return n;
}

/* Vixen's TilePictures enum minus the hidden legacy None entry */
const std::vector<std::string>& PicTileNames()
{
    static const std::vector<std::string> n = {
        "Blue Glow Dots", "Bubbles", "Checkers", "Rain", "Damask", "VintageDamask", "Diamonds",
        "Snowflakes1", "Snowflakes2", "Stripes1", "Stripes2", "TuttiFruitti"};
    return n;
}

constexpr int kTileCheckers = 2;   /* index in PicTileNames() */

/* Convert.ToInt32(double): round half to even */
int ToInt32(double v) { return (int)BankersRound(v); }

QImage ToArgb(const QImage& img)
{
    return img.format() == QImage::Format_ARGB32 ? img : img.convertToFormat(QImage::Format_ARGB32);
}

/* Graphics.DrawImage(image, 0, 0, w, h) into a new transparent bitmap */
QImage DrawScaled(const QImage& img, int w, int h)
{
    w = std::max(1, w);
    h = std::max(1, h);
    if(img.width() == w && img.height() == h) return ToArgb(img);
    return ToArgb(img.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
}

/* Picture.ScalePictureImage */
QImage ScalePictureImage(const QImage& image, int maxWidth, int maxHeight)
{
    double ratioX = (double)maxWidth / image.width();
    double ratioY = (double)maxHeight / image.height();
    double ratio  = std::min(ratioX, ratioY);
    int newWidth  = (int)(image.width() * ratio);
    int newHeight = (int)(image.height() * ratio);
    if(newHeight <= 0) newHeight = 1;
    if(newWidth <= 0) newWidth = 1;
    return DrawScaled(image, newWidth, newHeight);
}

/* Picture.ScaleImage */
QImage ScaleImage(const QImage& image, double scale)
{
    int maxWidth  = ToInt32(image.width() * scale);
    int maxHeight = ToInt32(image.height() * scale);
    double ratioX = (double)maxWidth / image.width();
    double ratioY = (double)maxHeight / image.height();
    double ratio  = std::min(ratioX, ratioY);
    int newWidth  = std::max(1, (int)(image.width() * ratio));
    int newHeight = std::max(1, (int)(image.height() * ratio));
    return DrawScaled(image, newWidth, newHeight);
}

/* Picture.ConvertToGrayScale: GDI+ colour matrix, alpha kept */
QImage ConvertToGrayScale(const QImage& src)
{
    QImage out = ToArgb(src).copy();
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

struct PictureFrame
{
    int     frame = 0;
    QImage  bitmap;
};

}

class FxPicture : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        auto typeIs = [](std::initializer_list<PicEffectType> types)
        {
            std::vector<int> t;
            for(PicEffectType e : types) t.push_back((int)e);
            return [t](const PropertyBag& b)
            {
                int v = b.I("Type");
                return std::find(t.begin(), t.end(), v) != t.end();
            };
        };

        /*-------------------------------------------------*\
        | Movement                                          |
        \*-------------------------------------------------*/
        s.Enum("Type", "Type", "Movement", (int)PicEffectType::None, PicTypeNames())
            .description = "Controls the type of movement.";

        PropDesc& dir = s.Int("Direction", "Direction", "Movement", 0, 0, 360);
        dir.description = "Direction based on angle.";
        dir.visible = typeIs({PicEffectType::Tiles});

        PropDesc& cs = s.Bool("CenterStop", "Center Stop", "Movement", false);
        cs.description = "Moves the image into view and stops it in the centre.";
        cs.visible = typeIs({PicEffectType::Up, PicEffectType::Down, PicEffectType::Left, PicEffectType::Right});

        PropDesc& sp = s.Int("Speed", "Iterations", "Movement", 1, 0, 20);
        sp.description = "Controls the number of times the pattern repeats over the timespan.";
        sp.visible = [](const PropertyBag& b) { return b.I("Type") != (int)PicEffectType::None; };

        /* Vixen shows GIF Iterations only once it has loaded a multi-frame image */
        PropDesc& gs = s.Int("GifSpeed", "GIF Iterations", "Movement", 1, 1, 20);
        gs.description = "Number of iterations for the GIF file.";
        gs.visible = [](const PropertyBag& b)
        {
            if(b.I("Source") != (int)PicSource::File) return false;
            return QFileInfo(QString::fromStdString(b.S("FileName"))).suffix().compare("gif", Qt::CaseInsensitive) == 0;
        };

        s.CurveP("XOffsetCurve", "X Offset", "Movement", Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{50.0, 50.0}))
            .description = "Can help to adjust the position of the effect. May not work in all cases.";
        s.CurveP("YOffsetCurve", "Y Offset", "Movement", Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{50.0, 50.0}))
            .description = "Can help to adjust the position of the effect. May not work in all cases.";

        PropDesc& sz = s.CurveP("SizingCurve", "Sizing", "Movement", Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{100.0, 100.0}));
        sz.description = "Size of the picture over time.";
        sz.visible = typeIs({PicEffectType::Resize});

        /*-------------------------------------------------*\
        | Config                                            |
        \*-------------------------------------------------*/
        s.Enum("Source", "Picture Source", "Config", (int)PicSource::Embedded, {"File", "Embedded"})
            .description = "Chooses whether the effect uses an image file you select or one of the built-in embedded picture patterns.";

        PropDesc& fn = s.File("FileName", "Filename", "Config",
                              "Images (*.png *.jpg *.jpeg *.bmp *.gif *.tif *.tiff);;All files (*.*)");
        fn.description = "The selected file name.";
        fn.visible = [](const PropertyBag& b) { return b.I("Source") == (int)PicSource::File; };

        PropDesc& tp = s.Enum("TilePictures", "Embedded Pictures", "Config", 0, PicTileNames());
        tp.description = "Selects the built-in picture pattern to render when Picture Source is set to Embedded.";
        tp.visible = [](const PropertyBag& b) { return b.I("Source") != (int)PicSource::File; };
        /* Picture.TilePictures setter: choosing Checkers switches to Custom Colour (once; it can be changed back) */
        tp.onChanged = [](PropertyBag& b, const PropValue&)
        {
            if(b.I("TilePictures") == kTileCheckers) b.Set("ColorEffect", (int)PicColorEffect::CustomColor);
        };

        s.Bool("StretchToGrid", "Stretch To Grid", "Config", false)
            .description = "Adjusts image dimensions to fit the grid size.";

        PropDesc& stg = s.Bool("ScaleToGrid", "Scale To Grid", "Config", true);
        stg.description = "Automatically sets the scaling to match the grid size.";
        stg.visible = [](const PropertyBag& b) { return !b.B("StretchToGrid"); };

        PropDesc& sc = s.Int("ScalePercent", "Scale", "Config", 50, 1, 100);
        sc.description = "Controls the percent of the scaling to reduce the size of large images to fit.";
        sc.visible = [](const PropertyBag& b) { return !b.B("ScaleToGrid") && !b.B("StretchToGrid"); };

        PropDesc& mr = s.Int("MovementRate", "Movement Rate", "Config", 4, 1, 100);
        mr.description = "Rate of the sideways movement for the diagonal movement types.";
        mr.visible = typeIs({PicEffectType::Downleft, PicEffectType::Downright, PicEffectType::Upleft, PicEffectType::Upright});

        /*-------------------------------------------------*\
        | Effect Colour                                     |
        \*-------------------------------------------------*/
        s.Enum("ColorEffect", "Colour Effect", "Effect Colour", (int)PicColorEffect::None, {"None", "Custom Colour", "GreyScale"})
            .description = "None keeps the original colours, Custom Colour recolours the picture using the selected gradient while "
                           "preserving brightness, and GreyScale converts the image to greyscale.";

        PropDesc& cg = s.Gradient("Colors", "Colour Gradient", "Effect Colour", ColorGradient(Colors::DodgerBlue));
        cg.description = "Controls the colour of the effect.";
        cg.visible = [](const PropertyBag& b) { return b.I("ColorEffect") == (int)PicColorEffect::CustomColor; };

        /*-------------------------------------------------*\
        | Brightness                                        |
        \*-------------------------------------------------*/
        s.CurveP("LevelCurve", "Brightness", "Brightness", Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{100.0, 100.0}))
            .description = "Controls the brightness of the effect.";
        s.CurveP("IncreaseBrightnessCurve", "Increase Brightness", "Brightness", Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{0.0, 0.0}))
            .description = "Adjusts the picture brightness over the effect duration. Higher values boost the image brightness, "
                           "while the Brightness setting still controls the final output level.";

        AddSetupProperties(s, StringOrientation::Vertical, true);
    }

protected:
    /*-----------------------------------------------------*\
    | Setup: load the image (all GIF frames) and pre-scale   |
    \*-----------------------------------------------------*/
    void SetupRender() override
    {
        pictures.clear();
        fp = QImage();
        hasFp = false;

        type        = (PicEffectType)P->I("Type");
        colorEffect = (PicColorEffect)P->I("ColorEffect");
        source      = (PicSource)P->I("Source");
        speedIt     = P->I("Speed");
        gifSpeed    = P->I("GifSpeed");
        direction   = P->I("Direction");
        movementRate = P->I("MovementRate");
        centerStop  = P->B("CenterStop");


        std::vector<QImage> frames;
        const std::string& fileName = P->S("FileName");
        if(!fileName.empty() && source == PicSource::File)
        {
            QImageReader reader(QString::fromStdString(fileName));
            ReadAll(reader, frames);
        }
        else if(source == PicSource::Embedded)
        {
            int idx = std::clamp(P->I("TilePictures"), 0, (int)PicTileNames().size() - 1) + 1;
            QByteArray bytes = QByteArray::fromRawData(reinterpret_cast<const char*>(kPictureTiles[idx].data),
                                                       (qsizetype)kPictureTiles[idx].size);
            QBuffer buf(&bytes);
            buf.open(QIODevice::ReadOnly);
            QImageReader reader(&buf, "png");
            ReadAll(reader, frames);
        }

        if(!frames.empty())
        {
            frameCount = (int)frames.size();
            bool stretch = P->B("StretchToGrid");
            bool scaleToGrid = P->B("ScaleToGrid");
            double scalePct = P->I("ScalePercent");

            int currentImage = -1;
            int nFrames = GetNumberFrames();
            for(int i = 0; i < nFrames; i++)
            {
                PictureFrame pic;
                CalculateImageNumberByPosition(std::fmod(GetEffectTimeIntervalPosition(i) * gifSpeed, 1.0));
                if(currentGifImageNum > currentImage)
                {
                    const QImage& image = frames[std::clamp((int)currentGifImageNum, 0, frameCount - 1)];

                    if(stretch)
                    {
                        pic.bitmap = DrawScaled(image, BufferWi, BufferHt);
                    }
                    else
                    {
                        pic.bitmap = scaleToGrid ? ScalePictureImage(image, BufferWi, BufferHt)
                                                 : ScaleImage(image, scalePct / 100);
                    }

                    if(colorEffect == PicColorEffect::GreyScale)
                    {
                        pic.bitmap = ConvertToGrayScale(pic.bitmap);
                    }
                    pic.frame = i;
                    pictures.push_back(pic);
                }
                currentImage = (int)currentGifImageNum;
                if(frameCount == 1) break;
            }
        }
        movementX = 0.0;
        movementY = 0.0;
        position  = 0.0;
    }

    void CleanUpRender() override
    {
        fp = QImage();
        hasFp = false;
        pictures.clear();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        double intervalPosFactor, level, adjustedBrightness;
        InitFrameData(frame, intervalPosFactor, level, adjustedBrightness);
        InitialRender(frame, intervalPosFactor);
        if(!hasFp) return;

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
                    CalculatePixel(x, y, frameBuffer, frame, level, adjustedBrightness, bufferHt, bufferWi);
                }
            }
        }
        else
        {
            for(int x = 0; x < imageWi; x++)
            {
                for(int y = 0; y < imageHt; y++)
                {
                    CalculatePixel(x, y, frameBuffer, frame, level, adjustedBrightness, bufferHt, bufferWi);
                }
            }
        }
    }

private:
    static void ReadAll(QImageReader& reader, std::vector<QImage>& frames)
    {
        reader.setAutoTransform(false);
        bool animated = reader.supportsAnimation();
        /* GDI+ GetFrameCount: bound the loop by the reported count (or a safety cap) */
        int count = reader.imageCount();
        int limit = count > 0 ? count : 10000;
        while((int)frames.size() < limit)
        {
            QImage img;
            if(!reader.read(&img) || img.isNull()) break;
            frames.push_back(ToArgb(img));
            if(!animated) break;
        }
    }

    void InitFrameData(int frame, double& intervalPosFactor, double& level, double& adjustedBrightness) const
    {
        double intervalPos = GetEffectTimeIntervalPosition(frame);
        intervalPosFactor  = intervalPos * 100;
        level              = P->Cv("LevelCurve").GetValue(intervalPosFactor) / 100;
        adjustedBrightness = ScaleCurveToValue(P->Cv("IncreaseBrightnessCurve").GetValue(intervalPosFactor), 100, 10) / 10;
    }

    void InitialRender(int frame, double intervalPosFactor)
    {
        if(!hasFp && pictures.empty()) return;

        int dir = 360 - direction;

        if(type != PicEffectType::Tiles && type != PicEffectType::None)
        {
            position = std::fmod(GetEffectTimeIntervalPosition(frame) * speedIt, 1.0);
        }
        else if(frame == 0)
        {
            position = std::fmod(GetEffectTimeIntervalPosition(frame + 1) * speedIt, 1.0);
        }

        if(!pictures.empty())
        {
            if(type == PicEffectType::Resize && pictures.size() == 1)
            {
                fp = ScaleImage(pictures[0].bitmap, CalculateSizing(GetEffectTimeIntervalPosition(frame) * 100));
                hasFp = true;
            }
            else
            {
                for(size_t i = 0; i < pictures.size(); i++)
                {
                    if(frame >= pictures[i].frame)
                    {
                        if(type == PicEffectType::Resize)
                            fp = ScaleImage(pictures[i].bitmap, CalculateSizing(GetEffectTimeIntervalPosition(frame) * 100));
                        else
                            fp = pictures[i].bitmap;
                        hasFp = true;
                        pictures.erase(pictures.begin() + i);
                        break;
                    }
                }
            }
        }
        if(!hasFp) return;

        imageWidth  = fp.width();
        imageHeight = fp.height();
        double deltaX = 0;
        double deltaY = 0;
        double angleOffset;

        if(dir > 45 && dir <= 90)         angleOffset = -(dir - 90);
        else if(dir > 90 && dir <= 135)   angleOffset = dir - 90;
        else if(dir > 135 && dir <= 180)  angleOffset = -(dir - 180);
        else if(dir > 180 && dir <= 225)  angleOffset = dir - 180;
        else if(dir > 225 && dir <= 270)  angleOffset = -(dir - 270);
        else if(dir > 270 && dir <= 315)  angleOffset = dir - 270;
        else if(dir > 315 && dir <= 360)  angleOffset = -(dir - 360);
        else                              angleOffset = dir;

        double imageSpeed = position * (imageWidth / std::cos((PI / 180) * angleOffset));

        /* Moving left and right */
        if(dir > 0 && dir <= 90)          deltaX = ((double)dir / 90) * imageSpeed;
        else if(dir > 90 && dir <= 180)   deltaX = ((double)std::abs(dir - 180) / 90) * imageSpeed;
        else if(dir > 180 && dir <= 270)  deltaX = -1 * (((double)std::abs(dir - 180) / 90) * imageSpeed);
        else if(dir > 270 && dir <= 360)  deltaX = -1 * (((double)std::abs(dir - 360) / 90) * imageSpeed);

        /* Moving up and down */
        if(dir >= 0 && dir <= 90)         deltaY = ((double)std::abs(dir - 90) / 90) * imageSpeed;
        else if(dir > 90 && dir <= 180)   deltaY = -1 * (((double)std::abs(dir - 90) / 90) * imageSpeed);
        else if(dir > 180 && dir <= 270)  deltaY = -1 * (((double)std::abs(dir - 270) / 90) * imageSpeed);
        else if(dir > 270 && dir <= 360)  deltaY = ((double)std::abs(270 - dir) / 90) * imageSpeed;

        movementX += deltaX;
        movementY += deltaY;

        yoffset    = ((BufferHt + imageHeight) / 2) - 1;    /* zero based and inverting y */
        xoffset    = (imageWidth - BufferWi) / 2;
        xOffsetAdj = CalculateXOffset(intervalPosFactor) * BufferWi / 100;
        yOffsetAdj = CalculateYOffset(intervalPosFactor) * BufferHt / 100;
        imageHt    = imageHeight;
        imageWi    = imageWidth;

        bool locations = Positioning == TargetPositioning::Locations;
        switch(type)
        {
            case PicEffectType::Peekaboo0:
            case PicEffectType::Peekaboo180:
                yoffset = -(BufferHt) + (int)((BufferHt + 5) * position * 2);
                if(yoffset > 10)        yoffset = -yoffset + 10;    /* reverse direction */
                else if(yoffset >= -1)  yoffset = -1;               /* pause in middle   */
                break;
            case PicEffectType::Wiggle:
                if(position >= 0.5) xoffset += (int)(imageWi * ((1.0 - position) * 2.0 - 0.5));
                else                xoffset += (int)(imageWi * (position * 2.0 - 0.5));
                break;
            case PicEffectType::Peekaboo90:
            case PicEffectType::Peekaboo270:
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
            case PicEffectType::Tiles:
                imageHt = BufferHt;
                imageWi = BufferWi;
                break;
            default:
                break;
        }
    }

    int CalculatePosition(int bufferLength, int imageLength) const
    {
        int xPosition = (int)(position * (imageLength + bufferLength));
        if(centerStop)
        {
            int centerOfFrameBuffer = bufferLength - (bufferLength - imageLength) / 2;
            if(xPosition > centerOfFrameBuffer) xPosition = centerOfFrameBuffer;
        }
        return xPosition;
    }

    int CalculateXPosition(int bufferWi) const { return CalculatePosition(bufferWi, imageWi); }
    int CalculateYPosition(int bufferHt) const { return CalculatePosition(bufferHt, imageHt); }

    void CalculatePixel(int x, int y, PixelFrameBuffer& frameBuffer, int frame, double level, double adjustedBrightness,
                        int bufferHt, int bufferWi)
    {
        int yCoord = y;
        int xCoord = x;
        const int speedFactor = 4;
        int state = movementRate * frame;
        int locationY = 0;
        int locationX = 0;
        bool locations = Positioning == TargetPositioning::Locations;

        Color fpColor = Colors::Empty;

        if(!locations)
        {
            if(type != PicEffectType::Tiles)
            {
                fpColor = CustomColor(frame, level, PixelAt(fp, x, y), adjustedBrightness);
            }
        }

        switch(type)
        {
            case PicEffectType::Resize:
                if(locations)
                {
                    locationY = yoffset - y + yOffsetAdj;
                    locationX = x + xoffset - xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord - xoffset + xOffsetAdj, yoffset - yCoord + yOffsetAdj, fpColor);
                return;
            case PicEffectType::Peekaboo0:
                if(locations)
                {
                    locationY = bufferHt + yoffset - y + yOffsetAdj;
                    locationX = x + xoffset - xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord - xoffset + xOffsetAdj, bufferHt + yoffset - yCoord + yOffsetAdj, fpColor);
                return;
            case PicEffectType::Wiggle:
                if(locations)
                {
                    locationY = yoffset - y + yOffsetAdj;
                    locationX = x - xoffset - xOffsetAdj - bufferWi + imageWi;
                    break;
                }
                frameBuffer.SetPixel(xCoord + xoffset + xOffsetAdj + bufferWi - imageWi, yoffset - yCoord + yOffsetAdj, fpColor);
                return;
            case PicEffectType::Peekaboo90:
                if(locations)
                {
                    locationY = xoffset + bufferWi - x - xOffsetAdj;
                    locationX = bufferHt - y - yOffsetAdj - yoffset;
                    break;
                }
                frameBuffer.SetPixel(bufferWi + xoffset - yCoord + xOffsetAdj, bufferHt - xCoord - yoffset + yOffsetAdj, fpColor);
                return;
            case PicEffectType::Peekaboo180:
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
            case PicEffectType::Peekaboo270:
                if(locations)
                {
                    locationY = xoffset + x - xOffsetAdj;
                    locationX = y - yOffsetAdj - yoffset;
                    break;
                }
                frameBuffer.SetPixel(yCoord - xoffset + xOffsetAdj, bufferHt + yoffset - (bufferHt - xCoord) + yOffsetAdj, fpColor);
                return;
            case PicEffectType::Left:
            {
                int movementX = CalculateXPosition(bufferWi);
                if(locations)
                {
                    locationY = yoffset - y + yOffsetAdj;
                    locationX = ((x - bufferWi) + movementX) + xOffsetAdj;
                    break;
                }
                int leftX = xCoord + (bufferWi - movementX);
                frameBuffer.SetPixel(leftX + xOffsetAdj, yoffset - y + yOffsetAdj, fpColor);
                return;
            }
            case PicEffectType::Right:
            {
                int movementX = CalculateXPosition(bufferWi);
                if(locations)
                {
                    locationY = yoffset - y + yOffsetAdj;
                    locationX = ((x + imageWi) - movementX) + xOffsetAdj;
                    break;
                }
                int rightX = xCoord + -imageWi + movementX;
                frameBuffer.SetPixel(rightX + xOffsetAdj, yoffset - yCoord + yOffsetAdj, fpColor);
                return;
            }
            case PicEffectType::Up:
            {
                int movementY = CalculateYPosition(bufferHt);
                if(locations)
                {
                    locationY = movementY - y + yOffsetAdj;
                    locationX = x + xoffset - xOffsetAdj;
                    break;
                }
                int upY = movementY - y;
                frameBuffer.SetPixel(xCoord - xoffset + xOffsetAdj, upY + yOffsetAdj, fpColor);
                return;
            }
            case PicEffectType::Down:
            {
                int movementY = CalculateYPosition(bufferHt);
                if(locations)
                {
                    locationY = ((bufferHt + imageHt - 1) - movementY - y) + yOffsetAdj;
                    locationX = x + xoffset - xOffsetAdj;
                    break;
                }
                int downY = (bufferHt + imageHt - 1) - movementY - yCoord;
                frameBuffer.SetPixel(x - xoffset + xOffsetAdj, downY + yOffsetAdj, fpColor);
                return;
            }
            case PicEffectType::Upleft:
            {
                int m = (state % ((imageWi + bufferWi) * speedFactor)) / speedFactor;
                if(locations)
                {
                    locationY = ((int)((imageHt + bufferHt) * position) - y) + yOffsetAdj;
                    locationX = (x - bufferWi + m) + xOffsetAdj;
                    break;
                }
                int upLeftY = (int)((imageHt + bufferHt) * position) - yCoord;
                frameBuffer.SetPixel(xCoord + bufferWi - m + xOffsetAdj, upLeftY + yOffsetAdj, fpColor);
                return;
            }
            case PicEffectType::Downleft:
            {
                int m = (state % ((imageWi + bufferWi) * speedFactor)) / speedFactor;
                if(locations)
                {
                    locationY = ((bufferHt + imageHt - 1) - (int)((imageHt + bufferHt) * position) - y) + yOffsetAdj;
                    locationX = (x - bufferWi + m) + xOffsetAdj;
                    break;
                }
                int downLeftY = bufferHt + imageHt - (int)((imageHt + bufferHt) * position) - yCoord;
                frameBuffer.SetPixel(xCoord + bufferWi - m + xOffsetAdj, downLeftY + yOffsetAdj, fpColor);
                return;
            }
            case PicEffectType::Upright:
            {
                int m = (state % ((imageWi + bufferWi) * speedFactor)) / speedFactor;
                if(locations)
                {
                    locationY = ((int)((imageHt + bufferHt) * position) - y) + yOffsetAdj;
                    locationX = (x + imageWi - m) + xOffsetAdj;
                    break;
                }
                int upRightY = (int)((imageHt + bufferHt) * position) - yCoord;
                frameBuffer.SetPixel(xCoord + m - imageWi + xOffsetAdj, upRightY + yOffsetAdj, fpColor);
                return;
            }
            case PicEffectType::Downright:
            {
                int m = (state % ((imageWi + bufferWi) * speedFactor)) / speedFactor;
                if(locations)
                {
                    locationY = ((bufferHt + imageHt - 1) - (int)((imageHt + bufferHt) * position) - y) + yOffsetAdj;
                    locationX = (x + imageWi - m) + xOffsetAdj;
                    break;
                }
                int downRightY = bufferHt + imageHt - (int)((imageHt + bufferHt) * position) - yCoord;
                frameBuffer.SetPixel(xCoord + m - imageWi + xOffsetAdj, downRightY + yOffsetAdj, fpColor);
                return;
            }
            case PicEffectType::None:
                if(locations)
                {
                    locationY = yoffset - y + yOffsetAdj;
                    locationX = x + xoffset - xOffsetAdj;
                    break;
                }
                frameBuffer.SetPixel(xCoord - xoffset + xOffsetAdj, yoffset - yCoord + yOffsetAdj, fpColor);
                return;
            case PicEffectType::Tiles:
                locationX = x + ToInt32(movementX) - (xOffsetAdj * bufferWi / 100);
                locationY = (bufferHt - y) + ToInt32(movementY) + (yOffsetAdj * bufferHt / 100);

                if(locationX >= 0) locationX = locationX % imageWidth;
                else               locationX = (locationX % imageWidth) + imageWidth - 1;

                if(locationY >= 0) locationY = locationY % imageHeight;
                else               locationY = (locationY % imageHeight) + imageHeight - 1;
                break;
        }

        /* Only reached for Locations and/or Tiles */
        if(locationX < fp.width() && locationY < fp.height() && locationX >= 0 && locationY >= 0)
        {
            fpColor = CustomColor(frame, level, PixelAt(fp, locationX, locationY), adjustedBrightness);
            frameBuffer.SetPixel(xCoord, yCoord, fpColor);
        }
    }

    int CalculateXOffset(double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(P->Cv("XOffsetCurve").GetValue(intervalPos), 100, -100));
    }

    int CalculateYOffset(double intervalPos) const
    {
        return (int)BankersRound(ScaleCurveToValue(P->Cv("YOffsetCurve").GetValue(intervalPos), 100, -100));
    }

    double CalculateSizing(double intervalPos) const
    {
        return ScaleCurveToValue(P->Cv("SizingCurve").GetValue(intervalPos), 100, 0) / 100;
    }

    Color CustomColor(int frame, double level, Color fpColor, double adjustedBrightness) const
    {
        if(colorEffect == PicColorEffect::CustomColor)
        {
            Color newColor = P->G("Colors").GetColorAt((GetEffectTimeIntervalPosition(frame) * 100) / 100);
            double hsvLevel = ToInt32(fpColor.GetBrightness() * 255);
            HSV hsv = HSV::FromRGB(newColor);
            hsv.V = hsvLevel / 100;
            fpColor = hsv.ToRGB();
        }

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

    void CalculateImageNumberByPosition(double pos)
    {
        currentGifImageNum = BankersRound(pos * (frameCount - 1));
    }

    /* settings */
    PicEffectType   type        = PicEffectType::None;
    PicColorEffect  colorEffect = PicColorEffect::None;
    PicSource       source      = PicSource::Embedded;
    int             speedIt     = 1;
    int             gifSpeed    = 1;
    int             direction   = 0;
    int             movementRate = 4;
    bool            centerStop  = false;

    /* render state */
    std::vector<PictureFrame> pictures;
    QImage  fp;
    bool    hasFp = false;
    double  currentGifImageNum = 0;
    int     frameCount = 0;
    double  movementX = 0;
    double  movementY = 0;
    double  position = 0;
    int     xOffsetAdj = 0;
    int     yOffsetAdj = 0;
    int     imageWidth = 0;
    int     imageHeight = 0;
    int     imageHt = 0;
    int     imageWi = 0;
    int     xoffset = 0;
    int     yoffset = 0;
};

SEQ_REGISTER_EFFECT(FxPicture, "Picture", "Picture", "Pixel Lighting", 255, 170, 90,
                    "Applies an effect based on a picture (or animated GIF) to pixel elements.")

}
