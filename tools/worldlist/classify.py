# classify.py - the AUTHORED half of the WORLD LIST: what a mesh name means (group + plain words) and what an object class is.
# Everything here is a reading of a NAME unless a comment says otherwise; gen_worldlist.py marks such rows "guessed from the name" and lets the
# game's own data (class, swap list, item scripts, skeleton, size) overrule it.
import re

# ------------------------------------------------------------------ object classes
# kind -> (may its objects be touched, what the kind means)
KINDS = {
    "physics":   ("yes", "the game's own loose object"),
    "break":     ("yes", "breaks into loose pieces; fixed until then"),
    "item":      ("take", "an item that is picked up; taking it is the game's own action"),
    "model":     ("care", "a plain model placed as an object: no logic of its own, but scripts may show, hide or move it"),
    "lamp":      ("care", "a lamp: model + light + on/off state"),
    "container": ("no", "a container with loot: searching it is game logic"),
    "logic":     ("no", "game logic hangs on it (door, switch, trap, quest, ladder, mission)"),
    "character": ("no", "a person, a zombie or a body: AI and ragdoll code own it"),
    "vehicle":   ("no", "a vehicle or boat that is driven"),
    "effect":    ("no", "an effect, light, sound or decal; nothing solid"),
    "helper":    ("no", "invisible: a spawn point, zone, marker, controller or collision helper"),
}
# class (exact, lower case) -> (kind, what it is)
CLASSES = {
    "static": ("model", "simple object of the level (.sobj): drawn and solid, never moves; the swap list can turn it into an object"),
    "modelobject": ("model", "a plain model placed as an object (not a simple object)"),
    "lodobject": ("model", "far-away stand-in for a group of objects"),
    "objectdi": ("model", "a plain scripted model"),
    "attractormodel": ("logic", "a model that lures the infected"),
    "physicsobject": ("physics", "loose physics object"),
    "destroyablephysicsobject": ("physics", "loose physics object that breaks"),
    "jointdestroyableobject": ("physics", "breakable object held by joints"),
    "mpcobject": ("physics", "object of several physics parts"),
    "floatingobject": ("physics", "object that floats in water and bobs under weight"),
    "explodingobject": ("physics", "explosive object (barrel, gas cylinder, fire extinguisher)"),
    "heavyobjectsspawner": ("physics", "spawner of heavy objects that are carried in both arms"),
    "chunkobject": ("break", "breakable object or one of its pieces"),
    "destroyableobject": ("break", "breakable object"),
    "lampdi": ("lamp", "lamp with a light that can break"),
    "lampskinobject": ("lamp", "lamp that changes skin when lit"),
    "itemspawner": ("item", "spawner of an item in the world"),
    "itemspawnerrandom": ("item", "spawner of a random item"),
    "encounter::itempoint": ("item", "item of a random encounter"),
    "droppeditem": ("item", "item lying loose"),
    "flare": ("item", "burning flare"),
    "questinventoryitemdi": ("logic", "quest item to pick up"),
    "collectableobject": ("logic", "collectable to pick up"),
    "container": ("container", "lootable container"),
    "complexcontainer": ("container", "lootable container with a lid or drawer that opens"),
    "complexcontainerarea": ("container", "search area of a container"),
    "bodycontainer": ("container", "lootable dead body"),
    "encounter::containerpoint": ("container", "container of a random encounter"),
    "encounter::complexcontainerpoint": ("container", "container of a random encounter"),
    "encounter::specialcontainerpoint": ("container", "container of a random encounter"),
    "encounter::specialcomplexcontainerpoint": ("container", "container of a random encounter"),
    "doordi": ("logic", "door"),
    "barrier": ("logic", "barrier that keeps someone out (quest or area wall)"),
    "barrierobject": ("helper", "invisible wall"),
    "barricade": ("logic", "barricade"),
    "ladderdi": ("logic", "ladder or pole to climb"),
    "zipline": ("logic", "zip line"),
    "ziplinehook": ("logic", "end hook of a zip line"),
    "spikes": ("logic", "spikes that kill what is thrown on them; a fixed object"),
    "lethalobject": ("logic", "deadly area or object"),
    "alllethalobject": ("logic", "deadly area or object for everyone"),
    "physicalswitchdi": ("logic", "switch, lever, valve or car door that is worked by hand"),
    "physicalswitchdaytime": ("logic", "switch that works at some hours"),
    "challengephysicalswitch": ("logic", "switch of a challenge"),
    "invisibleswitchdi": ("logic", "invisible use point"),
    "damageswitchdi": ("logic", "switch that is worked by damage"),
    "bombswitchdi": ("logic", "place where a bomb is set"),
    "bombmovieactor": ("logic", "bomb of a scene"),
    "bombmovieswitch": ("logic", "bomb use point of a scene"),
    "interactiveitem": ("logic", "object used by hand (valve, crank)"),
    "pbreakeractivator": ("logic", "trap that is set off in a chase (electric fence, car alarm)"),
    "pursuitbreaker": ("logic", "chase trap"),
    "autocannon": ("logic", "cannon of a game mode"),
    "workbenchtable": ("logic", "crafting bench"),
    "restingplace": ("logic", "bed to sleep in"),
    "fountain": ("logic", "working fountain"),
    "hive": ("logic", "volatile hive"),
    "mapportal": ("logic", "exit to another map"),
    "localportal": ("logic", "passage inside a map"),
    "challengemesh": ("logic", "marker mesh of a challenge"),
    "challengepoint": ("logic", "point or target of a challenge"),
    "challengeactivator": ("logic", "start of a challenge"),
    "challengetrigger": ("logic", "start of a challenge"),
    "dialogtrigger": ("logic", "start of a talk"),
    "questhub": ("logic", "quest board"),
    "queststarttrigger": ("logic", "start of a quest"),
    "notetrigger": ("logic", "note to read"),
    "interactivemovietrigger": ("logic", "start of a scene"),
    "navmeshdynamicobject": ("logic", "object that opens or blocks the AI's way"),
    "noisedrawer": ("logic", "object that makes noise to lure the infected"),
    "waterwheel": ("logic", "moving part"),
    "staircaseobject": ("logic", "moving stairs"),
    "npccarrydroppoint": ("logic", "drop point of a carried person"),
    "lockpicking::lock": ("logic", "lock to pick"),
    "trading::primeglandsbarrel": ("logic", "barrel that takes glands"),
    "movieactor": ("logic", "actor or object of a scene; the scene moves it"),
    "movieactorstream": ("logic", "actor or object of a scene; the scene moves it"),
    "questinventoryitemdaytime": ("logic", "quest item that is there at some hours"),
    "messagetrigger": ("logic", "note that shows a message"),
    "bountystarttrigger": ("logic", "start of a bounty"),
    "boatdi": ("vehicle", "boat or floating quest object"),
    "carbuggy": ("vehicle", "the buggy"),
    "humanai": ("character", "person or infected"),
    "actordi": ("character", "scripted person"),
    "tutorialplayerdi": ("character", "the player of the tutorial"),
    "modelmenuscene3ddi": ("character", "the player in the menu"),
    "characterpresenter": ("character", "person in a menu"),
    "deadragdoll": ("character", "dead body (ragdoll)"),
    "deadbody": ("character", "dead body"),
    "hivecluster": ("helper", "group of volatile hives"),
    "depotcontainer": ("container", "the player's stash"),
    "questlootableitem": ("logic", "quest item to take"),
    "meshobjectoneanim": ("model", "a model that plays one animation"),
    "grenade": ("item", "thrown grenade"), "molotovcocktail": ("item", "thrown molotov"),
    "airelict": ("character", "severed limb"),
    "airelictparticle": ("character", "bit of flesh"),
    "decal": ("effect", "decal"), "decalpls": ("effect", "decal"), "puddle": ("effect", "puddle (oil, acid, electricity)"),
    "lightobject": ("effect", "light"), "lightdi": ("effect", "light"), "lightobjectwitheffect": ("effect", "light with an effect"),
    "watercurrent": ("helper", "water current area"), "watersurface": ("effect", "water surface"),
    "fakeaitarget": ("helper", "invisible target for the AI"), "explosionbox": ("helper", "explosion area"),
    "buggyspawner": ("helper", "spawner of a buggy"), "dynamicspawner": ("helper", "spawner of infected"),
}
CLASS_PATTERNS = [
    (r"(^|::)\w*emitter\w*$", "effect", "emitter of sound, smoke, fire or another effect"),
    (r"spawn", "helper", "spawn point or spawn area"),
    (r"^encounter::", "helper", "part of a random encounter"),
    (r"^ai|::ai", "helper", "point or area for the AI"),
    (r"sensor", "helper", "trigger area"),
    (r"marker", "helper", "map marker or marker point"),
    (r"zone|area|room|portal|box", "helper", "invisible area"),
    (r"^trading::", "logic", "trader or shop"),
    (r"^(outposts|bloodbaths)::", "logic", "outpost or arena"),
    (r"controller|enabler|appear|group|sequencer|trigger|scenario|activator|binding", "helper", "controller of other objects"),
    (r"point|node|place|graph|helper|checkpoint|destination|blocker|attractor|event|speaker|generator|stream|layer|amortizer|daytime",
     "helper", "invisible point or controller"),
]

