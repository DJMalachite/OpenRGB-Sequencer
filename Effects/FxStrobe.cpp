/*---------------------------------------------------------*\
| FxStrobe.cpp                                              |
|                                                           |
|   Port of Vixen 3 VixenModules.Effect.Strobe: repeated    |
|   pulses (gradient + intensity curve) on a fixed or       |
|   curve-varied cycle time, or with cycle times taken      |
|   from a mark collection's labels or durations.           |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>

namespace Seq
{

namespace
{

enum StrobeSource
{
    SrcTimeInterval               = 0,
    SrcMarkCollection             = 1,
    SrcMarkCollectionLabelDuration = 2
};

enum StrobeMode
{
    ModeSimple   = 0,
    ModeAdvanced = 1
};

struct StrobeClass
{
    int     CycleTime = 0;
    double  StartTime = 0;
};

const MarkCollection* ResolveStrobeMarks(const RenderContext& ctx, const std::string& id)
{
    const MarkCollection* mc = ctx.FindMarks(id);
    if(!mc && !ctx.marks.empty()) mc = &ctx.marks.front();      /* AllowsFirstCollectionFallback */
    return mc;
}

/* IMarkCollection.MarksInclusiveOfTime */
std::vector<Mark> StrobeMarksInclusive(const MarkCollection& mc, double start, double end)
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

/* Int32.TryParse (NumberStyles.Integer) with Vixen's 150 ms fallback */
int GetMarkLabelValue(const std::string& label)
{
    size_t b = 0, e = label.size();
    while(b < e && std::isspace((unsigned char)label[b])) b++;
    while(e > b && std::isspace((unsigned char)label[e - 1])) e--;
    std::string t = label.substr(b, e - b);
    if(t.empty()) return 150;
    size_t i = 0;
    bool neg = false;
    if(t[0] == '+' || t[0] == '-') { neg = t[0] == '-'; i = 1; }
    if(i >= t.size()) return 150;
    long long v = 0;
    for(; i < t.size(); i++)
    {
        if(!std::isdigit((unsigned char)t[i])) return 150;
        v = v * 10 + (t[i] - '0');
        if(v > (long long)INT_MAX + 1) return 150;
    }
    if(neg) v = -v;
    if(v > INT_MAX || v < INT_MIN) return 150;
    return (int)v;
}

}

class FxStrobe : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        /*-------------------------------------------------*\
        | Configuration                                     |
        \*-------------------------------------------------*/
        s.Enum("StrobeSource", "Timing Source", "Configuration", SrcTimeInterval,
               {"Time Interval", "Mark Collection - Label Value", "Mark Collection - Label Duration"}).description =
            "Selects what source is used to determine change.";

        PropDesc& mc = s.MarkCollection("MarkCollectionId", "Mark Collection", "Configuration");
        mc.description = "The mark collection to adjust the strobe cycle time based on mark label value or label duration. "
                         "When mark collection label value is selected the label must have a value or a default of 150ms will be used.";
        mc.visible = [](const PropertyBag& b) { return b.I("StrobeSource") != SrcTimeInterval; };

        PropDesc& ct = s.Int("CycleTime", "Cycle Time", "Configuration", 150, 0, 10000);
        ct.description = "The amount of time in milliseconds for one complete on and off cycle.";
        ct.visible = [](const PropertyBag& b) { return b.I("StrobeSource") == SrcTimeInterval; };

        s.Enum("StrobeMode", "Strobe Mode", "Configuration", ModeSimple, {"Simple", "Advanced"}).description =
            "Enables Simple or Advanced strobe control.";

        PropDesc& cv = s.CurveP("CycleVariationCurve", "Cycle Variation", "Configuration", Curve(100.0));
        cv.description = "Alters the cycle time as a percentage of the Cycle Time parameter above. "
                         "Used to vary the strobe speed over time.";
        cv.visible = [](const PropertyBag& b) { return b.I("StrobeMode") == ModeAdvanced && b.I("StrobeSource") == SrcTimeInterval; };

        PropDesc& ot = s.CurveP("OnTimeCurve", "On Time", "Configuration", Curve(50.0));
        ot.description = "The percentage of each on/off cycle that the effect is on.";
        ot.visible = [](const PropertyBag& b) { return b.I("StrobeMode") == ModeAdvanced; };

        /*-------------------------------------------------*\
        | Pulse                                             |
        \*-------------------------------------------------*/
        s.Gradient("Colors", "Colour Gradient", "Pulse", ColorGradient(Colors::White)).description = "Gradient";
        s.CurveP("IntensityCurve", "Intensity", "Pulse", Curve({{0.0, 0.0}, {50.0, 100.0}, {100.0, 0.0}})).description = "Intensity";
    }

