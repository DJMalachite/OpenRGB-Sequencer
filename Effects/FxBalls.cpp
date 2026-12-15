/*---------------------------------------------------------*\
| Balls                                                     |
|   Ported from Vixen 3 Balls module (Geoff Armstrong).     |
|   Copyright Vixen Team, BSD-style licence; see            |
|   THIRD_PARTY_NOTICES.md.                                 |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>

namespace Seq
{

namespace
{

enum class BallType { Bounce = 0, Wrap = 1 };
enum class BallFill { Fade = 0, Empty = 1, Solid = 2, Gradient = 3, Inverse = 4 };

struct BallClass
{
    double  LocationX  = 0;
    double  LocationY  = 0;
    double  VelocityX  = 0;
    double  VelocityY  = 0;
    int     ColorIndex = 0;
    double  Radius     = 0;
    int     BallGuid   = 0;
    int     MoveCount  = 0;
};

Curve BallsFlatCurve(double v)
{
    return Curve(std::vector<double>{0.0, 100.0}, std::vector<double>{v, v});
}

}

class FxBalls : public PixelEffect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        AddSetupProperties(s, StringOrientation::Vertical, true);

        auto fillIs = [](BallFill f) { return [f](const PropertyBag& b) { return b.I("BallFill") == (int)f; }; };

        s.Enum("BallType", "Type", "Configuration", (int)BallType::Bounce, {"Bounce", "Wrap"}).description =
            "Selects between Bounce and Wrap.";
        s.Enum("BallFill", "Fill", "Configuration", (int)BallFill::Fade, {"Fade", "Empty", "Solid", "Gradient", "Inverse"}).description =
            "Selects the type of fill for the balls.";
        PropDesc& sp = s.CurveP("CenterSpeedCurve", "Speed", "Configuration", BallsFlatCurve(20.0));
        sp.description = "Speed";
        sp.curveIsSpeed = true;
        s.CurveP("SpeedVariationCurve", "Speed Variation", "Configuration", BallsFlatCurve(5.0)).description =
            "Randomly adjust the Speed around the Speed level by the amount of variation.";
        s.CurveP("SizeCurve", "Size", "Configuration", BallsFlatCurve(30.0)).description = "Size of the Ball.";
        s.CurveP("BallCountCurve", "Ball Count", "Configuration", BallsFlatCurve(7.0)).description =
            "Controls the number of Balls displayed.";
        PropDesc& ew = s.CurveP("BallEdgeWidthCurve", "Width", "Configuration", BallsFlatCurve(1.0));
        ew.description = "Width of the individual empty balls.";
        ew.visible = fillIs(BallFill::Empty);
        PropDesc& rm = s.CurveP("RandomMaxCurve", "Random Time", "Configuration", BallsFlatCurve(50.0));
        rm.description = "Changes the Max time used to determine when the Ball direction is change.";
        rm.visible = [](const PropertyBag& b) { return b.B("RandomMovement"); };
        s.Bool("RandomMovement", "Random Movement", "Configuration", false).description =
            "Randomly changes the ball direction at random times.";
        s.Bool("RandomRadius", "Random Radius", "Configuration", false).description =
            "Creates random size balls up to the Radius value.";
        s.Bool("Collide", "Collide", "Configuration", false).description =
            "Change the ball direction when balls collide.";
        PropDesc& cc = s.Bool("ChangeCollideColor", "Collide Color", "Configuration", true);
        cc.description = "Change ball colour when balls collide.";
        cc.visible = [](const PropertyBag& b) { return b.B("Collide"); };

        PropDesc& col = s.GradientList("Colors", "Gradients", "Color",
            {ColorGradient(Colors::Red), ColorGradient(Colors::Lime), ColorGradient(Colors::Blue)});
        col.description = "Controls the colour of the effect.";
        col.visible = [](const PropertyBag& b) { return b.I("BallFill") != (int)BallFill::Inverse; };
        PropDesc& bg = s.Gradient("BackgroundColor", "BackGround Color", "Color", ColorGradient(Color(255, 255, 250, 250)));
        bg.description = "Changes Background colour.";
        bg.visible = fillIs(BallFill::Inverse);

        s.CurveP("LevelCurve", "Intensity", "Brightness", BallsFlatCurve(100.0)).description =
            "Controls the brightness of the effect.";
    }

protected:
    void SetupRender() override
    {
        type        = (BallType)P->I("BallType");
        fill        = (BallFill)P->I("BallFill");
        randomMove  = P->B("RandomMovement");
        randomRad   = P->B("RandomRadius");
        collide     = P->B("Collide");
        changeColor = P->B("ChangeCollideColor");
        colors      = P->GL("Colors");
        bufferWi    = BufferWi;
        bufferHt    = BufferHt;
        minBuffer   = std::min(bufferHt, bufferWi);
        maxBuffer   = std::max(bufferHt, bufferWi);
        balls.clear();
        balls.reserve(7);
        removeBalls.clear();
        nextGuid    = 1;
    }

    void CleanUpRender() override
    {
        balls.clear();
        removeBalls.clear();
    }

    void RenderEffect(int frame, PixelFrameBuffer& frameBuffer) override
    {
        intervalPos       = (float)GetEffectTimeIntervalPosition(frame);
        intervalPosFactor = intervalPos * 100;

        radius         = CalculateSize(intervalPosFactor);
        centerSpeed    = CalculateCenterSpeed(intervalPosFactor);
        speedVariation = CalculateSpeedVariation(intervalPosFactor);
        level          = P->Cv("LevelCurve").GetValue(intervalPosFactor) / 100;
        int maxRandomTime = CalculateRandomMax(intervalPosFactor);
        Color inverseBackColor = P->G("BackgroundColor").GetColorAt(intervalPos);

        double minSpeed = centerSpeed - (speedVariation / 2);
        double maxSpeed = centerSpeed + (speedVariation / 2);

        ballCount = CalculateBallCount(intervalPosFactor);

        /* Create new balls, including any added by the ball count curve */
        CreateBalls(minSpeed, maxSpeed, maxRandomTime);

        /* Update ball location, radius and speed */
        UpdateBalls(minSpeed, maxSpeed, maxRandomTime);

        /* Remove excess balls due to the ball count curve */
        RemoveBalls();

        for(int y = 0; y < bufferHt; y++)
        {
            for(int x = 0; x < bufferWi; x++)
            {
                CalculatePixel(x, y, frameBuffer, inverseBackColor);
            }
        }
    }