def class_info(cls):
    """(kind, what, how): how = 'table' (read from its name, presets and meshes by hand) or 'pattern' (from a word in its name) or ''"""
    c = cls.lower()
    if c in CLASSES: return CLASSES[c] + ("table",)
    for rx, kind, what in CLASS_PATTERNS:
        if re.search(rx, c): return kind, what, "pattern"
    return "", "", ""

# ------------------------------------------------------------------ mesh names
# (regex on "_name_", group, plain words or "" = the cleaned name). First hit wins. "_" stands between words; digits are words.
W = r"(?:_\w+)?"
RULES = [
    # ---- names that a later rule would misread
    (r"_(decals?|light_shaft|flashlight_shaft)_", "effect", ""),
    (r"_(construction_helmet|concrete_barrier|barricade_concrete_block|water_tank_barricade|handcuffs\w*|papers_floor|sewers_plan|manhole|statue\w*|hay_(floor|slope))_", "prop", ""),
    (r"_sun_?blinds?\w*_", "prop", "sun blind"),
    (r"_(kid_(cart|crayon)|toy_train|toy_car|toilet_paper|toilet_(beaker|brush|soap)|to_carton_box|carton_box|carton_flat|foliage_trash|tiny_obj|car_parts_box|garbage_bag|trash_bag|trashbag"
     r"|trash_stock|ground_coffee|table_quest|animal_plate|street_plate|jewellery|olympiad_flag|grating_tool|flower_?pot\w*|pot_(flower|palm|ficus)\w*|book_stand_toy|microphone\w*"
     r"|bicycle|ads|trytytka|brazier|gauze|cotillion|bus_stop|censer|chipboard|beach_ball|cross_pharm|monitor|foliage_(tshirtc|shortsb)|hanging_shirt|interior_plan|shortglass"
     r"|room_number|number_counter|on_air|harran_text|street_brush|vertical_blind|faucet|hdd|leisure_bag|rambler|growler|laundryhanger|cleansing_(canvas|infos)\w*|stopper_a|cult_trim"
     r"|trough|car_livery|antazin_vials|jump_flagpole|otq_faces)_", "prop", ""),
    (r"_pursuit_rebar_", "prop", "upright rebar (chase spikes)"),
    (r"_trap_(spikes|pillar_spikes)_", "building", "spike trap"),
    (r"_black_hole_", "effect", "black hole (dark opening)"),
    (r"^_\d+x\d+_(lod\d_)?$", "terrain", "far-away terrain tile"),
    (r"_(flowerbed|flowerbed_\w+|oriel_\w+|lift|lift_\w+|elevator_display|centrum|challenge_tower\d*|clinic_[a-f]|firewall|inn|locktower|muzeum|pilaster|destroyedbuilding|farm_garage|fanzone"
     r"|well(_\w+)?|rounded_corner|shaft|seal_(part\d+|allparts))_", "building", ""),
    (r"_(furniture_(table|shelf|chest)|sculpture|museum_rock_plate)_", "furniture", ""),
    (r"_hive_", "gore", "volatile hive"),
    # ---- nothing solid: helpers of the editor
    (r"_(dummy\w*|helper\w*|\w+_helper|sensor\w*|ode(box|cone|cylinder\w*|sphere|halfsphere)|bbox|bsphere|occluder|navmesh|marker(range|ring)?|waypoint"
     r"|trackpoint|spawner|spawn_spot|soundemitter|propsholderactor|virtualswitch|guide|nomesh|null|shadow(box|caster)|itrigger|lod_icon"
     r"|visibility|blocker|occl|prj|proj|aigroup|npc_?(life|carry)\w*|texture_dummy|patch_elem|reporting_tool|ui_plane|qr_code|question_mark|wayball"
     r"|texture|fxemitter|push_dummy|cube_spawner|ground_modifier|grnd|danger_zone|screamer_range|control_helper|dynamiclight|haze_hole"
     r"|target_marker|shadow_type|collision|barrier_(sphere|box|\d+_sided)|ceiling_dummy|play_me|edge_highlight|particles|impulse)_", "editor-only", ""),
    (r"^_(barrier|marker|guide|ads|stopper|stars)_$", "editor-only", ""),
    # ---- effects, decals, light cards, backdrops of the sky
    (r"_(decals?|deca|murale|graffiti)_|_(blood_(basic|decal|pp|bowl_a_blood)|ashes_decal|color_decal)\w*_", "effect", ""),
    (r"_(light_?(shaft|plane|pyramid|sphere|ning)|lightshaft\d*|sunshaft|sun_(flares|rays|star)|sun|sky|sky_\w+|skybox|caustic|clouds|shaft_fog|lightning"
     r"|lamp_(glow|flare)|flashlight_(flare|shaft)|studio_lamp_flare|high_voltage_current|flars|bullet_(trail|invisible)|bullets_metal_hole|spit_grenade_blob"
     r"|snot|smoke_window|wet_wall_surface|xray_back|lava_puddle|puddle|spiderweb|foil_curtain_fx|tire_tracks|truck_trace|waterfall\w*|dirt|dust|stain"
     r"|footprint|wall_damage|dirt_corner|water_box|water_cylinder|wand_(acid|fire)\w*|heat_pp|crystal_glow|underwater_light)_", "effect", ""),
    # ---- characters (a skeleton in the file decides first, see gen_worldlist)
    (r"^_(survivors?|zombies?|player|npc|bandit|volatile|biter|viral|goon|toad|bomber|screamer|demolisher|night_hunter|man|woman|kid|child|acolyte"
     r"|alberto|amir|brecken|camden|ezgi|jade|jasir|john|jurnalist|lena|lucius|mother|orleno|osman|rahim|rais|rakim|savvy|sel_?\w*_cin|tahir|thug|warrior"
     r"|zere|suicider|troy|reporter_woman|guardian|axe_guardian|minotaur|zuman_woman|hebe|hoker|unturnedhead|guard_cin|hen|flock_animation|head|headcover|za"
     r"|cockroach|fishes|wl_big_fish|pigeons|worker_suit)_", "character", ""),
    (r"_(helmet_zombie|zombie_(man|woman|hole)|voleteile_sculpture_x)_", "character", ""),
    # ---- gore and bodies
    (r"_(body_(remains|container|bag)|dead_(bird|body|dog|guts|hand|head|rat|torso)|bones?|men_bones|skeleton|skull|arm[lr]|leg[lr]|forearm[lr]|upperarm[lr]"
     r"|mm_hand|mummy|circulatory_system|meat_corps|ms_hand|suicide_rope_body|hand_r|hand_l)_", "gore", ""),
    # ---- weapons and what they throw
    (r"^_(dlc\w*_)?(wn|weapon)_(?!rack|hanger)", "weapon", ""),
    (r"_(bullet|missile|grenade|landmine|arrow_bundle|crossbow|ammo_(long|short|gauge)|nuclear_warhead|metal_knife|cutlery_knife_wn|toy_sword_wn|magazine_wn)_",
     "weapon", ""),
    # ---- terrain
    (r"_(\w*buildterrain\w*|lofter|terrain|horizon\w*|cliff\w*|scarp\w*|mound|rocks?|rock_\w+|stones?_(big|ramp|middle|small|group)|stalactite\w*|cave|mountain"
     r"|meteor|ground|wland_m|map_chunk|shelf_base|tracks|gravel|grass_wall|field|tunel_cable_x|rubble|debris|flat_rock|nm_rock|crystals?|stone)_", "terrain", ""),
    (r"_(roads?|highway|pave|sidewalk|curb|raise_0l_x|raise_skew_\w*road)_(?!sign|barrier|barricade)", "terrain", ""),
    # ---- things on a wall / roof that carry an architecture word but are objects
    (r"_(clock_wall|wall_clock)_", "prop", "wall clock"),
    (r"_(floor_lamp\w*|lamp_floor)_", "furniture", "floor lamp"),
    (r"_(lamps?|lampshade|chandelier|sconce|candlestick|candles?|lantern|spotlight|reflector|searchlight|light_(bulb|box)|bulb|halogen|neon|lightbox|street_lamp)_",
     "prop", ""),
    (r"_(tent|umbrella|baldachain|parachutes?|foldable)_", "prop", ""),
    # ---- plants
    (r"_(trees?|bush\w*|grass|ivy\d*\w*|fern|flower(?!pot)\w*|foliage_(grass|plant|shortsb_x)|cocopalm|thuja|chaparral|weeds?|reed|hedge|algae|vegetation|mushrooms?"
     r"|plants?|dead_(flower|branch)|branch|lavender|juniperus|wheat|corn|stump|mashroom|roof_(plants|leafs)|herb_(base|top)|leaves)_", "plant", ""),
    # ---- vehicles
    (r"_(ve|bus|tir|car|truck|sedan|van|tuktuk|lorry|trailer|defender|buggy|bicycle|wheel|tires?|rim|camper|forklift|heli|hercules|aircraft|train|tram|boat|wagon)"
     r"(_\w+)?_(door\w*|bonnet|boot|hatch|shell|seat|wheel|tire|rim|interior|loot|flap|window|roof|rack|suspension|engine|cage|chainlink|fork\w*|lift|backdoor|battery"
     r"|part\w*|rotor|canvas|stand|bottom|top|tail|ramp|decal|hook|suitcases|base|box|trim|helper|bed|mattress|front|rear|cover)\w*_", "vehicle part", ""),
    (r"_(ve_wheel\w*|tires?|wheel_rim|rim|mechanic_car_rim|car_seat|bicycle_wheel|cart_wheel|medi_cart_wheel|trash_car_engine|truck_battery|ve_parachute"
     r"|ve_taxi_sign\w*|ve_fuel_input|electric_engine|engine_trash|glovebox|bumper|exhaust|car_(bumper|hood|door))_", "vehicle part", ""),
    (r"_(ve|bus_[abc]|tir_(lorry|trailer)\w*|cessna|helicopter|heli|civil_aircraft\w*|metal_aircraft|metal_spacecraft|forklift|narco_boat|fisherman_boat"
     r"|barge|train_wagon|train_cart|camper_trailer|trailer_tractor|ram_wagon|destro_car|wreck|tram|ship|boat)_", "vehicle", ""),
    # ---- containers
    (r"_(fridge|refrigerator|freezer|chest|chest_loot\w*|military_box\w*|wardrobe|locker|lockers|cashdesk|cash_pos|safe|suitcase|travel_bags?|hand_bag|purse|toolbox"
     r"|tools_box\w*|first_aid_container\w*|medi_cart\w*|mailbox|post_box|supplies_box|ammunition\w*|trash_(can|bin)|garbage_(can|container)|trash_container"
     r"|park_trash_bin|office_trash_bin|stadium_trash_bin|dumpster|locker_single|steel_locker\w*|loot_wardrobe|container_loot|jewellery_box\w*|treasure_bag)_",
     "container", ""),
    # ---- furniture
    (r"_(furniture|chairs?|armchair|tables?|stool|bench|benches|sofa|couch|bed|beds|bunk|desk|shelf|shelves|bookshelf|bookstand|bookstands?|cabinets?|commode|drawer"
     r"|wardrobes|nightstand|pouff?a|mattress|hospital_bed|workbench|deckchair|bathtub|toilet|shower|washbasin|sink|cooker|stove|washer|dryer|dish_washer|lab_furniture"
     r"|lab_stool|coat_hanger|window_hanger|hanger|key_locker|pulpit|rack|int_(microwave|cooker|washer|couch|fan|hanger)|fireplace|whiteboard|blackboard)_",
     "furniture", ""),
    # ---- doors, climbing, switches: objects with logic even when they are placed as plain models
    (r"_(doors?|door_\w+|gates?|shutter|trapdoor|hatch|trap_door\d*)_", "building", ""),
    (r"_(ladder\w*|ladders|pole_climb\w*|zipline\w*|climbing_rope\w*|magic_(rope|pipe)\w*)_", "building", ""),
    # ---- buildings
    (r"_(walls?|floors?|flor|ceil\w*|ceciling|roofs?|house\w*|building\w*|highrise|skyway|intr|plg|raise|raise_\d+\w*|staircase|stairs?|strs|pillars?|column|balcony|oriel"
     r"|arcades?|atrium|bailey|demolition\w*|hangar|tower|bridge|footbridge|sewer\w*|tunnel|catacombs|chapel|church|cathedral|castle|lighthouse\w*|silos?|barn|windpump"
     r"|water_tank|watertank|dam|kiosk|booth|arena|arc|construction\w*|scaffolding\w*|scafold\w*|scafolding|catwalk\w*|railing|balustrade|handrail\w*|barrier_x|fences?"
     r"|low_detector_fence|grating\w*|windows?|window_plug\w*|facade|fronts|block|balconies|chimney\w*|vent|ventilation\w*|pipeline\w*|billboard|monument|fountain"
     r"|gas_station\w*|maingate\w*|marq|rook|ts|platform|ramp|entrance|basement|shelter|stall|market_(barrier|frame|pillar)|prison_\w+|museum_(bailey|atrium|glass)\w*"
     r"|elevator_shaft\w*|cs_elevator\w*|industrial\w*|int_(low|high|garage)\w*|wl_road\w*|rotunda|dome|canopy|porch|attic|parking|concrete_(tube|bar|block)\w*"
     r"|concrette|antenna\w*|antenn|slums_bridge\w*|stadium_(stand|arena|seats|glass|curtain)\w*|gutter|curtain_wall|dream_\w+|fish_hanger_x|huntingtower\w*|wellx"
     r"|deck|podium|electric(al|ity)_(pole|substation)\w*|electricalsubstation|electric_pole|highvoltage\w*|crane\w*|grate|drain|manhole|carousel|swing|sandpit"
     r"|wood_platform|beam\w*|cablestayed\w*|safety_x|con|cor|int|stadium\w*|trellis|cp|end|truss|portable_toilet|tomb\w*|gravestone|mosaic|relief|altar|postument"
     r"|pedestal|statue|sculpture\w*|quarantine_wall|block_\w+|facility|sel_slums\w*|infrastructure|turbine|generator_big|condenser|air_condition\w*|roof_air\w*)_",
     "building", ""),
    # ---- what hangs or is fixed
    (r"_(cables?|cabel|lablle|cablle|wires?|rope|ropes|string|strings|chains?|pipes?|pole|poles|valve|hose|tapes?|banner|flags?|posters?|signs?|signboard\w*|sign_\w+|billboards"
     r"|paintings?|picture|photo|curtains?|courtain|sun_?blinds?\w*|blinds|shutters|sheet|sheets|oilcloth|tarpaulin|fabric|carpets?|rug|doormat|tablecloth|towels?|clothes"
     r"|laundry|switch|lever|intercom|radiator|socket|plug|circuit_box|fuse\w*|electric(al)?_(box|switch|relay)\w*|fire_box|emergency\w*|plate|plaque|traffic_light|hydrant"
     r"|barricade\w*|barriers?|warning\w*|telebeam|telebim|tv_led\w*|monitor_\w*hang|camera|speaker\w*|alarm\w*|bell|mirror|board|boards|bollard\w*|ribbon)_",
     "prop", ""),
    # ---- food, kitchen, tools, toys ... : the loose things
    (r"_\w+_", "", ""),
]
RULES = [(re.compile(a), g, w) for a, g, w in RULES]