protected:
    void DoRender() override
    {
        int source    = P->I("StrobeSource");
        int mode      = P->I("StrobeMode");
        cycleTime     = P->I("CycleTime");
        cycleVariation = &P->Cv("CycleVariationCurve");
        const Curve& onTimeCurve = P->Cv("OnTimeCurve");
        const Curve& intensity   = P->Cv("IntensityCurve");
        const ColorGradient& colors = P->G("Colors");

        std::vector<StrobeClass> strobe;
        double startTime   = 0;
        double intervalPos = GetEffectTimeIntervalPositionMs(startTime) * 100;
        double interval;
        size_t i = 0;

        if(source != SrcTimeInterval)
        {
            if(!SetupMarks(source, strobe) || strobe.empty()) return;
            interval = strobe[i].CycleTime;
        }
        else
        {
            interval = mode == ModeSimple ? cycleTime : CalculateInterval(intervalPos);
        }

        double intervalTime = interval;
        double onDuration   = interval * (mode == ModeSimple ? 0.5 : onTimeCurve.GetValue(intervalPos) / 100);

        /* Continue until the intent start time is >= effect duration */
        do
        {
            if(Cancelled()) return;

            /* Adjust onDuration if the intent end time passes the next mark's start */
            if(source != SrcTimeInterval && onDuration + startTime > strobe[i + 1].StartTime)
            {
                onDuration = (strobe[i + 1].StartTime - 1 - startTime) / 2;
            }

            /* One pulse per leaf; the leaves of the target are exactly Vixen's render nodes */
            double dur = onDuration - 1;
            if(dur > 0)
            {
                for(const NodeId& t : TargetNodes) AddPulse(t, startTime, dur, intensity, colors);
            }

            /*---------------------------------------------*\
            | Vixen would loop forever on a zero interval;  |
            | step at least 1 ms.                           |
            \*---------------------------------------------*/
            startTime   = startTime + std::max(intervalTime, 1.0);
            intervalPos = GetEffectTimeIntervalPositionMs(startTime) * 100;

            /* Get next interval */
            if(source != SrcTimeInterval)
            {
                if(strobe[i + 1].StartTime < startTime)
                {
                    i++;
                    startTime = strobe[i].StartTime;
                    if(i > strobe.size() - 1) break;
                }
                if(i + 1 >= strobe.size()) break;      /* Vixen would index past the end */
                interval = strobe[i].CycleTime;
            }
            else
            {
                interval = mode == ModeSimple ? cycleTime : CalculateInterval(intervalPos);
            }

            onDuration   = interval * (mode == ModeSimple ? 0.5 : onTimeCurve.GetValue(intervalPos) / 100);
            intervalTime = interval;
        } while(startTime < TimeSpanMs);
    }

private:
    int             cycleTime = 150;
    const Curve*    cycleVariation = nullptr;

    double CalculateInterval(double intervalPosFactor) const
    {
        double value = (int)ScaleCurveToValue(cycleVariation->GetValue(intervalPosFactor), cycleTime, 1);
        if(value < 1) value = 1;
        return value;
    }

    bool SetupMarks(int source, std::vector<StrobeClass>& strobe) const
    {
        const MarkCollection* mc = ResolveStrobeMarks(*Ctx, P->S("MarkCollectionId"));
        if(!mc) return false;

        double effStart = Ctx->startMs;
        std::vector<Mark> marks = StrobeMarksInclusive(*mc, effStart, effStart + TimeSpanMs);

        auto cycleOf = [&](const Mark& m)
        {
            return source == SrcMarkCollectionLabelDuration ? (int)m.durationMs : GetMarkLabelValue(m.text);
        };

        bool firstMark = true;
        for(const Mark& m : marks)
        {
            if(firstMark && m.startMs > effStart)
            {
                strobe.push_back({cycleOf(m), 0.0});
                firstMark = false;
            }

            if(m.startMs < effStart) continue;
            strobe.push_back({cycleOf(m), m.startMs - effStart});
            firstMark = false;
        }

        if(!strobe.empty())
        {
            strobe.push_back({strobe.back().CycleTime, TimeSpanMs});
        }
        return true;
    }
};

SEQ_REGISTER_EFFECT(FxStrobe, "Strobe", "Strobe", "Basic Lighting", 240, 240, 255,
                    "Sets the target elements to a strobe output level and/or colour.")

}
