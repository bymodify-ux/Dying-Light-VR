/* dlx_api.h - DLX, the Dying Light eXtender: the PUBLIC plugin ABI (C, versioned). Design: docs/plans/2026-12-13-script-extender-design.md.
 *
 * A plugin is a DLL in <game>\DW\dlx\plugins\ that exports:
 *
 *     int DLX_Query(const DLXInterface* dlx, DLXPluginInfo* info);   // fill info, check dlx->apiVersion; nothing else. 0 = refuse.
 *     int DLX_Load(const DLXInterface* dlx);                          // subscribe / register here. 0 = failed (unloaded).
 *
 * Plugins load on the game thread at the first local-player update, after every DLVR system is up. All callbacks run on the game thread
 * unless stated. The interface only GROWS: new members are appended and apiVersion goes up; a plugin built against version N works on
 * every version >= N (check dlx->size before touching a member newer than your version).
 *
 * Clean-room: no code from SKSE / RED4ext / CET. Their shape (query + load, messaging, task queue, a hook registry, native methods) is the
 * reference, their source is not.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DLX_API_VERSION 2u   /* 2: services */

typedef struct DLXPluginInfo {
    uint32_t    infoVersion;   /* = 1 */
    const char* name;          /* short, unique: the log tag and the hook owner */
    uint32_t    version;       /* the plugin's own version */
} DLXPluginInfo;

/* ---- messages ---- */
enum {
    DLX_MSG_PLUGINS_LOADED = 1,   /* every plugin's Load returned (data: none) */
    DLX_MSG_FRAME = 2,            /* each local-player update (data: const float* dt seconds) */
    DLX_MSG_PLAYER_CHANGED = 3,   /* a new local player object (a level / save loaded) (data: const uintptr_t* player) */
};
typedef void (*DLXMessageFn)(uint32_t msg, const void* data, uint32_t len, void* ctx);

/* ---- props (the prop index) ---- */
enum { DLX_PROP_RUNNING = 1u, DLX_PROP_FROZEN = 2u, DLX_PROP_WEAPON = 4u };
typedef struct DLXProp {
    void*       obj;
    uint32_t    kind;          /* DLX_PROP_* bits */
    float       dist;          /* query point -> its world box (0 inside) */
    float       closest[3];
    float       mass;          /* kg */
    int32_t     massGuessed;
    float       wmn[3], wmx[3];
    const char* mesh;          /* valid until the next frame */
} DLXProp;

/* ---- combat: every physical melee hit, before the game applies it ---- */
typedef struct DLXHit {
    int32_t     hand;          /* 0 right, 1 left */
    const char* weapon;        /* the weapon's mesh */
    int32_t     feature;       /* 0 handle, 1 blunt, 2 edge, 3 point */
    float       speed;         /* m/s at the contact */
    float       energy;        /* J */
    float       physical;      /* the physical damage number */
    float       multiplier;    /* what the game's hit will carry (a modifier may change it) */
} DLXHit;
/* Return the multiplier to use (return hit->multiplier to leave it). Modifiers run in registration order. */
typedef float (*DLXHitFn)(const DLXHit* hit, void* ctx);

/* ---- native methods on engine objects (the engine's own reflection: CRTTI) ---- */
typedef void (*DLXNativeFn)(void* engineObject);

typedef struct DLXInterface {
    uint32_t apiVersion;   /* DLX_API_VERSION of the host */
    uint32_t size;         /* sizeof(DLXInterface) of the host */

    /* log to dlvr_ovr2xr.log, tagged "[DLX:<plugin>]" */
    void (*Log)(const char* plugin, const char* fmt, ...);
    /* messages: returns 1 subscribed */
    int (*Subscribe)(uint32_t msg, DLXMessageFn fn, void* ctx);
    /* run fn(ctx) on the game thread at the next update: 1 queued, 0 full */
    int (*QueueTask)(void (*fn)(void* ctx), void* ctx);

    /* an export of engine_x64_rwdi.dll / gamedll_x64_rwdi.dll / filesystem_x64_rwdi.dll by its (decorated) name, else 0 */
    void* (*EngineExport)(const char* decoratedName);
    /* the address library: a named game address for THIS build (dlx\addresses.tsv, signature-checked), else 0 */
    uintptr_t (*AddressOf)(const char* name);
    /* the hook registry: claim [target, target+len) before patching it. 1 = yours, 0 = another owner holds an overlapping range (logged
       with both names) - do NOT patch. Release with ReleaseHook. */
    int (*ClaimHook)(const char* owner, uintptr_t target, uint32_t len);
    void (*ReleaseHook)(const char* owner, uintptr_t target);

    /* VR: a hand's grip pose in the world (0 right, 1 left): position + row-major 3x3. 1 = read. */
    int (*HandPose)(int hand, float pos[3], float rot[9]);
    /* the props whose world box is within r of p, nearest first */
    int (*PropsNear)(const float p[3], float r, uint32_t kindMask, DLXProp* out, int max);
    /* combat: a modifier for every physical melee hit; 1 registered */
    int (*OnHit)(DLXHitFn fn, void* ctx);

    /* register fn as a method `name` on the class of the local player's game object (the engine calls it by name: CallMethodIn /
       a script's InvokeOnKey ...). 1 registered, 0 refused (reflection unavailable, or the name exists). EXPERIMENTAL (spike X0-c). */
    int (*RegisterPlayerMethod)(const char* name, DLXNativeFn fn);
    /* ask the engine to call a registered player method after `delay` seconds (the engine's own timer). 1 scheduled. */
    int (*CallPlayerMethodIn)(const char* name, float delay);

    /* ---- v2: services - named, versioned function tables one module offers another (the VR mod's "vrcore", the physics plugin's
       "physics"). A table is a struct whose first member is uint32_t size; it must live for the session. ---- */
    int (*ProvideService)(const char* name, uint32_t version, const void* table);   /* 1 = registered, 0 = the name is taken */
    const void* (*GetService)(const char* name, uint32_t version);                   /* null = none, or not that version */
} DLXInterface;

typedef int (*DLXQueryFn)(const DLXInterface* dlx, DLXPluginInfo* info);
typedef int (*DLXLoadFn)(const DLXInterface* dlx);

#ifdef __cplusplus
}
#endif