# the loose things by their words: what is left after the rules above is a prop when one of its words says so
PROP_WORDS = set("""accumulator action figure aluminium foil flag bell plate anvil arcade machine archery target ash ashtray tray atm audio console axe bandage bar barrel
barrels basket battery beer dispenser belt binder binoculars bike lock blacksmith blanket cloth blueprint boardgame bomb book books bottle bowl box boxes bread breadbox brick bricks bucket bulb
cable cafe logo cage can candle canister cap card reader cardboard cargo case carafe carboy carpit cart carton cat cd cement mixer ceramic chalk checker checkerboard cheese chemical chemicals
chickencoop chocolate cigar cigarette cigarettes cigars circular saw cleaning clipboard clock coal coat coffe coffee coiled cola collectable comercial commercial computer
cone container control panel cork corrugated cosmetics crate crates crayon crayons crystal cup curtain cutlery cutting darts deodorant detector device dish dog doghouse drill drip drugs drum dumpster dvd
electric electro emblem envelope evil symbol extinguisher fan fax feather files film fire first aid fish fishing fishes rod net flare flares flashlight flower flowerpot folder food foil football football
fork fork frame fruit fruits fuel gas mask gazi gear geiger generator glass glasses globe glue gong grain grinder grindstone guide guillotine guitar hammer handcuffs handheld hat hay heap helmet
herb hookah horse hotdog hot hotel iron ice injector item jar jerry jet jewellery jug juice kebab karimat kettle key keyboard keys kid kindergarten kit kitchen knar knife lab laptop leaflets lens life lifering
lighter little lock log logs lumber loot magazine magazines magic mailbox map market massive meat medal medi medical medicine metal microphone microscope milk mobile money mop
mouse mousepad mug museum nail nails newspaper notebook office oil old on_air opened outposts packet padlock paint pallet pallets paper papers pawn pcv pen phone phones photocopier photograph piano picklock pill pillow pipette
pizza plank planks plastic play plug police portable postcard pot potion pots pottery printer protector propeller pulley pump pumpkin quest quad radio rag recorder register remote
restaurant reception road_sign rolling rubber ruler sack sacks sacred salt sample sand sauce saucer saw scarecrow school scissors scooter scrap screen screw screwdriver scythe server shave shavings shisha shoe shoes shop shoping shopping
shield shovel shredder silo skate sleeping slums smoke snack soap soccerball socked sonar soup speaker spike spoon sport spray stack stand steel stick stove string sugar supplies surv syringe
table tape tea teddy telephone television throne tin tire toaster tool tools tooth toothbrush toothpaste torch torture towel toy traffic trash trashbag travel treasure triptych tripod trophy truck tube tv typewriter
tyre urn vase vending vial vise wagon walkie wallet wardrobe ware washboard washing watch water watering watermelon weather weed weight welding wheelbarrow wheelchair wind window wood wooden workbench wrench""".split())

