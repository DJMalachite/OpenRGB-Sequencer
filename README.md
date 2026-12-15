<p align="center">
  <img src="docs/readme/banner.svg" width="100%" alt="OpenRGB Sequencer: a Vixen 3 style timeline light sequencer for OpenRGB">
</p>

<p align="center">
  <a href="https://github.com/DJMalachite/OpenRGB-Sequencer/actions/workflows/build.yml"><img src="https://img.shields.io/github/actions/workflow/status/DJMalachite/OpenRGB-Sequencer/build.yml?branch=main&style=flat-square&labelColor=16002d&label=build" alt="Build status"></a>
  <img src="https://img.shields.io/badge/OpenRGB-1.0-7021f8?style=flat-square&labelColor=16002d" alt="OpenRGB 1.0">
  <img src="https://img.shields.io/badge/plugin_API-v5-4982f3?style=flat-square&labelColor=16002d" alt="Plugin API v5">
  <img src="https://img.shields.io/badge/Qt-6.8-2ffef8?style=flat-square&labelColor=16002d" alt="Qt 6.8">
  <img src="https://img.shields.io/badge/Windows-x64-fe13d1?style=flat-square&labelColor=16002d" alt="Windows x64">
  <img src="https://img.shields.io/badge/licence-GPL--2.0--or--later-bb7fdb?style=flat-square&labelColor=16002d" alt="Licence: GPL-2.0-or-later">
</p>

<p align="center">
  <b>Place effects on a timeline, sync them to music, and play them live on every RGB device OpenRGB can see.</b>
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#using-it">Using it</a> ·
  <a href="#stage-effects">Stage effects</a> ·
  <a href="#build-from-source">Build</a> ·
  <a href="#vixen-parity">Vixen parity</a> ·
  <a href="#ai-disclosure">AI disclosure</a> ·
  <a href="#licence">Licence</a>
</p>

<p align="center">
  <img src="docs/readme/stats.svg" width="100%" alt="47 of Vixen's 58 effects ported, 8 Stage effects, 9 layer mixing filters, frames as fast as 16 ms">
</p>

## What it is

