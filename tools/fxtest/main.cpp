/*---------------------------------------------------------*\
| fxtest: headless render of every registered effect        |
|                                                           |
|   Builds a synthetic display (a 22x6 keyboard matrix, a   |
|   60-LED strip and a 24-LED fan ring), synthetic audio    |
|   and marks, then renders each effect with its defaults   |
|   on several targets. Reports crashes (via SEH), empty    |
|   output and render time. Not part of the plugin build.   |
\*---------------------------------------------------------*/
#include <QGuiApplication>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <windows.h>
#include "EffectBase.h"
#include "ElementTree.h"
#include "Audio.h"
#include "VixenImport.h"

namespace Seq
{
struct ElementTreeTestAccess
{
    static TreePtr Build()
    {
        auto t = std::make_shared<ElementTree>();
        ElementNode devs; devs.id = ElementTree::DevicesId; devs.name = "All Devices";
        auto leaf = [&](const std::string& id, int x, int y)
        {
            ElementNode l; l.id = id; l.name = id; l.isLeaf = true; l.locX = x; l.locY = y;
            l.leafIndex = (int)t->leaves.size();
            t->leaves.push_back(id);
            t->patch.push_back({nullptr, 0});
            t->AddNode(l);
            return id;
        };
        /* keyboard: device > zone > rows > leds */
        ElementNode kb; kb.id = "kb"; kb.name = "Keyboard";
        ElementNode kz; kz.id = "kb/z0"; kz.name = "Keys"; kz.orientation = NodeOrientation::Horizontal;
        for(int r = 0; r < 6; r++)
        {
            ElementNode row; row.id = "kb/z0/r" + std::to_string(r); row.name = "Row";
            for(int c = 0; c < 22; c++) row.children.push_back(leaf("kb/z0/l" + std::to_string(r * 22 + c), c, r));
            kz.children.push_back(row.id);
            t->AddNode(row);
        }
        kb.children.push_back(kz.id);
        t->AddNode(kz);
        t->AddNode(kb);
        /* strip */
        ElementNode st; st.id = "strip"; st.name = "Strip";
        ElementNode sz; sz.id = "strip/z0"; sz.name = "LEDs";
        for(int i = 0; i < 60; i++) sz.children.push_back(leaf("strip/z0/l" + std::to_string(i), i, 10));
        st.children.push_back(sz.id);
        t->AddNode(sz);
        t->AddNode(st);
        /* fan ring */
        ElementNode fn; fn.id = "fan"; fn.name = "Fan";
        ElementNode fz; fz.id = "fan/z0"; fz.name = "Ring";
        for(int i = 0; i < 24; i++)
        {
            double a = i * 2 * M_PI / 24;
            fz.children.push_back(leaf("fan/z0/l" + std::to_string(i), 70 + (int)std::lround(8 * std::cos(a)), 4 + (int)std::lround(8 * std::sin(a))));
        }
        fn.children.push_back(fz.id);
        t->AddNode(fz);
        t->AddNode(fn);
        devs.children = {"kb", "strip", "fan"};
        t->AddNode(devs);
        t->roots.push_back(ElementTree::DevicesId);
        ElementNode groups; groups.id = ElementTree::GroupsId; groups.name = "Groups";
        t->AddNode(groups);
        t->roots.push_back(ElementTree::GroupsId);
        t->LinkParents();

        /* a State definition on the keyboard: two items */
        StateDefinitionDef d; d.id = "st1"; d.name = "Lights"; d.owner = "kb";
        StateItemDef a; a.id = "i1"; a.name = "Open";   a.argb = 0xFF00FF00; a.nodes = {"kb/z0/r0", "kb/z0/r1"};
        StateItemDef b; b.id = "i2"; b.name = "Closed"; b.argb = 0xFFFF0000; b.nodes = {"kb/z0/r4"};
        d.items = {a, b};
        t->states.push_back(d);
        return t;
    }

