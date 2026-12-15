# Third-party notices

## Vixen 3

The effect renderers in `Effects/Fx*` (all except the Stage effects in
`FxStageChases.cpp` and `FxStageHits.cpp`, which are original), the audio
helpers in `Effects/AudioHelper.*`, the curve and colour-gradient maths in
`Core/Curve.*` and `Core/ColorGradient.*`, the layer mixing filters in
`Core/Sequence.cpp`, the pixel-effect framework in `Effects/EffectBase.*` and
the Vixen importer in `Core/VixenImport*` are C++ ports of the Vixen 3 sources
(https://github.com/VixenLights/Vixen). The Shapes effect's SVG shapes
(`Effects/FxShapesSvgData.h`) and the Picture effect's tile images
(`Effects/FxPictureTiles.h`) are copied from Vixen 3. All of this is used
under the following licence:

```
Copyright 2023 Vixen Team

Vixen is free to use.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

* Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.

* Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the
  documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY,
OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS;
OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

Vixen's own third-party components (NLog, DockPanelSuite, Newtonsoft.Json,
NShape, ZedGraph and the Apache-2.0 NumericTextBox) were **not** ported or
included. The curve and gradient editors here are new code.

## OpenRGB

The plugin builds against the OpenRGB plugin API headers (GPL-2.0-or-later),
as every OpenRGB plugin does.

## nlohmann/json

`sdk/OpenRGB/dependencies/json/nlohmann/json.hpp` is bundled with the OpenRGB
headers and compiled into the plugin. It is used under the MIT licence:

```
MIT License

Copyright (c) 2013-2023 Niels Lohmann

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Qt

Qt 6 (LGPL-3.0) is used through the copy that ships with OpenRGB. The plugin
links to it dynamically and bundles none of it.

## Fonts in the README artwork

The SVG images in `docs/readme/` embed these fonts as web font files, all
under the SIL Open Font License 1.1 (https://openfontlicense.org). The copyright
lines are as given in each font file:

- Fredoka: Copyright 2016 The Fredoka Project Authors
  (https://github.com/hafontia/Fredoka-One)
- Saira: Copyright 2020 The Saira Project Authors
  (https://github.com/Omnibus-Type/Saira)
- Saira Condensed: Copyright 2016 The Saira Project Authors, with Reserved
  Font Name "Saira"
- JetBrains Mono: Copyright 2020 The JetBrains Mono Project Authors
  (https://github.com/JetBrains/JetBrainsMono)

They are used only in those images, not in the plugin.