private:
    BallType                    type        = BallType::Bounce;
    BallFill                    fill        = BallFill::Fade;
    bool                        randomMove  = false;
    bool                        randomRad   = false;
    bool                        collide     = false;
    bool                        changeColor = true;
    std::vector<ColorGradient>  colors;

    std::vector<BallClass>      balls;
    std::vector<int>            removeBalls;    /* guids */
    int                         nextGuid    = 1;
    int                         ballCount   = 0;
    int                         minBuffer   = 0;
    int                         maxBuffer   = 0;
    float                       intervalPos = 0;
    double                      intervalPosFactor = 0;
    int                         radius      = 1;
    double                      centerSpeed = 0;
    double                      speedVariation = 0;
    double                      level       = 1;
    int                         bufferHt    = 0;
    int                         bufferWi    = 0;

    Color BallColor(int index, double pos) const
    {
        if(index < 0 || index >= (int)colors.size()) return Colors::Transparent;
        return colors[index].GetColorAt(pos);
    }

    void UpdateBalls(double minSpeed, double maxSpeed, int maxRandomTime)
    {
        for(size_t bi = 0; bi < balls.size(); bi++)
        {
            BallClass& ball = balls[bi];
            if(ballCount < (int)balls.size() - (int)removeBalls.size())
            {
                /* Only balls touching the grid edge are removed when the count drops */
                if(ball.LocationX + radius >= bufferWi - 1 || ball.LocationY + radius >= bufferHt - 1 ||
                   ball.LocationX - radius <= 1 || ball.LocationY + radius <= 1)
                {
                    removeBalls.push_back(ball.BallGuid);
                }
            }

            if(randomMove && ball.MoveCount == 0)
            {
                double speed = Rand.NextDouble() * (maxSpeed - minSpeed) + minSpeed;
                double vx = Rand.NextDouble() * speed;
                double vy = Rand.NextDouble() * speed;
                if(Rand.Next(0, 2) == 0) vx = -vx;
                if(Rand.Next(0, 2) == 0) vy = -vy;
                ball.VelocityX = vx;
                ball.VelocityY = vy;
                ball.MoveCount = Rand.Next(5, maxRandomTime);
            }
            else
            {
                /* Adjust ball speeds when the speed curves change */
                double prevSpeed = CalculateCenterSpeed(intervalPosFactor - 1);
                if(centerSpeed > prevSpeed || centerSpeed < prevSpeed)
                {
                    double ratio = CalculateCenterSpeed(intervalPosFactor) / prevSpeed;
                    ball.VelocityX *= ratio;
                    ball.VelocityY *= ratio;
                }

                double prevVar = CalculateSpeedVariation(intervalPosFactor - 1);
                if(speedVariation > prevVar || speedVariation < prevVar)
                {
                    double ratio = CalculateSpeedVariation(intervalPosFactor) / prevVar;
                    ball.VelocityX *= ratio;
                    ball.VelocityY *= ratio;
                }

                int previousBallSize = CalculateSize(intervalPosFactor - 1);
                if(radius > previousBallSize || radius < previousBallSize)
                {
                    double ratio = (double)CalculateSize(intervalPosFactor) / previousBallSize;
                    ball.Radius *= ratio;
                }
                ball.MoveCount--;
            }

            ball.LocationX = ball.LocationX + ball.VelocityX;
            ball.LocationY = ball.LocationY + ball.VelocityY;

            /* Reverse balls that are about to collide */
            if(collide)
            {
                for(size_t bj = 0; bj < balls.size(); bj++)
                {
                    BallClass& ball1 = balls[bj];
                    double maxRadius = std::max(ball.Radius, ball1.Radius);
                    if((ball1.LocationX + maxRadius >= ball.LocationX && ball1.LocationX - maxRadius < ball.LocationX &&
                        ball1.LocationY + maxRadius >= ball.LocationY && ball1.LocationY - maxRadius < ball.LocationY) &&
                       ball1.BallGuid != ball.BallGuid)
                    {
                        ball.VelocityX  = -ball.VelocityX;
                        ball.VelocityY  = -ball.VelocityY;
                        ball1.VelocityX = -ball1.VelocityX;
                        ball1.VelocityY = -ball1.VelocityY;
                        ball.LocationY  = ball.LocationY + ball.VelocityY;
                        ball.LocationX  = ball.LocationX + ball.VelocityX;
                        ball1.LocationY = ball1.LocationY + ball1.VelocityY;
                        ball1.LocationX = ball1.LocationX + ball1.VelocityX;

                        /* New colour on collision, never the same one again */
                        if(colors.size() > 1 && changeColor)
                        {
                            int colorIndex;
                            do
                            {
                                colorIndex = Rand.Next(0, (int)colors.size());
                            } while(ball.ColorIndex == colorIndex);
                            ball.ColorIndex = colorIndex;

                            do
                            {
                                colorIndex = Rand.Next(0, (int)colors.size());
                            } while(ball1.ColorIndex == colorIndex);
                            ball1.ColorIndex = colorIndex;
                        }
                        break;
                    }
                }
            }

            switch(type)
            {
                case BallType::Bounce:
                    if(ball.LocationX - ball.Radius < 0)
                    {
                        ball.LocationX = ball.Radius;
                        ball.VelocityX = -ball.VelocityX;
                    }
                    else if(ball.LocationX + ball.Radius >= bufferWi)
                    {
                        ball.LocationX = bufferWi - ball.Radius - 1;
                        ball.VelocityX = -ball.VelocityX;
                    }
                    if(ball.LocationY - ball.Radius < 0)
                    {
                        ball.LocationY = ball.Radius;
                        ball.VelocityY = -ball.VelocityY;
                    }
                    else if(ball.LocationY + ball.Radius >= bufferHt)
                    {
                        ball.LocationY = bufferHt - ball.Radius - 1;
                        ball.VelocityY = -ball.VelocityY;
                    }
                    break;

                case BallType::Wrap:
                    if(ball.LocationX + ball.Radius < 0)
                    {
                        ball.LocationX += bufferWi + (ball.Radius * 2);
                    }
                    if(ball.LocationY + ball.Radius < 0)
                    {
                        ball.LocationY += bufferHt + (ball.Radius * 2);
                    }
                    if(ball.LocationX - ball.Radius > bufferWi)
                    {
                        ball.LocationX -= bufferWi + (ball.Radius * 2);
                    }
                    if(ball.LocationY - ball.Radius > bufferHt)
                    {
                        ball.LocationY -= bufferHt + (ball.Radius * 2);
                    }
                    break;
            }
        }
    }

    void SetLevelled(PixelFrameBuffer& fb, int x, int y, const Color& c)
    {
        if(level < 1)
        {
            HSV hsv = HSV::FromRGB(c);
            hsv.V *= level;
            fb.SetPixel(x, y, hsv);
            return;
        }
        fb.SetPixel(x, y, c);
    }

    void CalculatePixel(int x, int y, PixelFrameBuffer& frameBuffer, const Color& inverseBackColor)
    {
        for(const BallClass& ball : balls)
        {
            /* Bounding box test first, as Vixen does, to save time */
            if(y <= ball.LocationY + ball.Radius + 1 && y >= ball.LocationY - ball.Radius &&
               x <= ball.LocationX + ball.Radius + 1 && x >= ball.LocationX - ball.Radius)
            {
                Point centre;
                centre.X = (int)BankersRound(ball.LocationX);
                centre.Y = (int)BankersRound(ball.LocationY);
                double distanceFromBallCenter = DistanceFromPoint(centre, x, y);

                double distance = distanceFromBallCenter > 1.4 && distanceFromBallCenter < 1.51
                    ? 2
                    : distanceFromBallCenter;

                switch(fill)
                {
                    case BallFill::Solid:
                        if(distance <= ball.Radius)
                        {
                            SetLevelled(frameBuffer, x, y, BallColor(ball.ColorIndex, intervalPos));
                            return;
                        }
                        break;
                    case BallFill::Empty:
                        if(distance >= ball.Radius - CalculateEdgeWidth(intervalPosFactor) && distance < ball.Radius)
                        {
                            SetLevelled(frameBuffer, x, y, BallColor(ball.ColorIndex, intervalPos));
                            return;
                        }
                        break;
                    case BallFill::Inverse:
                        if(distance <= ball.Radius)
                        {
                            frameBuffer.SetPixel(x, y, Colors::Black);
                            return;
                        }
                        break;
                    case BallFill::Fade:
                        if(distance <= ball.Radius * 0.9)
                        {
                            HSV hsv = HSV::FromRGB(BallColor(ball.ColorIndex, intervalPos));
                            hsv.V *= (1.0 - distance / ball.Radius) * level;
                            frameBuffer.SetPixel(x, y, hsv);
                            return;
                        }
                        break;
                    case BallFill::Gradient:
                        if(distance <= ball.Radius)
                        {
                            SetLevelled(frameBuffer, x, y, BallColor(ball.ColorIndex, distance / ball.Radius));
                            return;
                        }
                        break;
                }
            }
            /* Background colour where no ball has been drawn */
            if(fill == BallFill::Inverse) frameBuffer.SetPixel(x, y, inverseBackColor);
        }
    }

    void CreateBalls(double minSpeed, double maxSpeed, int maxRandomTime)
    {
        while(ballCount > (int)balls.size())
        {
            BallClass m;

            int r = randomRad ? Rand.Next(1, radius + 1) : radius;
            m.LocationX = bufferWi - r >= r ? Rand.Next(r, bufferWi - r) : Rand.Next(1, bufferWi);
            m.LocationY = bufferHt - r >= r ? Rand.Next(r, bufferHt - r) : Rand.Next(1, bufferHt);

            if(collide)
            {
                /* Do not add a ball where one already exists */
                for(const BallClass& ball : balls)
                {
                    if((m.LocationX >= ball.LocationX && m.LocationX - r < ball.LocationX) ||
                       (m.LocationY >= ball.LocationY && m.LocationY - r < ball.LocationY)) return;
                }
            }

            double speed = Rand.NextDouble() * (maxSpeed - minSpeed) + minSpeed;
            double vx = Rand.NextDouble() * speed;
            double vy = Rand.NextDouble() * speed;
            if(Rand.Next(0, 2) == 0) vx = -vx;
            if(Rand.Next(0, 2) == 0) vy = -vy;
            m.VelocityX  = vx;
            m.VelocityY  = vy;
            m.Radius     = r;
            m.BallGuid   = nextGuid++;
            m.ColorIndex = Rand.Next(0, (int)colors.size());
            m.MoveCount  = Rand.Next(5, maxRandomTime);
            balls.push_back(m);
        }
    }

    void RemoveBalls()
    {
        if(ballCount < (int)balls.size())
        {
            for(int guid : removeBalls)
            {
                auto it = std::find_if(balls.begin(), balls.end(), [guid](const BallClass& b) { return b.BallGuid == guid; });
                if(it != balls.end()) balls.erase(it);
            }
            removeBalls.clear();
        }
    }

    double CalculateCenterSpeed(double ipf) const
    {
        return ScaleCurveToValue(P->Cv("CenterSpeedCurve").GetValue(ipf), (double)maxBuffer / 10, 0) * FrameTime / 50.0;
    }

    double CalculateSpeedVariation(double ipf) const
    {
        return ScaleCurveToValue(P->Cv("SpeedVariationCurve").GetValue(ipf), (double)maxBuffer / 10, 0) * FrameTime / 50.0;
    }

    int CalculateSize(double ipf) const
    {
        int value = (int)ScaleCurveToValue(P->Cv("SizeCurve").GetValue(ipf), minBuffer / 2.0, 1);
        if(value < 1) value = 1;
        return value;
    }

    int CalculateEdgeWidth(double ipf) const
    {
        int value = (int)ScaleCurveToValue(P->Cv("BallEdgeWidthCurve").GetValue(ipf), 40, 1);
        if(value < 1) value = 1;
        return value;
    }

    int CalculateBallCount(double ipf) const
    {
        int value = (int)ScaleCurveToValue(P->Cv("BallCountCurve").GetValue(ipf), 100, 1);
        if(value < 1) value = 1;
        return value;
    }

    int CalculateRandomMax(double ipf) const
    {
        return (int)ScaleCurveToValue(P->Cv("RandomMaxCurve").GetValue(ipf), 40, 5);
    }
};

SEQ_REGISTER_EFFECT(FxBalls, "Balls", "Balls", "Pixel Lighting", 120, 200, 255,
                    "Adds bouncing or wrapping balls to the pixel elements.")

}
