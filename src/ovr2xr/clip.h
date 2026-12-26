// clip.h - a 10 s video of what the headset's left eye shows, with the game's sound (Jay 2026-12-17). B starts it (shot.cpp), clip_logic.h says when.
// Files: <game>\DyingLightVR_Videos\clip_<date>_<time>_<n>.mp4, 1920x1080, up to 60 pictures a second, H.264 + AAC. Log: [CLIP].
#pragma once
struct ID3D11Texture2D;

namespace dlvr {

extern bool VideoButton;   // video_button: B records a clip. Off by default

void ClipPress();          // pad thread: B. Nothing while a clip runs, is written, or ended less than 2 s ago
// The HUD pop-up (Jay 2026-12-18): 0 nothing, 1 starting, 2 recording (secLeft = seconds left), 3 saving, 4 saved (2.5 s), 5 failed (2.5 s).
int ClipHud(float* secLeft);
void ClipPoll();           // pad thread, every poll: tells the hand that it began / is over
void ClipImage(void* chain, ID3D11Texture2D* image);   // render thread, an eye image that is complete and still ours

}  // namespace dlvr
