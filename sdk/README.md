# Bundled OpenRGB SDK headers

The plugin talks to OpenRGB only through these headers, copied unchanged from
OpenRGB 1.0 (commit 81bbe18a84c2e507006f19dd252e397e40a56bfe, "OpenRGB version 1.0"):

- `OpenRGBPluginInterface.h`, `ResourceManagerCallback.h`, `filesystem.h`
- `RGBController/RGBControllerInterface.h`
- `dependencies/json/nlohmann/json.hpp` (nlohmann/json, MIT)

OpenRGB is GPL-2.0-or-later; its licence is in `OpenRGB/LICENSE`.

The plugin API version must match the OpenRGB you run. To move to a newer
OpenRGB, copy the same files from that release over these and rebuild.
