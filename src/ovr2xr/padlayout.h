// padlayout.h - the controller layout in use (common/padlayout_logic.h): the player's choice, or what is in the hands. Log: [LAYOUT].
#pragma once

namespace dlvr {

extern int ControllerLayout;    // controller_layout: padlayout::Layout, 0 = automatic
extern int CaptureButton;       // capture_button: shot::Pick, 0 = B

const char* PadLayoutSeenName();   // the controllers in the hands, in words; null = none seen yet
void PadLayoutPoll();           // pad thread, every poll, before any button is read; writes dlvr\headset.txt for the launcher when the controllers change
bool UtilityBumperOn();         // the left bumper is the grappling hook / UV lamp (else the left trigger is)
bool LeftJobOnY();              // a short press of Y does the left hand's reload / fuse (no D-pad)

}  // namespace dlvr
