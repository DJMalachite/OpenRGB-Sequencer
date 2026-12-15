/*---------------------------------------------------------*\
| FxCandle.cpp                                              |
|                                                           |
|   Port of Vixen 3 VixenModules.Effect.Candle (Candle      |
|   Flicker): each group of elements random-walks its       |
|   brightness between a minimum and maximum, changing a    |
|   set number of times per second.                         |
|                                                           |
|   Ported from Vixen 3 (Copyright Vixen Team, BSD-style    |
|   licence; see THIRD_PARTY_NOTICES.md).                   |
\*---------------------------------------------------------*/

#include "EffectBase.h"
#include <algorithm>
#include <set>

namespace Seq
{

class FxCandle : public Effect
{
public:
    void BuildSchema(PropertySchema& s) override
    {
        s.Int("GroupLevel", "Group Level", "Configuration", 1, 1, 5000).description =
            "Controls the grouping together of elements that will be in the same state.";

        s.ColorP("Color", "Colour", "Colour", Colors::White).description = "Controls the colour of the effect.";

        /* Vixen Percentage values (0..1) are edited as 0..100 % */
        s.Double("MinLevel", "Min", "Brightness", 10.0, 0.0, 100.0, 0).description =
            "Controls the minimum brightness of a pulse.";
        s.Double("MaxLevel", "Max", "Brightness", 100.0, 0.0, 100.0, 0).description =
            "Controls the maximum brightness of a pulse.";

        s.Int("FlickerFrequency", "Frequency", "Flicker", 20, 1, 1000).description =
            "Sets flicker frequency in changes per second.";
        s.Double("ChangePercentage", "Change Percent", "Flicker", 20.0, 0.0, 100.0, 0).description =
            "Sets percentage of change.";
        s.Double("FlickerFrequencyDeviationCap", "Flicker", "Flicker", 25.0, 0.0, 100.0, 0).description =
            "Sets percentage of flicker.";
        s.Double("ChangePercentageDeviationCap", "Deviation", "Flicker", 50.0, 0.0, 100.0, 0).description =
            "Sets percent of deviation.";
    }

protected:
    void DoRender() override
    {
        /* CandleData stores these as floats */
        color        = P->C("Color");
        minLevel     = (float)(P->D("MinLevel") / 100.0);
        maxLevel     = (float)(P->D("MaxLevel") / 100.0);
        changePct    = (float)(P->D("ChangePercentage") / 100.0);
        freqDevCap   = (float)(P->D("FlickerFrequencyDeviationCap") / 100.0);
        changeDevCap = (float)(P->D("ChangePercentageDeviationCap") / 100.0);
        frequency    = std::max(1, P->I("FlickerFrequency"));
        int groupLevel = std::max(1, P->I("GroupLevel"));

        /* TargetNodes.SelectMany(GetLeafEnumerator().Distinct()) */
        std::vector<NodeId> nodes;
        for(const NodeId& t : TargetNodes)
        {
            std::set<NodeId> seen;
            for(const NodeId& l : Tree->LeafNodes(t))
            {
                if(seen.insert(l).second) nodes.push_back(l);
            }
        }

        for(size_t i = 0; i < nodes.size(); i += (size_t)groupLevel)
        {
            if(Cancelled()) return;
            std::vector<int> cols;
            for(size_t j = i; j < std::min(nodes.size(), i + (size_t)groupLevel); j++)
            {
                for(int c : ColsForNode(nodes[j])) cols.push_back(c);
            }
            RenderCandleOnElements(cols);
        }
    }

private:
    Color   color;
    float   minLevel     = 0.1f;
    float   maxLevel     = 1.0f;
    float   changePct    = 0.2f;
    float   freqDevCap   = 0.25f;
    float   changeDevCap = 0.5f;
    int     frequency    = 20;

    void RenderCandleOnElements(const std::vector<int>& cols)
    {
        double startTime    = 0;
        double currentLevel = GenerateStartingLevel();

        while(startTime < TimeSpanMs)
        {
            /* What will our new value be? */
            double currentLevelChange = GenerateLevelChange();
            double nextLevel = currentLevel + currentLevelChange;

            /* Make sure we're still within our bounds */
            nextLevel = std::max(nextLevel, (double)minLevel);
            nextLevel = std::min(nextLevel, (double)maxLevel);

            /* How long will this state last? */
            double stateLength = GenerateStateLength();

            /* Make sure we don't exceed the end of the effect */
            stateLength = std::min(stateLength, TimeSpanMs - startTime);
            double length = stateLength;
            if(length == 0)
            {
                length = 1;
            }
            else
            {
                AddIntentLeaves(cols, startTime, length, color, color, currentLevel, nextLevel);
            }

            startTime   += length;
            currentLevel = nextLevel;
        }
    }

    float GenerateStartingLevel()
    {
        float startingLevel = (float)Rand.NextDouble();
        startingLevel = std::max(startingLevel, minLevel);
        startingLevel = std::min(startingLevel, maxLevel);
        return startingLevel;
    }

    float GenerateStateLength()
    {
        float stateLength  = 1000.0f / frequency;
        int   deviationCap = (int)(freqDevCap * 100);
        float deviation    = Rand.Next(-deviationCap, deviationCap) * 0.01f;
        return stateLength + stateLength * deviation;
    }

    float GenerateLevelChange()
    {
        float change       = changePct;
        int   deviationCap = (int)(changeDevCap * 100);
        float deviation    = Rand.Next(-deviationCap, deviationCap) * 0.01f;
        int   changeDirection = Rand.Next(-1, 2);
        return (change + change * deviation) * changeDirection;
    }
};

SEQ_REGISTER_EFFECT(FxCandle, "Candle", "Candle Flicker", "Basic Lighting", 255, 170, 60,
                    "Simulation of a candle flame flicker.")

}
