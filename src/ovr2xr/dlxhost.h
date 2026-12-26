// dlxhost.h - DLX layer 2: the plugin host inside the VR layer (docs/plans/2026-12-13-script-extender-design.md; the ABI plugins build
// against is src/dlx/dlx_api.h). Game thread only.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool DlxPlugins;       // dlx_plugins: load DW\dlx\plugins\*.dll (an empty folder loads nothing)
extern bool DlxNativeSpike;   // dlx_native_spike: X0-c - register a native method on the player's class and have the engine call it

// Each local-player update (fistswap.cpp, after the prop index): first call loads the plugins; then the queued tasks and DLX_MSG_FRAME.
void DlxTick(uintptr_t player);
// physdmg.cpp's hit (PhysDmgBeginHit): every registered modifier in turn; returns the multiplier the game's hit carries.
float DlxHit(int hand, const char* mesh, int feature, float speed, float energy, float physical, float multiplier);

}  // namespace dlvr
