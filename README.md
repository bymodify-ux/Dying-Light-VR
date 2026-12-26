*Install**
1. Back up your saves.
2. Unpack the whole zip into its own folder (not the game folder, not Program Files).
3. Run DyingLightVR_Launcher.exe and press Install or Update. Windows may warn you, because it is not signed.
4. Put on your headset and press Launch in VR.

The Physics Fork - Test me please! Nearly there.
My goal here was to provide realism with props, weapons, and bodies. But, I still wanted to keep the fast paced arcade style action. It's still a dangerous world. And because of all the additional interactions, there are so many more opportunities to have fun, or die.

Both hands are...hands. No more dominant left or right. You choose in game, naturally. This means dual wielding...anything.

You should be able to block human enemies attacks. Some attacks may get through your bock depending on how you hold the weapon, but will do less damage, and some may drain your stamina and do no damage.

Additional holsters were developed with the intention for the game to be controller agnostic. The UV lamp now sits on the collarbone holster as a usable item. This will be easier in DL2 because it already has a handheld UV lamp. Here, we had to create a new one. 
Current use in this update, on the Steam Frame controls - Grapple fires from the left bumper. Grab the UV lamp from your left collarbone and pull the trigger to light it. The trigger at your temple turns on the flashlight.

**Needs testing on Quest and other controllers!** I have only tested this on the Steam Frame, which has extra bumpers and buttons. Controllers without bumpers fire the grapple from the left trigger instead, except when your hand is at the flashlight or the UV lamp. If you play on one of these, please let me know what works and what doesn't.

Grip to hold ~ optionable toggle. But I highly recommend you leave it on, so you more easily use the other fun interactions, like kicking live grenades at enemies. Comes with gravity gloves because you will be losing weapons, alot! 

Weapons no longer clip through zombies or objects. They react to their bodies. Some in world props do the same. You can now place a bucket on top of a zombies head, or a tire. I am working on reducing zombies vision based reactions when a bucket is on their head, but they will still react to noise...should make for hilarious clips.

You can pick up and throw props at zombies. WWE smackdown style, pick up that chair and smash some heads. It will do real damage and can kill.

Zombies bodies still have weight, and inertia, even when they are dead. Chop off a leg, or an arm, use it as a weapon. 

Props have weight and inertia. Roll a barrel down the hill and it will knock zombies down. Drop something heavy off a ledge and it can crush and kill enemies. Think...The most creative kill award from Zombieland.

Your weapons, grenades, and throwables are props. Activate a grenade in either hand, drop it, and kick it to fling it towards enemies. Providing a very, very nice xray explosion. Same for your melee weapons. Throw or drop and kick. 

Explosives - Click to activate. In either hand, you will activate the explosive before throwing or dropping it, if you want it to explode. Because the gripping can get a bit..wonky, I thought this was a safer handling. And it turned out more fun! When I have the right setup of room and zombies, I can grab the grenade off my chest holster, activate it, and drop it to kick with my foot. Launching it into the pile of zombies for a very satisfying xray slowmo explosion. 

Accidently drop a weapon on the ground? Kick it towards the enemies and it should still impale and damage them. 

Throw hands b***ch. Your fist are weapons. Both of em. Drop or holster your weapons and get personal with the zombie who looked at you sideways, or with half his face missing. I had fun knocking a zombie in the head, and when the slow-mo xray activated, shooting that same zombie in the head with my pistol in the other hand. 

Armory - a cheats menu option to spawn all the weapons, matrix style in front of you. This was mainly for testing purposes. But I decided to leave it in. Toggleable on/off in the VR menu if you want to avoid that ingame itch to open the armory and grab whatever you want.

Holsters updates ~ Drag items to your stomach to drop into inventory. Chest, belt, leg, and shoulder holsters are a bit easier to use and more consistent. Configurable holster options. Toggle the option within the ingame VR menu to grab and hold, and move your holsters around your body however you wish. 4 Chest holster, that can hold utilities, throwables, health, boosters, and pistols. A Pistol takes up two chest slots though. There are two belt holsters, just above the leg holsters, that also hold pistols or other throwables only. This keeps the holsters from getting too confused. 