    /* one strip device per Vixen controller, mapped 1:1, plus the imported groups */
    static TreePtr BuildVixen(const Vixen::System& sys, std::set<std::string> targetLeaves, Vixen::GroupReport& rep)
    {
        auto t = std::make_shared<ElementTree>();
        ElementNode devs; devs.id = ElementTree::DevicesId; devs.name = "All Devices";
        Vixen::ControllerMap map;
        Vixen::DeviceLeds leds;
        for(size_t c = 0; c < sys.controllers.size(); c++)
        {
            std::string key = "vxdev" + std::to_string(c);
            ElementNode dev; dev.id = key; dev.name = sys.controllers[c].name;
            ElementNode z; z.id = key + "/z0"; z.name = "LEDs";
            for(int i = 0; i < sys.controllers[c].Pixels(); i++)
            {
                ElementNode l; l.id = z.id + "/l" + std::to_string(i); l.name = l.id; l.isLeaf = true;
                l.locX = i; l.locY = (int)c * 2; l.leafIndex = (int)t->leaves.size();
                t->leaves.push_back(l.id);
                t->patch.push_back({nullptr, (unsigned)i});
                z.children.push_back(l.id);
                leds[key].push_back(l.id);
                t->AddNode(l);
            }
            dev.children.push_back(z.id);
            t->AddNode(z);
            t->AddNode(dev);
            devs.children.push_back(key);
            map.byController[sys.controllers[c].id] = { key, 0 };
        }
        t->AddNode(devs);
        t->roots.push_back(ElementTree::DevicesId);
        DisplayConfig cfg;
        rep = Vixen::BuildGroups(sys, map, leds, targetLeaves, cfg);
        ElementNode groups; groups.id = ElementTree::GroupsId; groups.name = "Groups";
        std::set<std::string> nested;
        for(const UserGroup& g : cfg.groups) for(const NodeId& c : g.children) nested.insert(c);
        for(const UserGroup& g : cfg.groups)
        {
            ElementNode n; n.id = g.id; n.name = g.name; n.isUserGroup = true; n.children = g.children;
            t->AddNode(n);
            if(!nested.count(g.id)) groups.children.push_back(g.id);
        }
        t->AddNode(groups);
        t->roots.push_back(ElementTree::GroupsId);
        t->LinkParents();
        return t;
    }
};
}

using namespace Seq;

static std::shared_ptr<AudioData> MakeAudio(double ms)
{
    auto a = std::make_shared<AudioData>();
    a->sampleRate = 44100; a->channels = 2;
    size_t n = (size_t)(ms / 1000.0 * a->sampleRate);
    a->pcm.resize(n * 2); a->mono.resize(n);
    for(size_t i = 0; i < n; i++)
    {
        double t = (double)i / a->sampleRate;
        double beat = std::fmod(t, 0.5) < 0.08 ? 1.0 : 0.15;    /* 120 BPM thump */
        double v = beat * (0.6 * std::sin(2 * M_PI * 60 * t) + 0.3 * std::sin(2 * M_PI * 880 * t));
        a->mono[i] = (float)v;
        a->pcm[2 * i] = a->pcm[2 * i + 1] = (int16_t)(v * 32000);
    }
    for(size_t i = 0; i < n; i += AudioData::PeakBlock)
    {
        float lo = 1, hi = -1;
        for(size_t j = i; j < std::min(n, i + AudioData::PeakBlock); j++) { lo = std::min(lo, a->mono[j]); hi = std::max(hi, a->mono[j]); }
        a->peakMin.push_back(lo); a->peakMax.push_back(hi);
    }
    return a;
}

struct Result { int frames = 0; int cols = 0; long long lit = 0; double ms = 0; bool crashed = false; };

static void RenderOnce(Effect* fx, const PropertyBag* props, const RenderContext* ctx, EffectFrames* out)
{
    fx->Render(*props, *ctx, *out);
}