PROTECT_NAME = [   # names that are logic even when the copy at hand is a plain model
    (re.compile(r"_(doors?|gates?|maingate\w*|gate_\w+|trap_?door\w*|hatch|shutter)_"), "a door, gate or hatch by its name"),
    (re.compile(r"_(ladders?|ladder_\w+|pole_climb\w*|climbing_rope\w*|magic_(rope|pipe)\w*|rope_(hang|long|beam|ground)\d*|nm_\w+)_"), "climbing geometry by its name"),
    (re.compile(r"_(zipline\w*|string(_hook|_lift|_\d+)\w*)_"), "a zip line by its name"),
    (re.compile(r"_(spikes?|spike_trap|electric_trap|trap_\w+|landmine|pursuit\w*|barrel_trap|obstacle)_"), "a trap or spikes by its name"),
    (re.compile(r"_(switch|lever|buttons?|valve|circuit_box\w*|fuse_box\w*|electric_switch\w*|control_panel|card_reader|intercom|lift|elevator\w*|virtualswitch|padlock|lock)_"),
     "a switch, lock or lift part by its name"),
    (re.compile(r"_(quest_(board|paper)|collectable|poster_challange|challange|seal_(altar|part|allparts)\w*|antazin\w*|cutscene|blueprint)_"), "a quest, challenge or scene object by its name"),
    (re.compile(r"_(hive|mother_figure)_"), "part of a hive"),
]
# fixed to something: the swap would work, but the thing would drop off its wall, ceiling or line
HUNG = re.compile(r"_(hang\w*|wall|ceiling|chandelier|sconce|cables?|cabel|cablle|wires?|ropes?|chains?|pipes?|pole|poles|hose|tapes?|banner|flags?|posters?|signboard\w*"
                  r"|city_sign|highway_sign|neon|billboard|paintings?|picture|curtains?|courtain|sun_?blinds?\w*|blinds|sheet|sheets|fabric|tarpaulin|oilcloth|laundry|radiator|plug|"
                  r"fire_box|electric\w*|traffic_light|street_lamp|hydrant|bollard|telebeam|telebim|lamp_(street|led|maintance)|tv_led\w*|bracket|holder|air_condition\w*|"
                  r"shower|toilet|washbasin\w*|sink|bathtub|urinal|faucet|antenna\w*|plaque|board)_")