OpenRGB Sequencer adds a **Sequencer** tab to [OpenRGB](https://openrgb.org). Your keyboard, fans, LED strips, mouse and headset become rows on a timeline. Drop effects onto them, line them up with the waveform and beat grid of a song, and play the show back live.

It is a C++ port of the sequencer in [Vixen 3](https://github.com/VixenLights/Vixen), the Christmas-light show software. The effects keep Vixen's properties, defaults, ranges and rendering maths, so sequences built in Vixen can be imported and play much as they did there.

- **47 Vixen effects** from Alternating to Whirlpool, plus **8 Stage effects** taken from concert lighting consoles
- **Music sync:** waveform, beat grid with tempo detection, mark collections and markers
- **Layers** with Vixen's nine mixing filters
- **Timeline tools:** repeat at musical intervals, reverse, invert, flip, distribute, align and scale timing, all undoable
- **Vixen 3 import** of whole show folders, with controllers mapped onto your OpenRGB devices
- **Live preview** of your desk layout, docked or in its own window

> [!NOTE]
> **Built with AI.** This plugin was written entirely by Claude, Anthropic's AI model, using Claude Code. See [AI disclosure](#ai-disclosure).

## Install

1. Close OpenRGB.
2. Download `OpenRGBSequencerPlugin.dll` from the [Releases](../../releases) page, or [build it yourself](#build-from-source).
3. Copy it to `%APPDATA%\OpenRGB\plugins\`.
4. Start OpenRGB and open the **Sequencer** tab.

It needs **OpenRGB 1.0** (plugin API v5) on 64-bit Windows. The plugin uses the Qt that ships with OpenRGB, so there is nothing else to install.

## Using it

### Elements

Your OpenRGB devices become the element tree:

- Each device becomes an element, and each zone an element under it.
- Each LED is a leaf.
- Matrix zones (keyboards) keep their key grid.

Under **File → Display setup** you can:

- create groups
- rename elements
- set an orientation (horizontal or vertical)
- define **States** (see below)

Drag devices, or zones with **Move zones** on, in the **Preview** tab to arrange them as they sit on your desk. Location-based effects use those positions. **Pop out** puts the preview in its own resizable window (Space still plays and stops); **Dock** or closing that window puts it back in its tab, and its size and position are remembered.

### Timeline

| To… | Do this |
|---|---|
| Add an effect | Drag it from the palette onto a row, or arm it and use **Draw** mode |
| Move, resize or copy | Move and resize by dragging, including across rows. Cut, copy, paste, duplicate (Ctrl+D) and split at the cursor (Ctrl+K) work as usual |
| Repeat | **Repeat...** (Ctrl+R or right-click) copies the selected effects at an exact interval: back to back, every sub-beat, beat, bar or N beats of the beat grid, or a custom interval in ms. Make a set number of copies or fill to the end of the time selection or sequence. Each copy is placed at original + k × interval, so timing never drifts |
| Expand or collapse rows | **Expand all** in the toolbar opens every group down to its zones and strips. Its arrow also offers expanding everything down to single LEDs, and collapsing all |
| Reverse, invert, flip | Right-click → **Transform**. **Reverse** (Ctrl+Shift+R) mirrors the selected effects in time, inside the time selection if one covers them, and each one plays backwards (◀ on the effect). **Invert direction** (Ctrl+Shift+I) mirrors each effect along its LEDs, so a chase runs the other way (⇄). **Flip rows** (Ctrl+Shift+F) swaps the top row's effects with the bottom row's. Applying one again undoes it. **Paste special** pastes with any of these applied |
| Select across many rows | Drag a box from an empty spot. Hold it past the top or bottom (or side) edge and the timeline scrolls, or use the mouse wheel mid-drag; Ctrl or Shift adds to the selection. **Select all in time selection** (Ctrl+Shift+A or right-click) picks every effect on every expanded row that overlaps the selected time range |
| Align | Right-click: **Align starts** moves the selected effects to start at the cursor; **Align ends** moves them to end at the cursor (lengths kept); **Extend or trim ends to cursor** keeps each start and changes the length so it ends at the cursor |
| Scale a pattern | With several effects selected, **Ctrl+drag** the end of any of them to stretch or squash the whole pattern: gaps and lengths scale together and the other end stays put (a tooltip shows the percentage). Ctrl+drag a start edge to scale towards the end instead. Right-click → **Scale timing...** does it by percentage, to a length, or to fit the highlighted time range, optionally changing only the gaps |
| Distribute evenly | Right-click → **Distribute evenly** spaces the selected effects back to back, each the same length. With part of the song highlighted (drag across the waveform) they fill exactly that range; otherwise their current span. Effects that start together are ordered top row first, so a stack across rows becomes a cascade |
| Zoom and scroll | The wheel scrolls rows; Shift+wheel scrolls time; Ctrl+wheel zooms time; Alt+wheel zooms rows (all heights, keeping the row under the mouse in place) |
| Row height | Drag a row's bottom edge in the name column. Shift+drag sets every row; double-click the edge to reset. Heights are saved with the sequence |
| Undo | Everything can be undone |
| Snap | Snaps to marks, effect edges, the cursor and the beat grid. Hold Alt to place freely |
| Edit an effect | Use the **Effect** tab. With several effects of the same type selected, an edit applies to all of them. Presets save and recall settings |
| Play | Space plays and stops. Playback starts at the cursor (or the start of a time selection). The red play head moves while playing and returns to the cursor when stopped, so the cursor stays put. The speed and loop controls are in the toolbar. **Output** sends the sequence to the devices live, using the **Brightness** and **Gamma** settings |
| Select a time range | Drag across the waveform (or Shift+drag on the ruler). Play then covers just that range. Click the waveform to place the cursor; Shift+drag scrubs it |
| Frame rate | **Sequence settings → Frame time** sets both the render and output interval: 50 ms = 20 fps, 17 ms = 59 fps, 16 ms = 62.5 fps. Output writes once per frame |

### Audio and marks

- **Markers** are reference flags on the time ruler. They never move the play-from cursor. Press **M** to drop one under the mouse (or at the play head while playing), or double-click the ruler. Drag a flag to move it, double-click it to rename it, and right-click it for Play from here, Colour and Delete. **Ctrl+click** a flag or press **[** / **]** to put the cursor on the previous or next marker. Effects and selections snap to markers, and markers are saved with the sequence.
- Set an audio file in **Sequence settings** (anything Media Foundation can decode: mp3, wav, m4a, wma, flac…). The waveform is drawn under the ruler: peaks in dark green, loudness (RMS) in light green, scaled to the loudest point and sample-accurate when zoomed in.
- **Beat grid** (toolbar) draws bar lines (numbered), beat lines and sub-beat lines over the waveform and timeline. Detect the tempo from the audio, or set the BPM, first bar, beats per bar and sub-beats (halves, triplets, sixteenths…). Finer lines appear as you zoom in. It is saved with the sequence.
- The **Marks** tab manages mark collections:
  - tap marks with **T** while playing
  - build a beat grid from a BPM
  - detect beats, bars and onsets from the audio
  - shift or clear marks
  - import or export Audacity label files
- Effects with a mark collection setting (Text, Strobe, Fireworks, Dissolve, Wave, State, LipSync…) follow the marks. They re-render when the marks change.

### Layers

Layers mix with Vixen's nine filters: Highest Value, Proportional Mix, Mask, Mask and Fill, Intensity Overlay, Multiply Color, Color Change, Luma Key and Chroma Key. Set them up in the **Layers** tab. Assign an effect's layer in the Effect tab header or from the toolbar's layer menu.

### States

Vixen's State property lives in **Display setup → States**:

- A definition is owned by an element (the prop) and holds named items.
- Each item has a colour and a set of elements it lights.
- The **State** effect, placed on that prop, lights the items. It can show one item, all of them, the item names given by mark text (`Open, Closed`), or a custom list, either together or cycling through them.

### Importing from Vixen 3

**File → Import from Vixen 3...** reads a Vixen data folder (the one holding `SystemData` and `Sequence`):

- Each Vixen controller is placed on an OpenRGB device. Pixel *n* of the controller lights LED *First LED + n*. Devices are suggested by name, then through the E1.31 universe map (`plugins/settings/E131UniverseMap.json`), and **Auto-match from universe map...** can use another map, such as a backup. Controllers disabled in Vixen are only matched by name.
- Vixen's elements become groups under **Groups** (ids `vx-…`), in Vixen's tree. Elements that effects target directly get a group under **Vixen single elements**.
- The ticked sequences are converted to `.rgbseq` files in the `Vixen` folder of the sequences folder. Effects, timings, layers and their mixing filters, mark collections, audio and Vixen's frame interval carry over. Older effect data is migrated as Vixen does when it loads it.
- Sequences target the groups, not LEDs. To change where a controller goes, import again with no sequences ticked: only the groups are rebuilt. Effects on unmapped controllers are kept and light once mapped.

### Files

Sequences are `.rgbseq` JSON files. Settings, presets and the display setup are stored in OpenRGB's config folder under `plugins/settings/OpenRGBSequencer`.

## Stage effects

Eight effects in the palette's **Stage** group take their ideas from concert lighting consoles. They count time in beats, taken from the sequence's beat grid when it has one (otherwise from their own Tempo setting), so copies stay in step with the music wherever you place them.

<p align="center">
  <img src="docs/readme/stage-effects.svg" width="100%" alt="The eight Stage effects animated on a 24-LED strip at 128 BPM">
</p>

| Effect | What it does |
|---|---|
| Phaser | One wave shape (sine, ramps, square, triangle) rolling through the LEDs with a phase spread, split into groups, blocks or mirrored wings |
| Wing chase | A hard-edged chase on the beat: across, back, out from the centre, in from the ends or bouncing, with a tail |
| Shuffle chase | Every LED or block flashes once per cycle in a random order, then fades |
| Colour bump | Steps through the colour list on the beat, cut or crossfaded, all together, odd/even, by halves or cascading |
| Build and drop | A strobe that speeds up as the light fills out from the centre, a blackout, then a full hit that fades |
| Blinder hit | White hits that cool through amber to red like tungsten lamps: together, alternating, random or chasing across fixtures |
| Fan rays | Narrow beams that fan open and closed, sweep or rotate from below, above or the centre |
| Centre burst | Rings that burst out from the centre, a random point or one end |

All of them share a **Layout** section: **Run over: Each child element** gives every zone, fan or group member its own copy, and **Children are rings** wraps patterns round fans. **Order from** chooses between Display setup positions and LED order.

<sub>The previews above are drawn from the design reference maths on a single strip, with the strobe slowed down for the page. The plugin's own output follows the same ideas but differs in detail.</sub>

## Build from source

You need:

- **Qt 6.8.3** for MSVC 2022, 64-bit (`msvc2022_64`)
- **Visual Studio 2022 Build Tools**
- **jom** (optional, for faster builds)

The few OpenRGB headers the plugin needs are bundled in `sdk/` (see `sdk/README.md`), so no OpenRGB checkout is required.

```
build.bat [clean]
```

The output is `release\OpenRGBSequencerPlugin.dll`. To install it, close OpenRGB and run `install.ps1`, which copies it to `%APPDATA%\OpenRGB\plugins\`.

GitHub Actions ([`.github/workflows/build.yml`](.github/workflows/build.yml)) builds the plugin and runs the fxtest render and hook tests on every push and pull request. Each run keeps the DLL as a downloadable artifact, and publishing a release attaches the DLL, its SHA-256 checksum, `LICENSE` and `THIRD_PARTY_NOTICES.md` to it.

<details>
<summary><b>Testing</b></summary>

<br>

`tools/fxtest` is a headless test program, built with `tools\fxtest\build.bat`. It is not part of the plugin.

- **Render test.** It builds a test display: a 22×6 keyboard, a 60-LED strip and a 24-LED fan ring, plus test audio and marks. It renders every effect on each of them and reports crashes, empty output and render time.
- **Change-hook test.** `fxtest --hooks` checks that the Vixen-style property links behave as Vixen's setters do.
- **Vixen import test.** `fxtest --vixen <Vixen folder> [out folder]` imports every sequence, checks the `.rgbseq` round trip, and renders up to three effects of each type per sequence on a display with one strip per Vixen controller. With an out folder it writes the converted files there. `FXTEST_UNIVERSE_MAP=file.json` also prints the device suggestions.
- **Schema dump.** `fxtest --schema` prints every effect's property keys, types and enum names as JSON. `Core/VixenImportTables.inc` is generated from it and the Vixen sources (Vixen's enum orders, data members and .NET known colours).

| Option | What it does |
|---|---|
| `fxtest <EffectId> Key=json...` | Renders one effect with properties overridden |
| `FXTEST_DUMP=target:frame` | Prints that frame's LEDs |
| `FXTEST_AUDIO=file.mp3` | Uses a real song instead of the test audio |

</details>

## Vixen parity

Vixen has 58 effect modules. **47 are ported**. The other 11 drive DMX fixtures (moving heads, gobos, lasers, radio text), which RGB devices don't have.

| Group | Ported effects |
|---|---|
| Basic Lighting | Alternating, Candle, Chase, Dissolve, LipSync, Pulse, SetLevel, Spin, State, Strobe, Twinkle, Wipe |
| Pixel Lighting | Balls, Bars, Border, Butterfly, Circles, ColorWash, CountDown, Curtain, Fire, Fireworks, Garlands, Glediator, Life, Liquid, Meteors, Morph, Pattern, Picture, PinWheel, Plasma, Shapes, Shockwave, Snowflakes, SnowStorm, Spiral, Spirograph, Text, Tree, Video, VUMeter, VerticalMeter, Wave, Waveform, Whirlpool |
| Device | Launcher (runs a program when playback reaches the effect) |
| **Not applicable** | CustomValue, Fixture, FixtureStrobe, Frost, Gobo, LineDance, Prism, RDS, SetPosition, SetZoom, SpinColorWheel |

Every ported effect was compared with the Vixen source line by line (by Claude; see [AI disclosure](#ai-disclosure)).

<details>
<summary><b>Known deviations from Vixen</b></summary>

<br>

**Shared across effects**

- **Randomness.** Effects use a seeded generator, so a render repeats exactly. Vixen's random sequence is not reproduced, but the order of random calls is.
- **Discrete-colour elements.** Vixen's colour splitting for single-colour lights is left out, because every OpenRGB LED is RGB.
- **Property links.** Where Vixen's setters change other properties, the plugin does the same when you edit in the Effect tab:
  - Bars resets Motion and Speed when you change Bar Type.
  - Pattern's Advanced Sizing copies sizes across, and brick and weave values stay in step.
  - Picture's Checkers tile switches to Custom Colour.
  - Video resets Quality for a new file, and Stretch To Grid clears Maintain Aspect.
  - Whirlpool copies its settings into each whirl.

  The links don't run when a file or preset loads, matching Vixen's loading.
- **Visibility that depends on the target.** Chase, Spin, Wipe and Fire show "Levels Deep" and their per-element option only for targets more than two levels deep, as in Vixen.
- **Crash cases.** Where Vixen would throw (divide by zero, empty colour lists, missing files), the port draws nothing or clamps instead.
- **Fonts.** Text and CountDown are drawn with Qt rather than GDI+, so glyphs are close but not pixel-identical. Underline and strikeout are not supported.

**Individual effects**

- **Video** decodes with Media Foundation instead of ffmpeg and caches frames in memory (up to 768 MB). Frame picking can differ by one frame at the edges.
- **Picture** and **Video** use media files from where they are; Vixen copies them into its own folder. Multi-page TIFFs use only the first page.
- **LipSync**
  - Phoneme picture maps are set in the effect: one image per phoneme, or a folder of `<PHONEME>.bmp` files such as an existing Vixen map.
  - Face mapping is a per-effect list rather than a Face property on each element.
- **Liquid** uses a built-in particle simulation in place of the LiquidFun library Vixen wraps. It behaves the same way but is not bit-identical. Elastic and spring particle pairs are not simulated.
- **Morph** shapes are entered as point lists in an item list rather than drawn in Vixen's polygon editor. Solid and outline shapes are drawn by the plugin's own rasteriser, which is close to GDI+ but not pixel-identical.
- **State.** Definitions live in Display setup instead of a per-element property. Vixen's timeline text visual is not drawn.

**Not ported:** Vixen's timeline thumbnails for each effect, and the ZedGraph-based editors (LGPL).

</details>

## AI disclosure

All of this project was produced by **Claude**, Anthropic's AI model, working in **Claude Code**: the C++ code, the Vixen 3 ports and the line-by-line comparison with the Vixen sources, the Stage effects, the test harness, this README and its artwork.

The project owner decided what to build, directed the work, and tested the plugin in OpenRGB on real RGB hardware. The code has not had an independent human code review.

That means it may contain mistakes a careful human author would have caught. If something renders differently from Vixen, crashes or misbehaves on your devices, please [open an issue](https://github.com/DJMalachite/OpenRGB-Sequencer/issues).

## Licence

OpenRGB Sequencer is free software, released under the **GNU General Public License, version 2 or later** (GPL-2.0-or-later), the same licence as OpenRGB:

> This program is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation; either version 2 of the License, or (at your option) any later version.
>
> This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

The full text of version 2 is in [`LICENSE`](LICENSE).

- It builds against the OpenRGB plugin headers (GPL-2.0-or-later), bundled in `sdk/`.
- It includes [nlohmann/json](https://github.com/nlohmann/json) (MIT), which comes with those headers.
- It uses Qt 6 (LGPL-3.0) through the copy that ships with OpenRGB.
- Most effects, and the Shapes and Picture effects' built-in shapes and tiles, come from [Vixen 3](https://github.com/VixenLights/Vixen) (BSD-style licence).
- The README artwork embeds Fredoka, Saira, Saira Condensed and JetBrains Mono (SIL Open Font License 1.1).

See [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for the full notices. Release downloads include `LICENSE` and `THIRD_PARTY_NOTICES.md` next to the DLL.

<p align="center"><sub>Styled with the DJMalachite design system.</sub></p>
