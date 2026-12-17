// Ladder Grab: walk forward into a ladder and you grab it. No need to point at a rung and press interact.
//
// How (game build 0x6b21ad68 = v1.15.33, the 2026-12-16 update; the addresses below are for it, older builds in the comments;
// at run time each one is found again on the running build by game_addrs.h, see addr_find.h):
// - 0x8cdaa0 is the client's per-frame event pump (0x8cada0 on 1.15.28/29): (app, a, b, net). It hands each input event to the interact
//   handler 0x7efa30 (0x7ecd70) as (ctx, a, net, app+0xce830, app+0xce860, action, state), ctx = [app+0xce338]+0x38.
//   (Build 0x6b0b0b98 had the pump at 0x86a4c0, the handler at 0x78c7a0, app+0xce190/0xce5d0/0xce600 and the local
//   character slot at [ctx]+0xbb9f8; the handler's code is otherwise the same.)
// - Movement keys never reach that handler (measured in game 2026-11-26), so after each pump we read the forward
//   key ourselves. When it's held, the character is free and the thing under the crosshair is a ladder, we call
//   the handler exactly as a real interact press (action 0x1a, state 1, release on the next pump). The game then
//   runs its own checks and sends its own attach_to_ladder request, so nothing here builds network messages.
// - The handler's own order on interact: leave scope, leave seat, LET GO of a ladder, then grab. So we only call it
//   when the character is on none of those, or an interact would detach instead.
// - After you come off a ladder (top, jump, let go) with forward still held, nothing happens until forward is
//   released, so reaching the top doesn't grab you straight back on.
#include "game.h"
#include "game_addrs.h"
#include "hooks.h"
#include "input_bindings.h"
#include "log.h"
#include "resolve.h"
#include "sdk.h"
#include "sdk_v2.hpp"

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