Parkour - in VR this is actually hard. In the original game, your body would naturally swing or jump from pole to pole/ledge while in a heated chase. In VR, this was basically gone. We tried to bring this back in a slight manner. On poles, or ledges, that your 2 version would naturally cling to, so long as you jumped towards it, we are now magnetizing towards in VR. This should make parkour feel better in VR.

Steam Frame compatibility - All buttons have use now, no buttons overlap, and because it is a controller, it opened up alot of accessibility options. Quest and other controller schemes still need testing with these updates and likely will need changes by other modders.

This should be co-op friendly....but, be warned, even claude is unsure how the props and new physics will work in the world with multiple players. If everything begins to multiply, you will likely see screen stutters and freezing before a crash. We tried to set it up so that a heavier prop can be carried be two players. I highly doubt this will work right now, but it's a fun idea. You could try tossing live grenades at each other like baseball practice though. 

Notes - props has been the most difficult to implement, along with true body physics. I implemented an in game screenshot feature and video feature, within the VR menu. This designates a button to automatically screenshot or record a 10 second clip, instead of having to go back to your keyboard or open a menu. If you run into any issues you can replicate, please switch the screenshot or video option on within the VR menu, and provide them with the log so we can try to make adjustments. Claude spent easily over 24 hours building out the props meshes and physics so far. And I have not been able to run through a full game yet. So please do send in details on where you are, and what props you think should be "alive", moveable, and able to damage enemies. After gaming, within the launcher, go to the "support" tab, click collect logs, and it will provide a file you can send over. Keep in mind, some props are stuck in the ground or in the world somehow. While they may move from the current deployment, I want to put them back in the ground and keep them fixed. These props popping in and out of the world can begin to cause lots of instability, because there is a TON of them. I simply want a prop you see in the open world, to be a real prop. Grab it to move it, knock it over, etc.. Nothing crazy...right? 

![Dying Light VR](assets/branding/banner.png)
# Dying Light VR

A native 6DoF OpenXR VR mod for Dying Light (Enhanced Edition): true stereo, motion controls, no helper program.

## The Physics Fork V1.3

