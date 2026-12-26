// shot.h - a picture of what the headset shows, with a text of what is in the hands and near them at that moment (Jay 2026-12-16).
// Files: <game>\DyingLightVR_Screenshots\shot_<date>_<time>_<n>.jpg (both eyes side by side) and the same name .txt. Log: [SHOT].
#pragma once
#include <cstdint>

struct ID3D11Texture2D;

namespace dlvr {

extern bool ShotButton;   // shot_button: B takes a picture (shot_logic.h). Off by default

// Pad poll, with B's state: takes the picture when it is time. True = do B's own job now (the magazine, the fuse), once.
bool ShotButtonPoll(bool allowed, bool down, bool hasJob);
// The same for any other button (capture_button, shot::Pick; own = shot::Own). True = the mod and the game see it pressed.
bool CaptureOther(bool allowed, bool down, int own);
int ShotHud();                                    // the HUD pop-up (Jay 2026-12-18): 1 = a picture was taken in the last 2 s, 2 = it could not be saved, 0 = nothing
void ShotTick(uintptr_t player);                  // game thread, after the physics: writes down what is in the hands
void ShotImage(void* chain, ID3D11Texture2D* image, bool twoChains);   // render thread, an eye image that is complete and still ours

}  // namespace dlvr