namespace {
constexpr uint32_t kMadeOnBuild = 0x6b21ad68; // 2026-12-16; 0x6b1d3ac3 (v1.15.32) had every address 0x19e0-0x1b60 lower
constexpr uintptr_t kPumpRva = 0x8cdaa0;
// The main loop 0x8b0b60 runs one of two event pumps: 0x8cdaa0 (single player / host) or 0x8d0bf0 (when the byte at
// 0xdc35af, the game's "this process is the host" flag, is 0: a joined client; 0.2.0 only hooked the first, so it never
// ran as a client of a dedicated server, 2026-12-17). Both take (app, a, b, net) (pump 2 has a 5th stack arg, passed
// through) and hand the dispatcher 0x7f3ae0 the same (ctx, b, a, net).
constexpr uintptr_t kPump2Rva = 0x8d0bf0;
constexpr uintptr_t kHandlerRva = 0x7efa30;
constexpr uint32_t kActionInteract = 0x1a;

// App state and character offsets (see the header comment).
constexpr uintptr_t kAppCtx = 0xce338, kAppArg5 = 0xce830, kAppArg6 = 0xce860;
constexpr uintptr_t kCtxLocal = 0xbbc10, kCtxUiBlock = 0x494, kCtxHoverVehicle = 0x520, kCtxHoverScene = 0x538;
constexpr uintptr_t kCharInfo = 0x258, kCharState = 0x28c, kCharSeat = 0x2100, kCharLadder = 0x2168,
                    kCharScope = 0x2188, kInfoHealth = 0x3f4;

// Bytes we rely on, at fixed RVAs inside the two functions (not their entries: other mods hook those).
struct Check { uintptr_t rva; uint8_t len; uint8_t b[44]; };
constexpr uintptr_t kCharPosGetRva = 0x3093c0, kCharPosGetSlot = 0x26;
const Check kChecks[] = {
    // pump: rcx = [rbx+0xce338]+0x38, args, call into the event dispatcher (0x7f2020)
    {0x8ce070, 44, {0x48, 0x8b, 0x8b, 0x38, 0xe3, 0x0c, 0x00, 0x48, 0x83, 0xc1, 0x38, 0x48, 0x8b, 0x45, 0x00, 0x48,
                    0x89, 0x44, 0x24, 0x30, 0x4c, 0x89, 0x74, 0x24, 0x28, 0x4c, 0x89, 0x64, 0x24, 0x20, 0x4c, 0x8b,
                    0xcf, 0x4c, 0x8b, 0xc6, 0x49, 0x8b, 0xd7, 0xe8, 0x44, 0x5a, 0xf2, 0xff}},
    // pump: the handler's 4th/5th args are app+0xce830 and app+0xce860
    {0x8ce05d, 14, {0x4c, 0x8d, 0xb3, 0x60, 0xe8, 0x0c, 0x00, 0x4c, 0x8d, 0xa3, 0x30, 0xe8, 0x0c, 0x00}},
    // pump 2: the same handler args app+0xce860 / app+0xce830 and ctx = [app+0xce338]+0x38, dispatcher (b, a, net)
    {0x8d0cb3, 14, {0x48, 0x8d, 0x9e, 0x60, 0xe8, 0x0c, 0x00, 0x48, 0x8d, 0xbe, 0x30, 0xe8, 0x0c, 0x00}},
    {0x8d0cd0, 40, {0x48, 0x8b, 0x8e, 0x38, 0xe3, 0x0c, 0x00, 0x48, 0x83, 0xc1, 0x38, 0x48, 0x8b, 0x44, 0x24, 0x60,
                    0x48, 0x89, 0x44, 0x24, 0x30, 0x48, 0x89, 0x5c, 0x24, 0x28, 0x48, 0x89, 0x7c, 0x24, 0x20, 0x4c,
                    0x8b, 0xcd, 0x4d, 0x8b, 0xc7, 0x49, 0x8b, 0xd5}},
    // handler: local character lookup through [ctx]+0xbbc10
    {0x7efa89, 42, {0x48, 0x8b, 0x01, 0x48, 0x8b, 0x88, 0x10, 0xbc, 0x0b, 0x00, 0x48, 0x85, 0xc9, 0x0f, 0x84, 0x01,
                    0x40, 0x00, 0x00, 0x83, 0x39, 0x04, 0x0f, 0x85, 0xf8, 0x3f, 0x00, 0x00, 0x4c, 0x8b, 0xb9, 0x90,
                    0x00, 0x00, 0x00, 0x4d, 0x85, 0xff, 0x0f, 0x84, 0xe8, 0x3f}},
    // handler: interact blocked while ctx+0x494 is set
    {0x7efc31, 13, {0x45, 0x38, 0xa5, 0x94, 0x04, 0x00, 0x00, 0x0f, 0x85, 0xc3, 0x01, 0x00, 0x00}},
    // handler: scene ladder through [ctx+0x538] vfunc 0xa8
    {0x7efd37, 32, {0x49, 0x8b, 0x8d, 0x38, 0x05, 0x00, 0x00, 0x48, 0x85, 0xc9, 0x0f, 0x84, 0x32, 0x01, 0x00, 0x00,
                    0x48, 0x8b, 0x01, 0xff, 0x90, 0xa8, 0x00, 0x00, 0x00, 0x48, 0x85, 0xc0, 0x0f, 0x84, 0x20, 0x01}},
    // handler: both attach_to_ladder request builds (type 0xe)
    {0x7efda7, 8, {0x48, 0xc7, 0x40, 0x08, 0x0e, 0x00, 0x00, 0x00}},
    {0x7effb7, 8, {0x48, 0xc7, 0x40, 0x08, 0x0e, 0x00, 0x00, 0x00}},
    // handler: the character and hover fields after_pump reads (info+0x3f4 health, scope, seat, ladder, state, hover)
    {0x7efc3e, 15, {0x49, 0x8b, 0x87, 0x58, 0x02, 0x00, 0x00, 0xf3, 0x0f, 0x10, 0x80, 0xf4, 0x03, 0x00, 0x00}},
    {0x7efc56, 7, {0x4d, 0x39, 0xa7, 0x88, 0x21, 0x00, 0x00}},
    {0x7efc8d, 7, {0x4d, 0x39, 0xa7, 0x00, 0x21, 0x00, 0x00}},
    {0x7efcda, 7, {0x4d, 0x39, 0xa7, 0x68, 0x21, 0x00, 0x00}},
    {0x7efd69, 7, {0x41, 0x8b, 0x8f, 0x8c, 0x02, 0x00, 0x00}},
    {0x7efb4a, 7, {0x49, 0x8b, 0x8d, 0x20, 0x05, 0x00, 0x00}},
    // chat box setup clears its "open" byte +0x78
    {0x803a24, 4, {0xc6, 0x43, 0x78, 0x00}},
    // ladder attach: the run comes from component +0xb8; climbing reads the run's physics shape at +0x58
    {0x5a0429, 7, {0x48, 0x8b, 0xb3, 0xb8, 0x00, 0x00, 0x00}},
    {0x5a1133, 4, {0x48, 0x8b, 0x51, 0x58}},
    // character position getter (c_scene_object_character vtable slot 0x26): double3 at +0x68
    {kCharPosGetRva, 17, {0x0f, 0x10, 0x41, 0x68, 0x48, 0x8b, 0xc2, 0xf2, 0x0f, 0x10, 0x49, 0x78, 0x0f, 0x11, 0x02, 0xf2,
                          0x0f}},
};

// Chat: c_ui_element_chat_box vtable 0xc562a0, slot 0x1e (0x802240) runs about 60 times a second on the HUD chat
// box, and its byte +0x78 is 1 while chat is open (measured 2026-11-29 on 0x6b0b0b98, where they were 0xba5cf0 and
// 0x79f0a0; the function is byte-identical in later builds). Typing a W in chat must not grab a ladder.
constexpr uintptr_t kChatBoxVt = 0xc562a0, kChatUpdateRva = 0x802240, kChatOpen = 0x78;
using ChatFn = void(__fastcall*)(void*, void*, uint32_t);
ChatFn g_chat_update = nullptr;
bool g_chat_hooked = false;
std::atomic<uint64_t> g_pumps{0};
std::atomic<uint64_t> g_chat_open_pump{0}; // pump count when an open chat box was last seen

void __fastcall chat_detour(void* box, void* a, uint32_t b) {
    __try {
        if (*(reinterpret_cast<const uint8_t*>(box) + kChatOpen)) g_chat_open_pump.store(g_pumps + 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    g_chat_update(box, a, b);
}
bool chat_open() { return g_chat_hooked && g_chat_open_pump.load() + 3 >= g_pumps + 1; }

using PumpFn = void(__fastcall*)(void*, void*, void*, void*, void*, void*, void*, void*);
using HandlerFn = void(__fastcall*)(void*, void*, void*, void*, void*, uint32_t, uint32_t);
PumpFn g_pump = nullptr, g_pump2 = nullptr;
HandlerFn g_handler = nullptr;
bool g_ready = false;

uintptr_t g_vt_char = 0, g_vt_vehicle_ladder = 0, g_vt_scene_ladder = 0;
uint32_t g_vk = 'W';
std::string g_key_name = "W";
ULONGLONG g_cooldown_ms = 500;

// Game-thread state (only touched inside the pump detour).
bool g_release_pending = false;
uintptr_t g_release_ctx = 0, g_release_a = 0, g_release_net = 0, g_release_app = 0;
bool g_was_on_ladder = false;
bool g_wait_for_release = false;
ULONGLONG g_last_try = 0;
uint32_t g_grabs = 0;
uintptr_t g_logged_scene_vt = 0;
bool g_logged_behind = false, g_logged_no_front = false;

struct Snap {
    uintptr_t ctx, ch;
    bool on_ladder, seated, scoped, ui_block;
    uint32_t state;
    float health;
    uintptr_t hover_vehicle_vt, hover_scene_vt;
    bool has_front;  // front distance known (vehicle ladder with a physics body)
    double front;    // how far the character is in front of the ladder's climb point, metres
};

// Vehicle ladders (measured 2026-12-05). The hovered component's +0xb8 is its ladder run, which the game's attach
// code hands to the character. Run: double3 +0x00 bottom climb point (body frame, 0.5 m in front of the rungs),
// float3 +0x3c front normal (towards the climbing side), +0x58 the body's physics shape, whose world 4x4 double
// matrix (columns = axes, then origin) sits at +0x18. The hover sees ladders through walls, so from inside a hull
// the game would pull you through it: only grab from in front of the rungs. Measured: inside -1.08, grabs from
// outside +0.04..+0.67.
constexpr uintptr_t kCompRun = 0xb8, kRunNormal = 0x3c, kRunShape = 0x58, kShapeMatrix = 0x18, kCharPos = 0x68;
constexpr double kMinFront = -0.5; // the rungs' centre line

uintptr_t rd(uintptr_t a) { return *reinterpret_cast<const uintptr_t*>(a); }

// All game memory reads in one SEH-guarded place: a half-built or torn-down world reads as "nothing to do".
bool read_snap(uintptr_t app, Snap& s) {
    __try {
        memset(&s, 0, sizeof s);
        const uintptr_t base = rd(app + kAppCtx);
        if (!base) return false;
        s.ctx = base + 0x38;
        const uintptr_t first = rd(s.ctx);
        if (!first) return false;
        const uintptr_t local = rd(first + kCtxLocal);
        if (!local || *reinterpret_cast<const uint32_t*>(local) != 4) return false;
        const uintptr_t slot = rd(local + 0x90);
        if (!slot) return false;
        s.ch = rd(slot);
        if (!s.ch || rd(s.ch) != g_vt_char) return false;
        s.on_ladder = rd(s.ch + kCharLadder) != 0;
        s.seated = rd(s.ch + kCharSeat) != 0;
        s.scoped = rd(s.ch + kCharScope) != 0;
        s.state = *reinterpret_cast<const uint32_t*>(s.ch + kCharState);
        const uintptr_t info = rd(s.ch + kCharInfo);
        s.health = info ? *reinterpret_cast<const float*>(info + kInfoHealth) : 0.f;
        s.ui_block = *reinterpret_cast<const uint8_t*>(s.ctx + kCtxUiBlock) != 0;
        const uintptr_t hv = rd(s.ctx + kCtxHoverVehicle);
        const uintptr_t hs = rd(s.ctx + kCtxHoverScene);
        s.hover_vehicle_vt = hv ? rd(hv) : 0;
        s.hover_scene_vt = hs ? rd(hs) : 0;
        if (hv && s.hover_vehicle_vt == g_vt_vehicle_ladder) {
            const uintptr_t run = rd(hv + kCompRun);
            const uintptr_t shape = run ? rd(run + kRunShape) : 0;
            if (shape) {
                const double* m = reinterpret_cast<const double*>(shape + kShapeMatrix);
                const double* c = reinterpret_cast<const double*>(s.ch + kCharPos);
                const double* b = reinterpret_cast<const double*>(run);
                const float* n = reinterpret_cast<const float*>(run + kRunNormal);
                const double d[3] = {c[0] - m[12], c[1] - m[13], c[2] - m[14]};
                s.front = 0;
                for (int k = 0; k < 3; ++k) // body-frame position (rotation transposed) minus the climb point, along n
                    s.front += (d[0] * m[4 * k] + d[1] * m[4 * k + 1] + d[2] * m[4 * k + 2] - b[k]) * n[k];
                s.has_front = s.front == s.front; // not NaN
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool call_handler(uintptr_t ctx, uintptr_t a, uintptr_t net, uintptr_t app, uint32_t state) {
    __try {
        g_handler(reinterpret_cast<void*>(ctx), reinterpret_cast<void*>(a), reinterpret_cast<void*>(net),
                  reinterpret_cast<void*>(app + kAppArg5), reinterpret_cast<void*>(app + kAppArg6), kActionInteract,
                  state);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool forward_held() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId()) return false;
    return (GetAsyncKeyState(int(g_vk)) & 0x8000) != 0;
}

void after_pump(uintptr_t app, uintptr_t a, uintptr_t net) {
    if (g_release_pending) {
        // The interact "key" goes up one pump after it went down, like a real tap.
        g_release_pending = false;
        if (g_release_app == app) call_handler(g_release_ctx, g_release_a, g_release_net, g_release_app, 0);
        return;
    }
    Snap s;
    if (!read_snap(app, s)) {
        g_was_on_ladder = false;
        return;
    }
    if (g_was_on_ladder && !s.on_ladder) g_wait_for_release = true;
    g_was_on_ladder = s.on_ladder;

    if (!forward_held()) {
        g_wait_for_release = false;
        return;
    }
    if (g_wait_for_release || chat_open() || s.on_ladder || s.seated || s.scoped || s.ui_block || !(s.health > 0.f)) return;
    if (s.state > 7 || !((0x85u >> s.state) & 1)) return; // the game's own "can grab a ladder" states: 0, 2, 7

    const bool vehicle_ladder = s.hover_vehicle_vt && s.hover_vehicle_vt == g_vt_vehicle_ladder;
    const bool scene_ladder = s.hover_scene_vt && s.hover_scene_vt == g_vt_scene_ladder;
    if (s.hover_scene_vt && !scene_ladder && s.hover_scene_vt != g_logged_scene_vt) {
        // Map ladders: which class sits under the crosshair isn't known yet; log it so it can be added.
        g_logged_scene_vt = s.hover_scene_vt;
        swlog("hovered scene object vtable rva %llx (not c_scene_object_ladder)",
              static_cast<unsigned long long>(s.hover_scene_vt - game_base()));
    }
    if (!vehicle_ladder && !scene_ladder) return;
    if (vehicle_ladder && s.has_front && s.front < kMinFront) {
        if (!g_logged_behind) {
            g_logged_behind = true;
            swlog("ladder is behind a wall (%.2f m behind its climb point): not grabbing", -s.front);
        }
        return;
    }
    if (vehicle_ladder && !s.has_front && !g_logged_no_front) {
        g_logged_no_front = true;
        swlog("ladder has no physics body here, so its side can't be checked");
    }

    const ULONGLONG now = GetTickCount64();
    if (now - g_last_try < g_cooldown_ms) return;
    g_last_try = now;
    if (!call_handler(s.ctx, a, net, app, 1)) {
        swlog("interact call faulted; Ladder Grab turns itself off");
        g_ready = false;
        mod_status("Off: the interact call faulted (see ladder_grab.log)");
        return;
    }
    g_release_pending = true;
    g_release_ctx = s.ctx, g_release_a = a, g_release_net = net, g_release_app = app;
    if (++g_grabs <= 5 || g_grabs % 50 == 0)
        swlog("grab #%u (%s ladder, state %u)", g_grabs, vehicle_ladder ? "vehicle" : "map", s.state);
}

void __fastcall pump_detour(void* app, void* a, void* b, void* net, void* s5, void* s6, void* s7, void* s8) {
    g_pump(app, a, b, net, s5, s6, s7, s8);
    ++g_pumps;
    if (g_ready && app) after_pump(reinterpret_cast<uintptr_t>(app), reinterpret_cast<uintptr_t>(a),
                                   reinterpret_cast<uintptr_t>(net));
}

void __fastcall pump2_detour(void* app, void* a, void* b, void* net, void* s5, void* s6, void* s7, void* s8) {
    g_pump2(app, a, b, net, s5, s6, s7, s8);
    ++g_pumps;
    if (g_ready && app) after_pump(reinterpret_cast<uintptr_t>(app), reinterpret_cast<uintptr_t>(a),
                                   reinterpret_cast<uintptr_t>(net));
}

bool install_pump_hook() {
    if (!g_ready) return true; // switched off in setup(); nothing to hook
    const uintptr_t at = addr_find::live(kPumpRva);
    if (!at || !hook_address(at, reinterpret_cast<void*>(&pump_detour), reinterpret_cast<void**>(&g_pump))) {
        g_ready = false;
        mod_status("Off: couldn't hook the event pump (see ladder_grab.log)");
        swlog("hook on the event pump at rva %llx failed", static_cast<unsigned long long>(kPumpRva));
        return false;
    }
    const uintptr_t at2 = addr_find::live(kPump2Rva);
    if (!at2 || !hook_address(at2, reinterpret_cast<void*>(&pump2_detour), reinterpret_cast<void**>(&g_pump2)))
        swlog("hook on the multiplayer event pump at rva %llx failed: no grabs as a multiplayer client",
              static_cast<unsigned long long>(kPump2Rva)); // single player still works
    return true;
}
HookRegistrar g_reg{{"ladder grab event pump", false, &install_pump_hook}};

bool install_chat_hook() {
    if (!g_ready) return true;
    const uintptr_t vt = addr_find::live(kChatBoxVt), fn = addr_find::live(kChatUpdateRva);
    // Go through the vtable slot rather than the entry bytes, which another mod may have hooked.
    if (!vt || !fn || *reinterpret_cast<const uintptr_t*>(vt + 0x1e * 8) != fn ||
        !hook_address(fn, reinterpret_cast<void*>(&chat_detour),
                      reinterpret_cast<void**>(&g_chat_update))) {
        swlog("chat box hook failed: typing W in chat may grab a ladder");
        return true; // the grab still works; only the chat guard is missing
    }
    g_chat_hooked = true;
    return true;
}
HookRegistrar g_reg_chat{{"ladder grab chat guard", false, &install_chat_hook}};

bool setup() {
    // No build lock: the byte checks decide (0x6b0b0b98 kept 0x6afb81d6's addresses; 0x6b17ced0 moved everything).
    // 0x6b1c07cc (2026-12-11) kept 0x6b17ced0's addresses: every check and the vtable slots rechecked statically.
    // 0x6b1d3ac3 (v1.15.32, 2026-12-12) moved the code by 0x1000-0x1200; offsets and bytes unchanged (call rel only).
    // 0x6b21ad68 (2026-12-16) moved it again by 0x19e0-0x1b60 and the chat box vtable by +0x4368; same story.
    const uintptr_t base = game_base();
    swlog("game build %08x; addresses found at run time (reference build %08x, made on %08x)", game_build(),
          game_addrs::kRefBuild, kMadeOnBuild);
    const int missing = addr_find::init(game_addrs::kRecipes, game_addrs::kChecks,
                                        [](const char* name) { swlog("address not found on this build: %s", name); });
    swlog("%d of %zu addresses not found", missing, std::size(game_addrs::kRecipes));
    for (const Check& c : kChecks)
        if (!addr_find::same(uint32_t(c.rva), c.b, c.len)) {
            swlog("code at rva %llx doesn't match: off", static_cast<unsigned long long>(c.rva));
            mod_status("Off: the game code it needs looks different");
            return true;
        }
    g_vt_char = native_find_vtable("c_scene_object_character");
    g_vt_vehicle_ladder = native_find_vtable("c_scene_vehicle_component_ladder");
    g_vt_scene_ladder = native_find_vtable("c_scene_object_ladder");
    // The side check reads the character's position at +0x68: make sure the class's own getter still reads it there.
    const uintptr_t pos_get = addr_find::live(kCharPosGetRva);
    if (g_vt_char && (!pos_get || rd(g_vt_char + kCharPosGetSlot * 8) != pos_get)) {
        swlog("character position getter moved: off");
        mod_status("Off: the game code it needs looks different");
        return true;
    }
    if (!g_vt_char || !g_vt_vehicle_ladder) {
        swlog("vtables: character %llx vehicle ladder %llx: off", static_cast<unsigned long long>(g_vt_char),
              static_cast<unsigned long long>(g_vt_vehicle_ladder));
        mod_status("Off: game classes not found");
        return true;
    }
    std::wstring key;
    if (swml2::setting(L"ladder", L"forward", key) == SWML_OK && !key.empty()) {
        std::string k;
        k.reserve(key.size());
        for (const wchar_t wc : key) k.push_back(static_cast<char>(wc)); // plain narrowing, as before
        if (auto bnd = swml_input::parse(k); bnd && !bnd->modifiers) {
            g_vk = bnd->key;
            g_key_name = k;
            for (auto& ch : g_key_name) ch = char(toupper(static_cast<unsigned char>(ch)));
        } else {
            swlog("forward key '%s' not understood; using W", k.c_str());
        }
    }
    std::wstring cd;
    if (swml2::setting(L"ladder", L"cooldown_ms", cd) == SWML_OK && !cd.empty()) {
        const long v = _wtol(cd.c_str());
        if (v >= 100 && v <= 5000) g_cooldown_ms = ULONGLONG(v);
    }
    const uintptr_t handler = addr_find::live(kHandlerRva);
    if (!handler) {
        swlog("interact handler not found on this build: off");
        mod_status("Off: the game code it needs looks different");
        return true;
    }
    g_handler = reinterpret_cast<HandlerFn>(handler);
    g_ready = true;
    swlog("ready: forward %s, cooldown %llu ms, vtables character %llx vehicle ladder %llx map ladder %llx",
          g_key_name.c_str(), g_cooldown_ms, static_cast<unsigned long long>(g_vt_char - base),
          static_cast<unsigned long long>(g_vt_vehicle_ladder - base),
          static_cast<unsigned long long>(g_vt_scene_ladder ? g_vt_scene_ladder - base : 0));
    mod_status("OK - walk forward into a ladder to grab it");
    return true;
}
ModSetup registration{setup};
} // namespace
