/*---------------------------------------------------------*\
| Set Level and Pulse                                       |
|   Ported from Vixen 3 SetLevel and Pulse modules.         |
\*---------------------------------------------------------*/

#include "EffectBase.h"

namespace Seq
{

class SetLevelEffect : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        s.ColorP("Color", "Color", "Color", Colors::White);
        s.Double("Level", "Intensity", "Brightness", 100.0, 0.0, 100.0, 0).description = "Percentage brightness";
    }

protected:
    void DoRender() override
    {
        double level = P->D("Level") / 100.0;
        Color  c     = P->C("Color");
        if(level <= 0) return;
        for(const NodeId& node : TargetNodes)
        {
            AddIntent(node, 0, TimeSpanMs, c, c, level, level);
        }
    }
};

class PulseEffect : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        s.CurveP("LevelCurve", "Brightness", "Brightness", Curve());
        s.Gradient("ColorGradient", "Color", "Color", ColorGradient(Colors::White));
    }

protected:
    void DoRender() override
    {
        const Curve& level = P->Cv("LevelCurve");
        const ColorGradient& grad = P->G("ColorGradient");
        for(const NodeId& node : TargetNodes)
        {
            for(const NodeId& leaf : Tree->LeafNodes(node))
            {
                AddPulse(leaf, 0, TimeSpanMs, level, grad);
            }
        }
    }
};

SEQ_REGISTER_EFFECT(SetLevelEffect, "SetLevel", "Set Level", "Basic Lighting", 230, 230, 230,
                    "Holds every light at one colour and brightness.")
SEQ_REGISTER_EFFECT(PulseEffect, "Pulse", "Pulse", "Basic Lighting", 255, 200, 120,
                    "Brightness follows a curve while the colour follows a gradient over time.")

}
