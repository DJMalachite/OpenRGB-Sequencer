/*---------------------------------------------------------*\
| BeatDetect.h                                              |
|                                                           |
|   Offline audio analysis for mark generation, in the     |
|   spirit of Vixen's beat/bar and onset mark tools:        |
|   onset detection from spectral flux, tempo estimation   |
|   by autocorrelation and a phase-aligned beat grid.       |
\*---------------------------------------------------------*/

#pragma once

#include <vector>
#include "Audio.h"

namespace Seq
{

struct OnsetOptions
{
    double  sensitivity = 0.5;      /* 0..1, higher finds more onsets */
    double  minGapMs    = 100;
    double  lowHz       = 0;        /* band limits for the flux, 0 = full band */
    double  highHz      = 0;
};

struct BeatResult
{
    double              bpm     = 0;
    double              phaseMs = 0;        /* time of the first beat */
    std::vector<double> beats;              /* ms */
    std::vector<double> bars;               /* ms, every beatsPerBar beats */
};

std::vector<double> DetectOnsets(const AudioData& a, const OnsetOptions& o);
BeatResult          DetectBeats(const AudioData& a, double minBpm, double maxBpm, int beatsPerBar);
std::vector<double> BeatGrid(double bpm, double phaseMs, double fromMs, double toMs, int every = 1);

}
