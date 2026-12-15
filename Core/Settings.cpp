#include "Settings.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace Seq
{

Settings& Settings::Get()
{
    static Settings s;
    return s;
}

void Settings::SetBaseDir(const std::string& dir)
{
    baseDir = dir;
    std::error_code ec;
    fs::create_directories(fs::u8path(baseDir), ec);
    fs::create_directories(fs::u8path(SequencesDir()), ec);
}

std::string Settings::SequencesDir() const
{
    return (fs::u8path(baseDir) / "sequences").u8string();
}

void Settings::SeedLibraries()
{
    if(curveLibrary.empty())
    {
        curveLibrary["Ramp Up"]     = Curve(Curve::Type::RampUp);
        curveLibrary["Ramp Down"]   = Curve(Curve::Type::RampDown);
        curveLibrary["Full"]        = Curve(Curve::Type::Flat100);
        curveLibrary["Fade In/Out"] = Curve({{0, 0}, {25, 100}, {75, 100}, {100, 0}});
        curveLibrary["Pulse"]       = Curve({{0, 0}, {50, 100}, {100, 0}});
        curveLibrary["Flicker"]     = Curve({{0, 100}, {10, 30}, {20, 90}, {30, 20}, {40, 100}, {50, 40}, {60, 95}, {70, 25}, {80, 100}, {90, 35}, {100, 100}});
    }
    if(gradientLibrary.empty())
    {
        gradientLibrary["Rainbow"] = ColorGradient({{Colors::Red, 0, 0.5}, {Colors::Yellow, 1.0 / 6, 0.5}, {Colors::Lime, 2.0 / 6, 0.5},
                                                    {Colors::Cyan, 3.0 / 6, 0.5}, {Colors::Blue, 4.0 / 6, 0.5}, {Colors::Magenta, 5.0 / 6, 0.5}, {Colors::Red, 1, 0.5}});
        gradientLibrary["Christmas"] = ColorGradient({{Colors::Red, 0, 0.5}, {Colors::Lime, 1, 0.5}});
        gradientLibrary["Fire"]      = ColorGradient({{Colors::Red, 0, 0.5}, {Colors::Orange, 0.5, 0.5}, {Colors::Yellow, 1, 0.5}});
        gradientLibrary["Ice"]       = ColorGradient({{Colors::White, 0, 0.5}, {Colors::Cyan, 0.5, 0.5}, {Colors::Blue, 1, 0.5}});
        gradientLibrary["White"]     = ColorGradient(Colors::White);
    }
}

void Settings::Load()
{
    std::ifstream in(fs::u8path(baseDir) / "settings.json");
    nlohmann::json j;
    if(in)
    {
        try { in >> j; } catch(...) { j = nlohmann::json::object(); }
    }
    if(!j.is_object()) j = nlohmann::json::object();

    display.FromJson(j.value("display", nlohmann::json::object()));

    curveLibrary.clear();
    if(j.contains("curves"))
    {
        for(auto it = j["curves"].begin(); it != j["curves"].end(); ++it)
        {
            curveLibrary[it.key()] = Curve::FromJson(it.value());
        }
    }
    gradientLibrary.clear();
    if(j.contains("gradients"))
    {
        for(auto it = j["gradients"].begin(); it != j["gradients"].end(); ++it)
        {
            gradientLibrary[it.key()] = ColorGradient::FromJson(it.value());
        }
    }
    presets.clear();
    if(j.contains("presets"))
    {
        for(auto t = j["presets"].begin(); t != j["presets"].end(); ++t)
        {
            for(auto p = t.value().begin(); p != t.value().end(); ++p)
            {
                presets[t.key()][p.key()] = p.value();
            }
        }
    }
    recentFiles.clear();
    if(j.contains("recent")) recentFiles = j["recent"].get<std::vector<std::string>>();
    ui = j.value("ui", nlohmann::json::object());

    SeedLibraries();
}

void Settings::Save() const
{
    nlohmann::json j;
    j["display"] = display.ToJson();
    nlohmann::json cs = nlohmann::json::object();
    for(const auto& kv : curveLibrary) cs[kv.first] = kv.second.ToJson();
    j["curves"] = cs;
    nlohmann::json gs = nlohmann::json::object();
    for(const auto& kv : gradientLibrary) gs[kv.first] = kv.second.ToJson();
    j["gradients"] = gs;
    nlohmann::json ps = nlohmann::json::object();
    for(const auto& t : presets)
    {
        nlohmann::json tj = nlohmann::json::object();
        for(const auto& p : t.second) tj[p.first] = p.second;
        ps[t.first] = tj;
    }
    j["presets"] = ps;
    j["recent"] = recentFiles;
    j["ui"] = ui;

    std::error_code ec;
    fs::create_directories(fs::u8path(baseDir), ec);
    std::ofstream out(fs::u8path(baseDir) / "settings.json");
    if(out) out << j.dump(2);
}

void Settings::AddRecent(const std::string& path)
{
    recentFiles.erase(std::remove(recentFiles.begin(), recentFiles.end(), path), recentFiles.end());
    recentFiles.insert(recentFiles.begin(), path);
    if(recentFiles.size() > 10) recentFiles.resize(10);
}

Curve Settings::ResolveCurve(const Curve& c) const
{
    if(c.LibraryReferenceName.empty()) return c;
    auto it = curveLibrary.find(c.LibraryReferenceName);
    if(it == curveLibrary.end()) return c;
    Curve r = it->second;
    r.LibraryReferenceName = c.LibraryReferenceName;
    return r;
}

ColorGradient Settings::ResolveGradient(const ColorGradient& g) const
{
    if(g.LibraryReferenceName.empty()) return g;
    auto it = gradientLibrary.find(g.LibraryReferenceName);
    if(it == gradientLibrary.end()) return g;
    ColorGradient r = it->second;
    r.LibraryReferenceName = g.LibraryReferenceName;
    return r;
}

}