AREA = {"ot": "Old Town", "slums": "Slums", "wl": "The Following", "prison": "prison", "museum": "museum", "stadium": "stadium", "mc": "", "cs": "", "hr": "", "t0": "tutorial", "t2": "", "dlc": ""}
ABBR = {"intr": "interior", "int": "interior", "flor": "floor", "ceil": "ceiling", "ceciling": "ceiling", "str": "straight", "cor": "corner", "con": "connector", "sqr": "square",
        "trn": "turn", "skw": "skew", "plg": "plug", "pth": "path", "ve": "vehicle", "wn": "weapon:", "medi": "medieval", "ho": "", "hq": "", "th": "", "anm": "", "anim": "",
        "anm2": "", "ok": "", "di": "", "skew": "slanted", "coffe": "coffee", "pav": "pavilion", "grnd": "ground", "bldg": "building", "tir": "truck"}

def plain(m):
    """the mesh name as words: 'ot_door_b_anm' -> 'door (Old Town)'"""
    area, out = "", []
    for k, w in enumerate(re.split(r"[_\-\. ]+", m)):
        if not w or re.fullmatch(r"dlc\d*\w?|\d+[a-z]?\d*[a-z]*|[a-z]|lod\d*", w): continue
        if k <= 2 and not out and w in AREA:
            area = area or AREA[w]; continue
        w = ABBR.get(w, w)
        if w and (not out or out[-1] != w): out.append(w)
    t = " ".join(out) or m
    return t + (" (%s)" % area if area else "")

def group_of(m):
    """(group, words, sure): the first rule that fits; ('', ...) when no word of the name says what it is"""
    s = "_" + re.sub(r"[\-\. ]+", "_", m.split("#")[0]) + "_"
    for rx, g, w in RULES:
        if g and rx.search(s): return g, w or plain(m.split("#")[0])
    ws = set(re.sub(r"\d+$", "", w) for w in s.split("_"))
    if ws & PROP_WORDS: return "prop", plain(m.split("#")[0])
    return "", plain(m.split("#")[0])

def protect_name(m):
    s = "_" + m + "_"
    for rx, why in PROTECT_NAME:
        if rx.search(s): return why
    return None

def hung(m): return bool(HUNG.search("_" + m + "_"))
