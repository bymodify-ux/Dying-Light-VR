// menu_list.h - EVERYTHING THE VR COMFORT, HOLSTERS AND HUD TABS OFFER (Jay 2026-12-16: "remove the bundle of settings we have. The vast
// majority of the latest updates will be defaults in the build, so we can lower the options count in the menu drastically, and provide a more
// plain english description"). The rows, their order, their sections and their words are here and nowhere else; the label and help in the settings
// table (ovr2xr.cpp) are for us. A setting that is not here is not shown: its value in ovr2xr.txt is still read and still acts.
// `advanced` = only with the Advanced button on. tools/menu_schema.py writes the launcher's list from this file: keep one row per line.
// A NEW FEATURE GETS A ROW HERE only when a player would want to choose it, or while it is new enough to need an off switch.
#pragma once

namespace dlvr::menulist {

enum Page { kComfort, kHolsters, kHud };
struct Row { const char* key; Page page; const char* section; bool advanced; const char* label; const char* help; };

constexpr Row kRows[] = {
    // ---- VR Comfort ----
    { "comfort_turn_mode", kComfort, "Moving", false, "Turning", "Snap turns you in steps. Smooth turns you steadily. Snap is easier on the stomach." },
    { "comfort_snap_angle", kComfort, "Moving", false, "Snap step", "How far one flick of the stick turns you." },
    { "comfort_body_follows_head", kComfort, "Moving", false, "Walk where you look", "Your character turns with your head, so pushing the stick forward walks where you look." },
    { "roomscale_enable", kComfort, "Moving", false, "Real steps move you", "Walk around your room and your character walks too. Off: only the stick moves you." },
    { "physical_crouch_enable", kComfort, "Moving", false, "Crouch with your body", "Crouch for real to sneak, or duck while sprinting to slide. Bending over to pick something up does not count." },
    { "climbing_enable", kComfort, "Moving", false, "Climb with your hands", "Grip a ledge or a wall with an empty hand and pull yourself up." },
    { "leap_help", kComfort, "Moving", false, "Parkour help", "Helps you jump to, grab and climb onto pole tops, signs and street lamps. Off: the game's own jumps." },
    { "grapple_aim_hand", kComfort, "Moving", false, "Grappling hook hand", "The hand that aims the grappling hook." },
    { "grapple_rope_swing", kComfort, "Moving", false, "Swing on the grappling hook", "Keep holding the button after the throw to hang on the rope and swing." },

    { "controller_layout", kComfort, "Hands", false, "Controllers", "Automatic finds out which controllers you hold and sets the buttons for them. Pick one yourself if the buttons are wrong." },
    { "dominant_hand", kComfort, "Hands", false, "Main hand", "The hand your drawn weapon goes to." },
    { "swap_sticks_buttons", kComfort, "Hands", false, "Swap sticks and buttons", "For left-handed players: the two sticks, their clicks and the face buttons trade controllers. Grips and triggers stay." },
    { "calib_posture", kComfort, "Hands", false, "You play", "Standing or seated. Used when you press Calibrate my arms." },
    { "finger_track", kComfort, "Hands", false, "Fingers follow yours", "Empty hands copy your fingers on the controller." },
    { "buggy_hand_steer", kComfort, "Hands", false, "Steer the buggy by hand", "Grip the steering wheel to steer. The stick works as well." },
    { "comfort_hand_steady", kComfort, "Hands", false, "Steady hands", "Takes the small shakes out of your aim." },
    { "comfort_hand_steady_strength", kComfort, "Hands", true, "Steady hands: strength", "Higher is steadier, but slow movements lag a little." },
    { "comfort_hand_steady_response", kComfort, "Hands", true, "Steady hands: response", "Higher lets go of the smoothing sooner when you move fast." },
    { "comfort_melee_steady", kComfort, "Hands", true, "Steady hands: melee", "The same for melee weapons. Keep it low." },

    { "physics_system", kComfort, "Fighting and physics", false, "Real physics", "Weight, real weapon contact, grabbing and throwing things, dragging bodies. Off: the game's own fighting and props." },
    { "physical_damage_scale", kComfort, "Fighting and physics", false, "Melee damage", "How much your hits hurt. 1 is normal, 2 is double." },
    { "fist_xray_rate", kComfort, "Fighting and physics", false, "Bone-breaking punches", "How often a hard punch shows the bones crack." },
    { "gun_recoil", kComfort, "Fighting and physics", false, "Gun recoil", "How hard guns kick in your hands. 0 is none, 1 is normal." },
    { "gun_throw_enable", kComfort, "Fighting and physics", false, "Throw guns", "Let go of a gun with a push to throw it. Off: guns never leave your hand by accident. Melee weapons still throw." },
    { "death_lose_hand_weapon", kComfort, "Fighting and physics", false, "Lose your weapon when you die", "When you die, the weapon in your hand is gone. Your holsters and your inventory are kept." },
    { "player_tip_hurt", kComfort, "Fighting and physics", false, "Spikes hurt you", "Slamming your hand onto a spike or a blade costs a little health." },
    { "gravity_gloves", kComfort, "Fighting and physics", false, "Gravity gloves", "Reach out and point your open palm at a weapon on the ground until a halo rings it. Grip, yank your hand back, then let go and grip again to catch it." },
    { "gravity_glove_loot", kComfort, "Fighting and physics", false, "Gravity gloves pull loot", "The gloves also pull items out of an open chest or trunk, and pickups lying about." },
    { "gravity_glove_arc", kComfort, "Fighting and physics", false, "Gravity glove arc", "An arc of light from your open palm to the weapon the gravity gloves point at." },
    { "loot_by_hand", kComfort, "Fighting and physics", false, "Search by hand", "Hold your hand on a body or a bag and grip to search it." },
    { "lid_by_hand", kComfort, "Fighting and physics", false, "Open lids by hand", "Grip the lid of a chest or a car boot and lift it." },

    { "hide_game_crosshair", kComfort, "View", false, "Hide the crosshair", "Removes the game's dot and brackets from the middle of your view." },
    { "headlamp_follows_gaze", kComfort, "View", false, "Headlamp follows your head", "The lamp shines where you look." },
    { "rig_cutscene_standdown", kComfort, "View", false, "Game moves your arms in cutscenes", "On: your arms play the scene. Off: they stay yours." },
    { "rig_finisher_standdown", kComfort, "View", false, "Game moves your arms in finishers", "On: your arms play takedowns and stun kills. Off: they stay yours." },
    { "uv_lamp_in_hand", kComfort, "View", false, "UV light comes from your hand", "On: pull the trigger at your left collarbone to hold the UV lamp and point it. Off: the same trigger lights it from your head, where you look." },
    { "cutscene_screen", kComfort, "View", false, "Cutscenes on a screen", "Cutscenes play on a big screen in front of you instead of moving your view." },

    { "shot_button", kComfort, "Testing", false, "Take pictures", "The button below saves a picture of what you see. If that button already does something, hold it half a second. Folder: DyingLightVR_Screenshots, next to the game." },
    { "video_button", kComfort, "Testing", false, "Record 10 s videos", "The button below records 10 seconds with the game's sound. A short buzz: it records. A long buzz: done. Then wait 2 seconds. No pictures while this is on. Folder: DyingLightVR_Videos, next to the game." },
    { "capture_button", kComfort, "Testing", false, "Picture and video button", "B is free while you walk. The sticks still kick and sprint on a short press. With Y, a short press takes the picture. Missing on your controllers: B is used." },
    { "prop_spiked_loose", kComfort, "Testing", false, "Spiked barrels can move", "Barrels with steel bars can be pushed, rolled and thrown, and their spikes hurt what they hit. Turn off if the game crashes near them, then load your save again." },

    // New or risky physics, each with its own off switch while we test. A row goes when its feature has held up.
    { "weapon_body_contact", kComfort, "If physics misbehaves", true, "Weapons stop on things", "Turn off if a weapon jumps or gets stuck on bodies." },
    { "player_body_solid", kComfort, "If physics misbehaves", true, "Held things stop at your body", "Turn off if something you hold behaves badly near you." },
    { "prop_hold_joint", kComfort, "If physics misbehaves", true, "Steady grip on objects", "Turn off if grabbing things has become worse. The older grip is used." },
    { "prop_open_real", kComfort, "If physics misbehaves", true, "Things go into buckets", "Turn off if the game crashes near buckets or barrels, then load your save again." },
    { "prop_shape_fit", kComfort, "If physics misbehaves", true, "Objects have their true shape", "Turn off if the game crashes near chairs, tires or signs, then load your save again." },
    { "prop_box_limit", kComfort, "If physics misbehaves", true, "Limit big piles", "Far things in a big pile get a simpler shape, so the game stays smooth. Turn off if the game crashes near piles." },
    { "prop_over_head", kComfort, "If physics misbehaves", true, "Buckets go on heads", "Turn off if the game crashes, or a bucket on your own head feels bad." },
    { "prop_impale", kComfort, "If physics misbehaves", true, "Things stay on spikes", "Turn off if the game crashes near steel bars, then load your save again." },
    { "prop_cart", kComfort, "If physics misbehaves", true, "Shopping carts roll", "Turn off if the game crashes near a cart, or carts behave badly." },
    { "weapon_own_body", kComfort, "If physics misbehaves", true, "Weapons rest on your body", "Turn off if your own body pushes a weapon away when you aim or swing." },
    { "prop_big_push", kComfort, "If physics misbehaves", true, "Push big crates", "Turn off if large crates move when they should not." },
    { "weapon_flight", kComfort, "If physics misbehaves", true, "Thrown things hit hard", "Turn off if the game crashes when something you throw or kick hits an enemy." },
    { "prop_kick", kComfort, "If physics misbehaves", true, "Kicks move things", "Turn off if kicking causes trouble. Enemies still take your kicks." },

    { "rig_grip_pitch_deg", kComfort, "Hand position", true, "Right hand: bend up or down", "Degrees. 0 is normal." },
    { "rig_grip_yaw_deg", kComfort, "Hand position", true, "Right hand: bend sideways", "Degrees. 0 is normal." },
    { "rig_grip_roll_deg", kComfort, "Hand position", true, "Right hand: twist", "Degrees. 0 is normal." },
    { "rig_hand_offset_r_fwd_cm", kComfort, "Hand position", true, "Right hand: forward or back", "Centimetres. Plus is forward." },
    { "rig_hand_offset_r_up_cm", kComfort, "Hand position", true, "Right hand: up or down", "Centimetres. Plus is up." },
    { "rig_hand_offset_r_right_cm", kComfort, "Hand position", true, "Right hand: right or left", "Centimetres. Plus is right." },
    { "rig_left_grip_pitch_deg", kComfort, "Hand position", true, "Left hand: bend up or down", "Degrees. 0 is normal." },
    { "rig_left_grip_yaw_deg", kComfort, "Hand position", true, "Left hand: bend sideways", "Degrees. 0 is normal." },
    { "rig_left_grip_roll_deg", kComfort, "Hand position", true, "Left hand: twist", "Degrees. 0 is normal." },
    { "rig_hand_offset_l_fwd_cm", kComfort, "Hand position", true, "Left hand: forward or back", "Centimetres. Plus is forward." },
    { "rig_hand_offset_l_up_cm", kComfort, "Hand position", true, "Left hand: up or down", "Centimetres. Plus is up." },
    { "rig_hand_offset_l_right_cm", kComfort, "Hand position", true, "Left hand: right or left", "Centimetres. Plus is right." },

    // ---- Holsters (below the page's own buttons) ----
    { "weapon_holster_experimental", kHolsters, "Holster options", false, "Weapon holsters", "Keep weapons on your shoulders and hips. Either hand can draw and put away." },
    { "vest_enable", kHolsters, "Holster options", false, "Chest vest", "Slots on your chest for medkits, food, drinks, boosters and throwables." },
    { "satchel_enable", kHolsters, "Holster options", false, "Satchel", "Reach behind your hip to store what you hold." },
    { "holsters_persist", kHolsters, "Holster options", false, "Holsters remember", "Your weapons and vest items are back in place the next time you play." },
    { "holster_magnet", kHolsters, "Holster options", false, "Easy holstering", "A free holster catches your weapon from further away." },
    { "holster_rings", kHolsters, "Holster options", false, "Show holsters", "A faint ring shows a holster when your hand is near it." },
    { "grip_to_hold", kHolsters, "Holster options", false, "Let go to drop", "A weapon stays in your hand only while you grip it. Off: it stays until you put it away." },
    { "gun_return_holster", kHolsters, "Holster options", false, "Dropped guns come back", "A gun you let go of returns to its holster." },
    { "holster_release_speed", kHolsters, "Holster options", true, "Holster release", "How far you must open your hand to holster. 1 is the least." },

    // ---- HUD (the Wrist HUD section draws itself) ----
    { "ui_hud_hide", kHud, "HUD", false, "Hide the HUD", "Shows no HUD at all, for recording." },
    { "ui_hud_follow", kHud, "HUD", false, "HUD follows you", "The HUD glides back in front of you when you turn away from it." },
    { "ui_hud_scale", kHud, "HUD", false, "HUD size", "1 is the game's own size." },
    { "ui_hud_distance_m", kHud, "HUD", false, "HUD distance", "Metres in front of you." },
    { "ui_hud_height_m", kHud, "HUD", false, "HUD height", "Metres above or below your eyes. Minus is lower." },
    { "ui_hud_x_m", kHud, "HUD", false, "HUD left or right", "Metres. Minus is left." },
    { "ui_hud_follow_deg", kHud, "HUD", true, "HUD follows after a turn of", "Degrees." },
    { "ui_hud_follow_delay_ms", kHud, "HUD", true, "HUD waits before it follows", "Thousandths of a second." },
    { "ui_wheel_distance_m", kHud, "HUD", true, "Selection wheel distance", "Metres in front of you." },

    { "ui_panel_distance_m", kHud, "Menus", false, "Menu distance", "Metres in front of you. Used the next time a menu opens." },
    { "ui_panel_height_m", kHud, "Menus", false, "Menu height", "Metres above or below your eyes. Minus is lower." },
    { "ui_panel_scale", kHud, "Menus", false, "Menu size", "1 is the normal size." },
    { "ui_panel_tabs_up_m", kHud, "Menus", true, "Inventory and map: height", "Metres above the pause menu." },
    { "ui_panel_tabs_x_m", kHud, "Menus", true, "Inventory and map: left or right", "Metres. Minus is left." },

    { "inworld_prompts", kHud, "Prompts and markers", false, "Prompts on the object", "Open, Take and Search are shown on the thing itself." },
    { "ui_objmark_always", kHud, "Prompts and markers", false, "Always show the quest marker", "Off: it shows only when the game shows it." },
    { "ui_prompt_size", kHud, "Prompts and markers", true, "Prompt size", "1 is about 15 cm wide." },
    { "ui_prompt_brightness", kHud, "Prompts and markers", true, "Prompt brightness", "Higher is brighter." },
    { "ui_objmark_size", kHud, "Prompts and markers", true, "Quest marker size", "The same size at any distance." },
    { "ui_vismark_size", kHud, "Prompts and markers", true, "Enemy marker size", "The marker over an enemy that is noticing you." },
    { "ui_throwmark_size", kHud, "Prompts and markers", true, "Throw marker size", "The arrows that show where a throw lands." },
};
constexpr int kRowCount = static_cast<int>(sizeof(kRows) / sizeof(kRows[0]));

}  // namespace dlvr::menulist