static bool SafeRender(Effect* fx, const PropertyBag& props, const RenderContext& ctx, EffectFrames& out)
{
    __try { RenderOnce(fx, &props, &ctx, &out); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int main(int argc, char** argv)
{
    if(qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "windows");
    QGuiApplication app(argc, argv);
    std::string only = argc > 1 ? argv[1] : "";
    if(only == "--schema")
    {
        /* every effect's property keys, types and enum names, as JSON */
        static const char* typeNames[] = { "Bool","Int","Double","Enum","String","Text","File","Color","Curve",
            "Gradient","GradientList","ColorList","Font","MarkCollection","ObjectList","Info","Choice" };
        std::function<nlohmann::json(const PropertySchema&)> dump = [&](const PropertySchema& s)
        {
            nlohmann::json arr = nlohmann::json::array();
            for(const PropDesc& d : s.props)
            {
                nlohmann::json p = { {"key", d.key}, {"type", typeNames[(int)d.type]} };
                if(!d.enumNames.empty()) p["enum"] = d.enumNames;
                if(d.subSchema) { PropertySchema sub; d.subSchema(sub); p["items"] = dump(sub); }
                arr.push_back(p);
            }
            return arr;
        };
        nlohmann::json out;
        for(const EffectTypeInfo& info : EffectRegistry::All()) out[info.id] = dump(*EffectRegistry::Schema(info.id));
        std::printf("%s\n", out.dump(1).c_str());
        return 0;
    }
    if(only == "--vixen" && argc > 2)
    {
        /* import a Vixen folder: every sequence, a JSON round trip, and renders of a sample */
        Vixen::System sys;
        std::string err;
        if(!sys.Load(argv[2], err)) { std::printf("load failed: %s\n", err.c_str()); return 1; }
        int leaves = 0, patched = 0;
        for(const auto& kv : sys.nodes) if(kv.second.leaf) { leaves++; patched += kv.second.controller >= 0; }
        std::printf("%zu elements, %d leaves, %d patched\n", sys.nodes.size(), leaves, patched);
        for(const Vixen::Controller& c : sys.controllers)
        {
            std::printf("  %-24s %4d px %s", c.name.c_str(), c.Pixels(), c.enabled ? "        " : "disabled");
            for(const Vixen::Universe& u : c.universes) std::printf(" U%d[%d+%d]", u.number, u.start, u.size);
            std::printf("\n");
        }
        if(const char* um = std::getenv("FXTEST_UNIVERSE_MAP"))
        {
            /* suggestions for a typical device list (names as OpenRGB reports them) */
            std::vector<Vixen::DeviceInfo> devs = {
                { "d0", "Example Mouse", "", 1 },
                { "d1", "Example Motherboard", "I2C", 30 },
                { "d2", "Example Keyboard", "HID: example-keyboard", 67 },
                { "d3", "Example Microphone", "", 108 },
                { "d4", "WLED Strip", "E1.31: Unicast 192.0.2.10, Universe 1", 80 },
            };
            auto umap = Vixen::LoadUniverseMap(um);
            for(const Vixen::Controller& c : sys.controllers)
            {
                Vixen::ControllerTarget t = Vixen::AutoMatch(c, devs, umap);
                std::string dn = "-";
                for(const auto& d : devs) if(d.key == t.device) dn = d.name;
                std::printf("  match %-24s -> %s +%d\n", c.name.c_str(), dn.c_str(), t.firstLed);
            }
        }
        std::vector<std::pair<std::string, SequencePtr>> seqs;
        std::set<std::string> targetLeaves;
        int bad = 0;
        for(const std::string& f : sys.SequenceFiles())
        {
            Vixen::SequenceReport rep;
            auto t0 = std::chrono::steady_clock::now();
            SequencePtr s = Vixen::ImportSequence(f, sys, rep, err);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if(!s) { std::printf("FAIL %s: %s\n", f.c_str(), err.c_str()); bad++; continue; }
            /* round trip through the plugin's file format */
            nlohmann::json j = s->ToJson();
            Sequence back;
            std::string e2;
            bool rt = back.FromJson(nlohmann::json::parse(j.dump()), e2) && back.ToJson() == j;
            if(!rt) bad++;
            std::printf("%-28s %6.0f ms  %5d fx  %zu layers  %zu marks  unknown %d  untargeted %d  audio %s  %s\n",
                        s->name.c_str(), ms, rep.effects, s->layers.size(), s->markCollections.size(), rep.unknownType,
                        rep.noTarget, s->audioPath.empty() ? "-" : (std::filesystem::exists(std::filesystem::u8path(s->audioPath)) ? "ok" : "MISSING"),
                        rt ? "" : "ROUNDTRIP FAIL");
            std::set<std::string> w(rep.warnings.begin(), rep.warnings.end());
            for(const std::string& x : w) std::printf("    warn: %s\n", x.c_str());
            targetLeaves.insert(rep.targetLeaves.begin(), rep.targetLeaves.end());
            seqs.push_back({f, s});
        }
        Vixen::GroupReport grep;
        TreePtr vt = ElementTreeTestAccess::BuildVixen(sys, targetLeaves, grep);
        std::printf("groups %d, leds mapped %d, leaves unmapped %d\n", grep.groups, grep.ledsMapped, grep.leavesUnmapped);
        int renders = 0, crashes = 0, dark = 0, missing = 0;
        for(auto& sq : seqs)
        {
            std::map<std::string, int> perType;
            for(const EffectPtr& e : sq.second->effects)
            {
                const EffectTypeInfo* info = EffectRegistry::Find(e->typeId);
                if(!info || perType[e->typeId]++ >= 3) continue;
                if(!vt->Find(e->target)) { missing++; continue; }
                auto fx = info->create();
                RenderContext ctx;
                ctx.tree = vt; ctx.target = e->target; ctx.effectId = e->id;
                ctx.startMs = e->startMs; ctx.durationMs = e->durationMs; ctx.frameMs = sq.second->frameMs;
                ctx.marks = sq.second->markCollections;
                EffectFrames out;
                bool ok = SafeRender(fx.get(), e->props, ctx, out);
                long long lit = 0;
                if(ok) for(const Color& c : out.px) if(c.a > 0 && (c.r | c.g | c.b)) lit++;
                renders++;
                if(!ok) { crashes++; std::printf("  CRASH %s %s in %s\n", e->typeId.c_str(), e->id.c_str(), sq.second->name.c_str()); }
                else if(!lit)
                {
                    dark++;
                    long long px = 0, alpha = 0;
                    for(const Color& c : out.px) { px++; alpha += c.a > 0; }
                    std::printf("  dark  %s %s on %s (%zu leds, %d frames, %lld/%lld px with alpha) in %s\n", e->typeId.c_str(), e->id.c_str(),
                                vt->Find(e->target)->name.c_str(), out.leaves.size(), out.frames, alpha, px, sq.second->name.c_str());
                }
            }
        }
        std::printf("%d renders, %d crashes, %d dark, %d targets missing, %d files bad\n", renders, crashes, dark, missing, bad);
        if(argc > 3)
        {
            /* write every sequence into a folder for inspection */
            for(auto& sq : seqs)
            {
                std::ofstream o(std::filesystem::u8path(std::string(argv[3]) + "/" + sq.second->name + ".rgbseq"));
                o << sq.second->ToJson().dump(1);
            }
        }
        return crashes || bad || missing ? 1 : 0;
    }
    if(only == "--hooks")
    {
        /* simulate an Effect-tab edit: set, then run the property's onChanged */
        auto edit = [](PropertyBag& b, const std::string& k, PropValue v)
        {
            const PropDesc* d = b.schema->Find(k);
            PropValue old = b.Get(k);
            b.Set(k, v);
            if(d && d->onChanged) d->onChanged(b, old);
        };
        int bad = 0;
        auto check = [&](bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; };
        {
            /* reverse and invert: 3 frames x 2 LEDs */
            EffectFrames fr;
            fr.frames = 3;
            fr.leaves = { 10, 11 };
            for(int f = 0; f < 3; f++) for(int c = 0; c < 2; c++) fr.px.push_back(Color(255, (uint8_t)(f * 10 + c), 0, 0));
            fr.Transform(true, false);
            check(fr.At(0, 0).r == 20 && fr.At(0, 1).r == 21 && fr.At(2, 0).r == 0 && fr.At(1, 1).r == 11, "Reverse: frames play last first");
            fr.Transform(false, true);
            check(fr.leaves[0] == 11 && fr.leaves[1] == 10 && fr.At(0, 0).r == 20, "Invert: LED order mirrored");
            EffectInstance ei;
            ei.typeId = "SetLevel";
            ei.reverse = true;
            ei.invert = true;
            EffectPtr back = Sequence::EffectFromJson(ei.ToJson());
            check(back->reverse && back->invert && !Sequence::EffectFromJson(EffectInstance().ToJson())->reverse, "Reverse/invert saved and loaded");
        }
        PropertyBag bars = EffectRegistry::NewProps("Bars");
        edit(bars, "BarType", 1);
        check(bars.I("MovementType") == 1 && bars.Cv("SpeedCurve").GetValue(50) == 10, "Bars: zig zag -> Speed motion, speed 10");
        edit(bars, "BarType", 0);
        check(bars.I("MovementType") == 0 && bars.Cv("SpeedCurve").GetValue(50) == 50, "Bars: flat -> Iterations, speed 50");
        PropertyBag pat = EffectRegistry::NewProps("Pattern");
        edit(pat, "WeaveSpacing", 9); edit(pat, "WeaveThickness", 3); edit(pat, "AdvancedSizing", true);
        check(pat.I("WeaveVerticalSpacing") == 9 && pat.I("WeaveHorizontalThickness") == 3, "Pattern: advanced sizing copies sizes");
        check(pat.I("BrickHeight") == 3, "Pattern: weave thickness mirrors brick height");
        PropertyBag pic = EffectRegistry::NewProps("Picture");
        edit(pic, "TilePictures", 2);
        check(pic.I("ColorEffect") == 1, "Picture: Checkers -> Custom Colour");
        PropertyBag vid = EffectRegistry::NewProps("Video");
        edit(vid, "VideoQuality", 80); edit(vid, "MaintainAspect", true); edit(vid, "FileName", std::string("x.mp4")); edit(vid, "StretchToGrid", true);
        check(vid.I("VideoQuality") == 50 && !vid.B("MaintainAspect"), "Video: new file -> quality 50; stretch clears aspect");
        PropertyBag wp = EffectRegistry::NewProps("Whirlpool");
        edit(wp, "Spacing", 7);
        check(!wp.L("Whirls").items.empty() && wp.L("Whirls").items[0]->I("Spacing") == 7, "Whirlpool: setting copied into each whirl");
        PropertyBag ch = EffectRegistry::NewProps("Chase");
        const PropDesc* dd = ch.schema->Find("DepthOfEffect");
        EditContext::targetDepth = 2; bool shallow = ch.IsVisible(*dd);
        EditContext::targetDepth = 4; bool deep = ch.IsVisible(*dd);
        check(!shallow && deep, "Chase: Levels Deep only for targets deeper than 2");
        return bad;
    }

    TreePtr tree = ElementTreeTestAccess::Build();
    const double dur = 4000;
    std::shared_ptr<AudioData> audio = MakeAudio(dur + 1000);
    if(const char* ap = std::getenv("FXTEST_AUDIO"))
    {
        std::string err;
        auto t0 = std::chrono::steady_clock::now();
        auto real = AudioData::Load(ap, err);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if(real) { audio = real; std::printf("audio: %d Hz, %d ch, %.1f s, decoded in %.0f ms\n", real->sampleRate, real->channels, real->DurationMs() / 1000, ms); }
        else std::printf("audio load failed: %s\n", err.c_str());
    }

    MarkCollection beats; beats.id = "beats"; beats.name = "Beats";
    for(int i = 0; i < 8; i++) beats.marks.push_back({i * 500.0, 250.0, i % 2 ? "Open" : "Open, Closed"});
    MarkCollection ph; ph.id = "ph"; ph.name = "Phonemes"; ph.type = MarkCollectionType::Phoneme;
    const char* pn[] = {"AI", "E", "O", "MBP", "REST", "U"};
    for(int i = 0; i < 6; i++) ph.marks.push_back({i * 600.0, 600.0, pn[i]});

    const char* targets[] = {"devices", "kb", "strip", "fan"};
    int fails = 0, blanks = 0, total = 0;
    std::printf("%-14s %-8s %6s %6s %9s %8s\n", "effect", "target", "frames", "cols", "lit%", "ms");
    for(const EffectTypeInfo& info : EffectRegistry::All())
    {
        if(!only.empty() && info.id != only) continue;
        bool anyLit = false;
        for(const char* tg : targets)
        {
            PropertyBag props = EffectRegistry::NewProps(info.id);
            auto fx = info.create();
            fx->InitForTarget(props, *tree, tg);
            /* point mark-driven settings at the test marks when they are empty */
            for(const char* k : {"MarkCollectionId", "MarkCollection"})
                if(props.Has(k) && props.S(k).empty()) props.Set(k, std::string(info.id == "LipSync" ? "ph" : "beats"));
            /* overrides: key=value ... (json values) */
            for(int ai = 2; ai < argc; ai++)
            {
                std::string kv = argv[ai];
                size_t eq = kv.find('=');
                if(eq == std::string::npos) continue;
                nlohmann::json j = props.ToJson();
                try { j[kv.substr(0, eq)] = nlohmann::json::parse(kv.substr(eq + 1)); }
                catch(...) { j[kv.substr(0, eq)] = kv.substr(eq + 1); }
                props = PropertyBag(EffectRegistry::Schema(info.id));
                props.FromJson(j);
            }

            RenderContext ctx;
            ctx.tree = tree; ctx.target = tg; ctx.effectId = info.id + "-test";
            ctx.startMs = 0; ctx.durationMs = dur; ctx.frameMs = 50;
            ctx.marks = {beats, ph}; ctx.audio = audio;

            EffectFrames out;
            auto t0 = std::chrono::steady_clock::now();
            bool ok = SafeRender(fx.get(), props, ctx, out);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            long long lit = 0;
            if(ok) for(const Color& c : out.px) if(c.a > 0 && (c.r | c.g | c.b)) lit++;
            double pct = out.px.empty() ? 0 : 100.0 * lit / out.px.size();
            anyLit |= lit > 0;
            total++;
            if(!ok) fails++;
            /* FXTEST_DUMP=target:frame prints the lit LEDs at their layout positions */
            if(const char* dump = std::getenv("FXTEST_DUMP"))
            {
                std::string d = dump;
                size_t c = d.find(':');
                int fr = c == std::string::npos ? 0 : std::atoi(d.c_str() + c + 1);
                if(ok && d.substr(0, c) == tg && fr < out.frames)
                {
                    char grid[14][90];
                    std::memset(grid, '.', sizeof(grid));
                    for(size_t col = 0; col < out.leaves.size(); col++)
                    {
                        const ElementNode* n = tree->Find(tree->leaves[out.leaves[col]]);
                        Color px = out.At(fr, (int)col);
                        if(n && n->locY >= 0 && n->locY < 14 && n->locX >= 0 && n->locX < 89)
                            grid[n->locY][n->locX] = (px.a && (px.r | px.g | px.b)) ? '#' : (px.a ? 'o' : ' ');
                    }
                    for(int y = 0; y < 14; y++) { grid[y][89] = 0; std::printf("    %s\n", grid[y]); }
                }
            }
            std::printf("%-14s %-8s %6d %6zu %8.1f%% %8.1f%s\n", info.id.c_str(), tg, out.frames, out.leaves.size(), pct, ms, ok ? "" : "  CRASH");
            std::fflush(stdout);
        }
        if(!anyLit) { blanks++; std::printf("  ^ %s produced no light on any target\n", info.id.c_str()); }
    }
    std::printf("\n%d renders, %d crashes, %d effects dark everywhere\n", total, fails, blanks);
    return fails ? 1 : 0;
}
