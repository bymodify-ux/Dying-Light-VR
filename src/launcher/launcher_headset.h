// launcher_headset.h - what the launcher reads about the headset and the controllers (Jay 2026-12-17: "The launcher should automatically detect the
// headset and set them accordingly"). Pure - tests/launcher_headset_test.cpp. Which buttons a controller gets: common/padlayout_logic.h.
#pragma once

#include <string>

#include "../common/padlayout_logic.h"
#include "launcher_json.h"

namespace dlvr::launcher {

// SteamVR writes the last headset it ran into config/steamvr.vrsettings: "LastKnown": { "HMDManufacturer": "Valve", "HMDModel": "Steam Frame" }.
inline bool SteamVrHeadset(const std::string& settings, std::string* maker, std::string* model)
{
    json::Value doc;
    std::string why;
    if (settings.empty() || !json::Parse(settings, &doc, &why)) { return false; }
    *maker = doc.Get("LastKnown").Get("HMDManufacturer").Str();
    *model = doc.Get("LastKnown").Get("HMDModel").Str();
    return !model->empty();
}

// The PC's OpenXR program from the path of its manifest (lower case).
inline std::string RuntimeName(const std::string& path)
{
    const auto has = [&path](const char* w) { return path.find(w) != std::string::npos; };
    if (has("steamxr")) { return "SteamVR"; }
    if (has("virtualdesktop") || has("virtual desktop")) { return "Virtual Desktop"; }
    if (has("oculus") || has("meta")) { return "Meta Link"; }
    if (has("pimax")) { return "Pimax"; }
    return "";
}

// dlvr/headset.txt, written by the mod: "controllers=frame".
inline padlayout::Layout SeenControllers(const std::string& text)
{
    const size_t a = text.compare(0, 12, "controllers=") == 0 ? 0 : text.find("\ncontrollers=");
    if (a == std::string::npos) { return padlayout::kAuto; }
    const size_t b = text.find('=', a) + 1;
    return padlayout::FromWord(text.substr(b, text.find_first_of("\r\n", b) - b));
}

inline const char* LayoutName(padlayout::Layout l)
{
    return l == padlayout::kIndex ? "Valve Index" : l == padlayout::kFrame ? "Steam Frame" : "Quest, Pico or Pimax";
}

// What "Automatic" comes to: what the game saw, else what usually goes with the headset.
inline padlayout::Layout AutomaticLayout(padlayout::Layout seen, const padlayout::Guess& g) { return seen != padlayout::kAuto ? seen : g.layout; }

}  // namespace dlvr::launcher
