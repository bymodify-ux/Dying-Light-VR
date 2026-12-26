// neareyes.h - what hangs on the player's own body and comes so near the eyes that the view cuts it open (near plane: 5 cm, about 10 cm in the corners
// of the picture) is not drawn until it is clear again (M6, 2026-12-17, picture 22: the rifle on the shoulder, bent over it; 29 - 35: the smoke grenade
// on the vest). Only the picture: the slot, its zone and its item stay. Setting: near_eyes_hide. Log: [NEAR EYES].
#pragma once
#include "neareyes_logic.h"

namespace dlvr {

extern bool NearEyesHide;   // near_eyes_hide - DEFAULT ON

struct NearEyes { bool off = false; neareyes::State st; neareyes::Track tr; };
// Game thread, every update for a model that should be seen. copy = the IControlObject (PromptModel object - 40). True = not drawn now.
bool NearEyesCut(NearEyes& s, void* copy, const char* mesh, const char* where);

}  // namespace dlvr
