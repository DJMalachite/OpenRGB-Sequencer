# Third-party notices

## Vixen 3

The effect renderers in `Effects/`, the curve and colour-gradient maths in
`Core/Curve.*` and `Core/ColorGradient.*`, the layer mixing filters in
`Core/Sequence.cpp` and the pixel-effect framework in `Effects/EffectBase.*`
are C++ ports of the Vixen 3 sources (https://github.com/VixenLights/Vixen),
used under the following licence:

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

## Qt

Qt 6 (LGPL-3.0) is used through the copy that ships with OpenRGB.

## Fonts in the README artwork

The SVG images in `docs/readme/` embed these fonts, all under the SIL Open
Font License 1.1 (https://openfontlicense.org):

- Fredoka, copyright 2016 The Fredoka Project Authors
- Saira and Saira Condensed, copyright 2016 The Saira Project Authors
- JetBrains Mono, copyright 2020 The JetBrains Mono Project Authors

They are used only in those images, not in the plugin.
