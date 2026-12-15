/*---------------------------------------------------------*\
| Settings.h                                                |
|                                                           |
|   Plugin-wide persisted state: display setup, curve and   |
|   gradient libraries, effect presets, recent files and    |
|   UI preferences. Stored as JSON in the OpenRGB config    |
|   directory under plugins/settings/OpenRGBSequencer.      |
\*---------------------------------------------------------*/

#pragma once

#include <map>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "ColorGradient.h"
#include "Curve.h"
#include "ElementTree.h"

namespace Seq
{

class Settings
{
public:
    static Settings& Get();

    void            SetBaseDir(const std::string& dir);
    std::string     BaseDir() const { return baseDir; }
    std::string     SequencesDir() const;

    void            Load();
    void            Save() const;

    DisplayConfig                                   display;
    std::map<std::string, Curve>                    curveLibrary;
    std::map<std::string, ColorGradient>            gradientLibrary;
    std::map<std::string, std::map<std::string, nlohmann::json>> presets;    /* type -> name -> props */
    std::vector<std::string>                        recentFiles;
    nlohmann::json                                  ui = nlohmann::json::object();

    void            AddRecent(const std::string& path);

    /* Resolve library references; returns the input when not linked */
    Curve           ResolveCurve(const Curve& c) const;
    ColorGradient   ResolveGradient(const ColorGradient& g) const;

private:
    std::string     baseDir;
    void            SeedLibraries();
};

}