**This is an unofficial fork of [Dying Light VR by bymodify](https://github.com/bymodify-ux/Dying-Light-VR) (version 1.2.7). It is not made or supported by the
original author: please report problems with it here, not there.** It is an early test version. For the stable mod, use the original.

The fork makes weapons, props and bodies physical: they have weight, they stop on what they hit, and almost everything you can pick up can be thrown, kicked or
used as a weapon, with either hand.

## Support

If you enjoy the Physics Fork, you can support my work on it here: **[V-Don on Ko-fi](https://ko-fi.com/vdon404836)**

**Please also support bymodify, the original author.** This fork would not exist without their mod: **[bymodify on Ko-fi](https://ko-fi.com/sadbxi_/tip)**

## Download

Get the newest zip from [this fork's Releases page](https://github.com/V-Don/Dying-Light-VR/releases), unpack all of it into one folder, run **DyingLightVR_Launcher.exe** from there and press **Install** (or
**Update**). The launcher also removes the mod, switches between VR and flatscreen, and changes the settings. **Check for updates** looks at this fork only; pre-releases have to be downloaded by hand.

## Instructions
**DO NOT INSTALL IN C:/PROGRAM FILES OR C:/PROGRAM FILES(X86)**

**THIS MOD IS CURRENTLY ONLY SUPPORTED FOR STEAM AND EPIC GAMES - GOG ENGINE ADDRESSES HAVE NOT BEEN TRANSLATED AT THIS POINT IN TIME - PIRATED VERSIONS ARE NOT SUPPORTED**
1. Download the zip from the releases and unpack all of it into one folder
2. Run the Launcher from that folder & hit install
3. Put on your headset, then hit Launch in VR.

## Credits

Dying Light VR is made by **bymodify**. Everything below is the original author's own text.

I'd like to thank the following people for their assistance & contributions to the mod, you're all loved:
- **Timguin**
- **Optimumbox**
- **Mamfro**
- **Pizza Parker**

- **"VR Hud and UI correct"** by **IMIG** (Nexus Mods, Dying Light mod 694) - the VR HUD and menu layout.
- **CheekyFoveatedDLSS** by **ClarkCheekyKent** - https://github.com/ClarkCheekyKent/CheekyFoveatedDLSS (GPL-3.0). The foveated DLSS / FSR shaders and controls are ported from it.
- **TheFreeMike** (thefreemike31) - physical climbing is ported from their patch.
- **leoamaro01** - the grappling hook's rope swing and aiming come from their fork.
- **Dear ImGui** by Omar Cornut (MIT).
- **puff** by Mark Adler (zlib licence).
- **NVIDIA DLSS** and **NVIDIA Image Scaling** (MIT). This software contains source code provided by NVIDIA Corporation.
- **AMD FidelityFX SDK** - FSR 3.1 / FSR 4 (MIT; its licence ships with the mod).
- **OpenXR SDK** by the Khronos Group (Apache 2.0).
- **All of my beta testers** (Sorry, there's so many of you <3)

## Support the original author

If you enjoy the mod and want to support further updates, here's my Ko-fi


<a href="https://ko-fi.com/sadbxi_/tip">
  <img src="assets/branding/kofi-support.png" alt="Support me on Ko-fi" width="320">
</a>

## Features

- Native VR for Dying Light: true stereo, full 6DoF head tracking, motion controllers. No helper program.
- Your real arms drive the character's arms, fitted to you by a short arm calibration (standing or seated). Finger tracking on empty hands.
- Physical melee: swing your weapon to hit. Swing down while falling onto an enemy for a Drop Attack.
- Throw your melee weapon or gun by letting go of the grip, and catch it out of the air with either hand. Throwables are thrown by hand too.
- Left-handed play: a Dominant Hand option, and any one-handed melee weapon or gun can be used in the left hand.
- Manual reload for every gun - magazines, shells, revolvers, the bow and crossbow, even the chainsaw.
- Two-handed grip for rifles, shotguns, pistols, the chainsaw and big melee weapons.
- Optional physical climbing: ledges, pipes, poles, ladders, towers and ziplines with your own hands.
- Swing on the grappling hook's rope (single player).
- Body holsters: weapons, items, ammo, healing and the flashlight at your shoulders, hips, chest and head. Weapon, throwable, arrow and bolt wheels.
- Hands on the world: shove and grab zombies, loot and drag bodies by hand, camouflage by hand, open chests and trunks, pull levers, fit safe-zone fuses, set trap boxes, start and steer the buggy with your hands.
- Quest objectives, enemy visibility markers, chase traps and prompts drawn at their real place in the world.
- Roomscale walking and physical crouching.
- HUD and menus on panels in 3D space, or on your wrists (optional Wrist HUD).
- Game changes: storms at any hour, a game hour of about 10 minutes, bigger stacks and backpack, more gore, and you load in at the last safe-zone bed you slept in.
- Alternate Frame Warp for high frame rates; DLSS, FSR 3.1, FSR 4 and TAA.
- A Cheats tab for messing around (everything off by default, single player only).
- A launcher: install, update, switch between VR and flatscreen, change settings, collect logs.

## Game options

In the launcher's VR Comfort tab, or in game in the mod menu (hold both thumbstick clicks for 2 seconds), on its VR Comfort and HUD tabs.

- **Turning:** snap (30 degrees, default) or smooth. The snap angle can be changed.
- **Dominant Hand:** Right (default) or Left. Left draws one-handed melee weapons, guns and throwables in your left hand, mirrors the holsters and swaps the triggers. Two-handed melee weapons, the bow and the crossbow are held as usual.
- **Physical climbing:** climb with your hands (off by default). Arm-swing sprint comes with it.
- **Grappling hook:** swing on the rope (on, single player only), and choose which hand aims it (right by default).
- **Body follows head:** your character turns with your head and body, and walks where you look (on by default).
- **Roomscale:** your real steps move your character (on).
- **Physical crouch:** crouch for real to crouch in game (on). Optional: slide when crouching while sprinting (off).
- **Flatscreen Cutscene Animations:** cutscenes keep the game's camera tilt; turn it off if that makes you uncomfortable (on).
- **Hand steadiness:** smooths small hand shake when aiming (on), with strength and response sliders, and a separate melee steadiness.
- **Hands on the buggy:** start the buggy with the key and steer it with your hands (on).
- **Finger tracking (empty hands):** your fingers follow yours on the controller (on).
- **Loot by hand** and **Open chests and trunks by hand** (both on).
- **Cutscene / Finisher arms from the game:** your arms play the game's own animation in cutscenes or finishers instead of following you (both off).
- **Arm calibration:** standing or seated.
- **Hand position and angle:** move or turn your hands to fit your controllers, or, in the in-game menu, do it for each weapon on its own (Hands & Arms, Advanced, "This weapon").
- **HUD:** the HUD and menus sit on panels in front of you; distance, height, size and whether the HUD follows you are all adjustable. Hide the HUD entirely if you like.
- **Objective markers:** shown with Survivor Sense and on a new objective, or all the time if you turn that on. Marker sizes can be changed.
- **Wrist HUD (optional, off by default):** health, minimap and weapon info on your wrists instead of in front of you.
- **Controls:** every button can be re-bound in the mod menu's Controls tab, and every holster zone can be moved and resized by hand.

## Graphics options

In the launcher's Config tab, or in game in the mod menu's Anti-Aliasing tab (restart the game after changing, except sharpening, Alternate Frame Warp and the desktop mirror).

- **Upscaler / anti-aliasing:**
  - **DLSS** (NVIDIA RTX): DLAA, Quality, Balanced, Performance, Ultra Performance.
  - **FSR 4** (AMD RX 9070 / 9060): Native AA, Quality, Balanced, Performance.
  - **FSR 3.1** (any modern GPU): Native AA, Quality, Balanced, Performance.
  - **TAA** (any GPU): native resolution, no upscaling - lighter, softer image.
  - The launcher recommends a mode for your graphics card on first install.
- **Alternate Frame Warp (AFW):** renders one eye per frame and rebuilds the other, for much higher frame rates. On by default; turn it off to render both eyes every frame.
- **Desktop mirror:** shows the game on your monitor (on).
- **Sharpening:** optional NVIDIA Image Scaling sharpening (off by default).
- **Texture sharpness:** anisotropic filtering, 2x to 16x (16x by default).
- **Lens crop** and **Foveated DLSS / FSR** (both off by default): performance options - skip the parts of the image your headset never shows, and render the edges of your view at lower quality.
- **Recommended:** lock your headset's refresh rate to one your PC can always hold; head turns judder if the game drops below it.
- The mod switches the game's Motion Blur, V-Sync, frame cap and NVIDIA effects off in VR automatically.

## Controls

Quest / Touch layout, default buttons, Dominant Hand set to Right. Valve Index: X = left A, Y = left B, Menu = press down on the left trackpad.

![Default controls and holsters](assets/branding/controls.png)

### Left controller

| Input | Action |
| --- | --- |
| Stick | Move |
| Stick click | Sprint (toggle) |
| Trigger | Use item (grappling hook, UV light). Grappling hook: hold to swing, let go to release |
| Grip | Tackle while sprinting / holsters / two-handed grip |
| X | Interact / pick up. Hold: Survivor Sense |
| Y | Hold: repair weapon |
| Menu | Inventory / map. Hold: pause, or start a challenge at its prompt |
| X+Y (STEAMVR ONLY) | Inventory / map. Hold: pause |

### Right controller

| Input | Action |
| --- | --- |
| Stick left / right | Turn |
| Stick click | Kick |
| Trigger | Shoot / use / grab throwable. On the grappling hook: reel in |
| Grip | Holsters. Swing and let go: throw the weapon you are holding |
| A | Jump / climb |
| B | Crouch / slide. Hold: re-fit your hands |
| Meta / Oculus button (hold) | Re-centre |

**Both stick clicks, hold 2 seconds:** open the mod menu.

Steam Frame's native OpenXR profile is requested when the runtime advertises `XR_VALVE_frame_controller_interaction`. Its left D-pad is passed through as the matching gamepad D-pad direction, and the left View button retains the existing menu-button behavior. The Controls tab can capture Steam Frame D-pad directions and View. The button layout follows the controllers in your hands (launcher > Controls, or VR Comfort > Controllers; it can be set by hand). Steam Frame: the left bumper is the grappling hook and UV lamp, D-pad left reloads a left-hand gun or lights a left-hand grenade. Quest, Pico, Pimax and Index: the left trigger with no weapon in the left hand, and a short press of Y. Only the Steam Frame has been tried in a headset.

### Holsters and gestures

| Where | Action |
| --- | --- |
| Right shoulder + right grip | Switch weapon. Hold: weapon wheel |
| Right hip + right grip | Swap item. Hold: throwables wheel |
| Right hip + right trigger | Use Throwable. Hold & Release to throw |
| Left hip + left grip | Ammo for manual reload |
| Left chest + left grip | Heal |
| Left side of your head + left grip | Flashlight |
| Left shoulder + left grip (crossbow) | Take a bolt. Hold: bolt wheel |
| Right shoulder + right trigger (bow) | Take an arrow. Hold: arrow wheel |

- **Melee:** swing the weapon - the trigger does not attack.
- **Throw and catch:** press the grip, swing and let go to throw your melee weapon or gun. Toss it up and grip it with either hand to catch it. The bow and crossbow are not thrown.
- **Reload:** every gun is reloaded by hand with your free hand.
- **Gun in the left hand:** the left trigger fires and the right trigger grapples. The holsters flip sides: weapon switch at the left shoulder, item swap at the left hip, ammo at the right hip, heal at the right chest, flashlight at the right side of your head. They flip back when the gun leaves your left hand.
- **Climbing (when turned on):** grip a ledge, pipe, ladder or cable. Pull down with both hands to climb up, let go mid-push to jump off. The left stick turns you around a pipe or pole.
- **Zombies:** grab them with the grips, and shove them with an open hand. Shove hard with both hands to break free from a grab.

### Experimental chest stow test

The default-off `vest_stow_probe` adds four adjustable chest stow zones. Enable it in the launcher's VR Comfort settings,
then adjust the zones under Controls > Holsters. With Show holsters enabled, nearby zones show as rings; their positions
follow headset yaw. Release physically held loot inside a zone to use the existing shoulder-stow operation. The item
goes into the game's ordinary inventory, not a retained vest slot. The log records the zone and pickup observations.

This is a placement and diagnostic test, **not a working consumable vest**: there is no attached item, drawing, item
selection, rarity tracking, healing or booster lock, or trigger activation. Use a backed-up save.

### Weapon pickup diagnostic

The optional `diag_pickup_equip` setting logs inventory and quick-slot state around an existing over-the-shoulder pickup from
supported dropped, container, and placed items on the verified Steam build. It does not equip the item or change pickup behavior.
Enable it in VR Comfort, stow an item over the shoulder, and inspect the `[PICKUP-EQUIP]` lines in `dlvr_ovr2xr.log`. It is off by default.
When the chest stow test accepts an item, `[VEST-STACK]` also reports the item types and modifier identifiers of matching inventory
entries before and after pickup. These observations do not establish rarity or exact variant identity.
It also records `[SHOULDER-TRACE]` snapshots around right-shoulder presses, including the selected hands and the first four
weapon quick slots. Use the existing weapon wheel and its fists badge to observe stowing and drawing. The trace is read-only;
the pointers it logs are valid only as observations in that session, not persistent weapon identifiers. This does not add a
persistent holster, visible holstered weapon, or automatic equip.
When a container or placed item is released away from the shoulder, the existing take-and-drop path now skips the drop if its inventory
snapshot is incomplete or multiple matching entries changed. A single matching inventory delta is still not proof of exact weapon
identity.

### Experimental four-slot weapon holsters

`weapon_holster_experimental` is off by default. This is an unverified, crash-prone test for the verified Steam build in single player;
back up saves before using it. In VR Comfort, enable **Experimental: four weapon holsters** and use the right grip at either shoulder or
approximately 18 cm below either hip by default. With a weapon selected, grip an empty slot to store it; with fists selected, grip an occupied slot
to draw it. A slot will not replace another weapon. The feature uses the existing shoulder/hip calibration and requires VR grip; the
legacy right-side holsters can be disabled. Empty slots have no visible marker in this prototype. It refuses when the game's other hand is occupied.

In the in-game menu, open **Controls > Holsters** and expand an experimental weapon slot to adjust its reach offsets, radius, and
bone-relative model position and rotation. Reach and model adjustments are independent; the displayed weapon may not line up with the
grab zone until both are tuned. Changes are saved and model adjustments apply live. The shoulder models default to a 180-degree roll as
an experimental downward orientation; individual meshes and body-bone axes vary. Use the existing **Place** controls on that page to
move the belt and healing chest interactions. The thigh reach centres are offsets from the corresponding belt centres, so moving a belt
also moves its thigh reach zone. Overlapping weapon and belt zones can compete for the grip; move them apart.

The weapon remains in the game's inventory; the slot references and mesh copies last only for the current player session, not across
player or level changes or game restarts. While a stored weapon is reselected outside its slot, the prototype attempts to restore fists
after throwable activity finishes and retains the slot; it does not prevent automatic draws of unslotted weapons. This prototype does not implement auto-equip from the world, grip-release dropping, or
independently usable left-hand weapons. Use disposable test weapons and check the `[WEAPON-HOLSTER]` log for refusals and failures.

## Building from source

Requirements: Windows, Visual Studio 2026 Build Tools (C++), CMake, and vcpkg (for OpenXR and Dear ImGui, see `vcpkg.json`).
The `github-projects` preset uses the Visual Studio 2026 generator.

1. Put the Oculus PC SDK headers in place: see `third_party/OVR/README.md`.
2. Download the NVIDIA DLSS SDK (it holds `include/nvsdk_ngx.h` and `lib/Windows_x86_64/x64/nvsdk_ngx_d.lib`) and the AMD
   FidelityFX SDK 2.3.0 (`Kits/FidelityFX`). By default the build looks for them in `../DLSS_SDK` and
   `../FSR_SDK/v2.3.0/Kits/FidelityFX` next to this folder; or pass their paths as below.
3. Configure and build:

   ```
   cmake --preset github-projects -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake ^
         -DDLVR_NGX_SDK=<DLSS SDK folder> -DDLVR_FFX_SDK=<FidelityFX SDK>/Kits/FidelityFX
   cmake --build --preset github-projects-release
   cmake --build --preset github-projects-release --target DyingLightVR_Launcher
   ```

The two mod DLLs, the plugin (`dlx_physics.dll`) and the launcher land in `build/Release`.

## Code signing and privacy (the original author's own text)

The signing below covers the original mod's releases. **The Physics Fork's launcher is not signed.** Its **Check for updates** button contacts this fork's GitHub page.

### Code signing policy

Free code signing provided by [SignPath.io](https://signpath.io), certificate by [SignPath Foundation](https://signpath.org).

Only `DyingLightVR_Launcher.exe` is signed through this program. It is built from this repository by GitHub Actions, and every
release is approved by hand before it is signed. Releases up to and including 1.2.1 are not signed.

- Committer and reviewer: [bymodify-ux](https://github.com/bymodify-ux)
- Approver: [bymodify-ux](https://github.com/bymodify-ux)

### Privacy

Dying Light VR has no analytics or telemetry of its own, and nothing is sent to the mod's author.

- **Updates:** the launcher contacts GitHub only when you press **Check for updates**. GitHub sees your IP address, as with any download ([GitHub's privacy statement](https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement)).
- **Co-op:** while you play co-op, the mod sends your head, hand and finger positions to the other players in your session over the game's own online connection, so they can see your movements. Turn this off with **Show my arms to co-op players**.
- **Logs:** log files stay on your PC. The launcher can collect them into a zip, but it is only shared if you send it to someone.

The game, your VR software and the NVIDIA / AMD components have their own privacy policies.

## Legal

Dying Light VR is an unofficial, free fan modification. It is not made, endorsed or supported by Techland. Dying Light is a
trademark of Techland. You need a legally owned copy of Dying Light (Steam, Epic or GOG). The mod's game data files are provided
under Techland's terms for modding the game.

## Licence

GNU General Public License v3.0 (GPL-3.0). See LICENSE.
