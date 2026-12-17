// mirv_extended.dll - Strategic MIRV Mod for HighFleet (Steam 1.163)
//
// How it works (verified via Ghidra on Highfleet.exe v1.163):
//   - On the strategic map, launching 1 carrier missile (e.g. MDL_R3_MIRV_SILO)
//     flies as a single missile icon (m_count = 1 at Missile + 0x248).
//   - When the missile enters the tactical strike scene (InitMissileStrikeScene,
//     RVA 0x2D45C0) or aircraft interception scene (InitCraftsVsMissileScene,
//     RVA 0x2D0D20), the game reads the incoming Missile* from the global
//     vector at RVA 0x3A159C0 (Link::target at +0x8), checks m_count (+0x248),
//     and loops m_count times calling DefinePartEx (RVA 0x21B190) with m_oid
//     (+0x2B8) to spawn each live missile Body into the tactical arena.
//   - This mod multiplies m_count by warhead_count right before the scene
//     initializes and optionally swaps the spawned Body OID to submunition_oid
//     (e.g. MDL_NUKE_04), so 1 strategic missile becomes N real guided nuclear
//     missiles diving onto the target fleet, keeping the scene open until all
//     N warheads impact or are intercepted.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#include <MinHook.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

// ---------------------------------------------------------------------------
// Verified Steam 1.163 RVAs & Offsets
// ---------------------------------------------------------------------------
namespace rva {
constexpr uintptr_t InitMissileStrikeScene = 0x2D45C0;   // void __fastcall(void)
constexpr uintptr_t UpdateMissileStrikeScene = 0x2D4330; // bool __fastcall(void) - returns false when scene should exit
constexpr uintptr_t InitCraftsVsMissileScene = 0x2D0D20; // void __fastcall(void)
constexpr uintptr_t DefinePartEx = 0x21B190;             // void* __fastcall(void*, const char*, void*, int)
constexpr uintptr_t AssignMissileTarget = 0x263700;      // void __fastcall(void* body, void* strategicMissile)
constexpr uintptr_t LinkSetTarget = 0x194DE0;            // void __fastcall(void* link, void* target)
constexpr uintptr_t IsShipAlive = 0x73450;               // bool __fastcall(void* ship)
constexpr uintptr_t BodySetPosition = 0x521F0;           // void __fastcall(void* body, float x, float y)
constexpr uintptr_t BodySetVelocity = 0x51E20;           // void __fastcall(void* body, float vx, float vy)
constexpr uintptr_t BodySetHealth = 0x51DE0;             // void __fastcall(void* body, float hp)
constexpr uintptr_t BodyOnDestroy = 0x23AC0;             // void __fastcall(void* body) - calls Body::Explode
constexpr uintptr_t CreateStrategicExplosion = 0xF11B0;  // void __fastcall(void* missile, float dt, uint32_t param3)
constexpr uintptr_t ApplyNukeFleet = 0xF0CC0;            // void __fastcall(void* fleet, float explosive, float dist, float angle, uint8_t singleShip)
constexpr uintptr_t ExplosionRender = 0x104BF0;          // void __fastcall(void* explosion)
constexpr uintptr_t CalcEmpStrength = 0x2123E0;          // float __fastcall(float explosive, float dist, float maxCap)
constexpr uintptr_t HudRender = 0x29A7D0;                // void __fastcall(void* hud) - active HUD render pass (fonts & lines)
constexpr uintptr_t ScreenToWorld = 0x1A8670;            // void __fastcall(float* xy, uint8_t flag, float scale)
constexpr uintptr_t GetNodeScreenPos = 0x48B10;          // void* __fastcall(void* node, float* outXY)
constexpr uintptr_t CursorNodeGlobal = 0x3C0D40;         // void* in-game virtual cursor Node*
constexpr uintptr_t DrawThickLine = 0x248BA0;            // void __fastcall(Vec2f p1, Vec2f p2, float width, uint32_t col, uint64_t, uint8_t screen, float z, uint32_t col2, int blend)
constexpr uintptr_t GetGameFont = 0x1A8710;              // void* __fastcall(const char* name, float scale, int align, uint32_t color)
constexpr uintptr_t DrawFontText = 0x16F290;             // void __cdecl(void* font, float x, float y, int align, const char* fmt, ...)
constexpr uintptr_t ScreenWidthGlobal = 0x3A158FC;       // int32_t game render width
constexpr uintptr_t ScreenHeightGlobal = 0x3A13E5C;      // int32_t game render height
constexpr uintptr_t Box2dScaleGlobal = 0x3C0E10;         // float world-to-Box2D meters scale (DAT_1403c0e10)
constexpr uintptr_t ExplosionUpdateEmpRet = 0x1162D1;    // return address of EMP CalcEmpStrength call inside Explosion::Update (0x1162CC)
constexpr uintptr_t Logic10AirburstRet = 0x3816A;        // return address inside case 10 X-only airburst check
constexpr uintptr_t Logic10InitHealthRet = 0x3840D;      // return address inside case 10 tick-0 SetHealth(10.0f)
constexpr uintptr_t StrikeFromRight = 0x3C2B69;          // uint8_t: 0 = left (-1500), 1 = right (+1500)
constexpr uintptr_t IncomingMissilesVec = 0x3A159C0;     // std::vector<Link> (begin at +0, end at +8)
constexpr uintptr_t ActiveStrikeMissilesVec = 0x7FC73D8; // std::vector<Link> of live missile Bodies in strike scene
constexpr uintptr_t ActiveStrikeShipsVec = 0x7FC7590;    // std::vector<Link> of live defending Creature* in strike scene
constexpr uintptr_t DefendingShipsVec = 0x3FAA5D8;       // std::vector<Link> of defending Creature* in strike scene

// Used only to verify SteamStub has finished decrypting .text on startup
constexpr uintptr_t BodySetAngle = 0x51850;
constexpr uintptr_t FireShellSetAngleCall1 = 0x30F3B;
constexpr uintptr_t FireShellSetAngleCall2 = 0x3148A;
} // namespace rva

namespace off {
constexpr uintptr_t LinkTarget = 0x08;          // Link::target
constexpr uintptr_t LinkStride = 0x18;          // sizeof(Link)
constexpr uintptr_t NodeName = 0xC8;            // Node::name (EscadraString)
constexpr uintptr_t BodyPosX = 0x128;           // float Body::x
constexpr uintptr_t BodyPosY = 0x12C;           // float Body::y
constexpr uintptr_t BodyVelX = 0x130;           // float Body::vx
constexpr uintptr_t BodyVelY = 0x134;           // float Body::vy
constexpr uintptr_t BodyAngle = 0x138;          // float Body::angle
constexpr uintptr_t BodyB2Body = 0x178;         // b2Body* Box2D physics body pointer (m_flags uint16_t at +0x04, e_bulletFlag = 0x0008)
constexpr uintptr_t BodyHealth = 0x2C8;         // float Body::m_health
constexpr uintptr_t BodyHealthMax = 0x2CC;      // float Body::m_health_max
constexpr uintptr_t BodyExplosive = 0x2DC;      // float Body::explosive
constexpr uintptr_t BodyAp = 0x2E0;             // float Body::ap (armor penetration)
constexpr uintptr_t BodyBlastType = 0x2E4;      // int32_t Body::blast_type (4 = nuclear)
constexpr uintptr_t BodyLogic = 0x3C4;          // int32_t Body::projectile_logic
constexpr uintptr_t MissileCount = 0x248;       // int32_t m_count in strategic Missile object
constexpr uintptr_t MissileOid = 0x2B8;         // EscadraString m_oid in strategic Missile object
constexpr uintptr_t MissileExplosive = 0x2F0;   // float m_explosive in strategic Missile object
constexpr uintptr_t ExpIntensity = 0x24C;       // float Explosion::intensity (used for render alpha = intensity / 100)
constexpr uintptr_t ExpRadius = 0x254;          // float Explosion::radius (map units, 1 unit = 0.7 km)
constexpr uintptr_t ExpExplosive = 0x258;       // float Explosion::explosive
constexpr uintptr_t ExpIsNuclear = 0x260;       // uint8_t Explosion::is_nuclear
constexpr uintptr_t FleetShipList = 0x100;      // std::list<Ship*>* sentinel pointer in Fleet
constexpr uintptr_t FleetShipCount = 0x108;     // size_t ship count in Fleet
constexpr uintptr_t BodyTargetLink = 0x490;     // Body::projectile_link_1 (guided target Link)
constexpr uintptr_t CreatureValid = 0x48;       // int32_t Creature valid/alive flag (0 = destroyed)
constexpr uintptr_t CreatureActive = 0xEC;      // uint8_t Creature active in tactical scene (0 = removed)
constexpr uintptr_t CreatureBridgeHp = 0xAD4;   // float Creature bridge/core HP (<= 0.0f = destroyed)
constexpr uintptr_t CreatureState = 0xBDC;      // int32_t Creature tactical state (7 = destroyed)
constexpr uintptr_t CreatureDeathTime = 0xBE0;  // double Creature destruction timestamp (!= 0.0 = destroyed)
constexpr uintptr_t CreatureNoValueFlag = 0xC19;
constexpr uintptr_t CreaturePartsVec = 0x1330;  // std::vector<Link> of ship's Body* parts (begin +0x0, end +0x8)
constexpr uintptr_t CreatureCombatValue = 0x15F8;
} // namespace off

// ---------------------------------------------------------------------------
// Config
// ---------------------------------------------------------------------------
struct MirvVariant {
    std::string carrier_oid;
    std::string submunition_oid;
    int warhead_count = 4;
    float strategic_blast_radius_km = 0.0f;
    float warhead_dive_speed = -1.0f; // < 0: inherit global warhead_dive_speed
    float vertical_stagger = 1200.0f; // min vertical spacing when warheads share X
    bool spawn_above_target = true;   // true: above each ship; false: spread evenly across top edge
    bool force_ballistic_logic = false; // true: use logic=10 ballistic dive guidance (avoids logic=1 cruise pull-up)
    std::string entry_mode;           // "" (default), "above_target", "top_spread", "top_corners", "side"
    float interval_sec = 0.0f;        // staggered entry delay between consecutive warheads (seconds)
};

struct Config {
    bool enabled = true;
    std::vector<std::string> carrier_oids{"MDL_R3_MIRV_SILO"};
    std::string submunition_oid = "MDL_NUKE_04"; // empty = spawn warhead_count copies of carrier_oid
    int warhead_count = 4;
    bool independent_targeting = true;           // assign each warhead to a different enemy ship
    bool top_down_attack = true;                 // dive vertically from top of screen instead of side entry
    bool spawn_above_target = true;              // spawn directly above each assigned target's X with smart altitude stagger
    float top_down_altitude = 1400.0f;           // starting altitude above ground (y = -altitude) for warhead #1
    float salvo_spacing_x = 450.0f;              // stagger spacing between warheads (vertical in top-down, horizontal in side mode)
    float warhead_health = 80.0f;                // > 0: override Body::m_health & m_health_max (vanilla MDL_NUKE_04 is 10)
    float warhead_dive_speed = 3600.0f;          // > 0: initial reentry velocity along nose direction (units/sec)
    float strategic_blast_radius_km = 1000.0f;   // > 0: override strategic map shockwave & EMP radius (km) exclusively for MIRV
    float emp_max_hours = 4.0f;                  // max EMP blackout duration (in-game hours) at ground zero for MIRV wave
    float strike_scene_extra_sec = 2.0f;         // extra seconds to keep strike scene open after all MIRV warheads detonate
    std::vector<MirvVariant> variants{
        {"MDL_R3_MIRV_SILO", "MDL_NUKE_04", 6, 1000.0f, 5000.0f, 1200.0f, true, false, "above_target", 0.0f},
        {"MDL_R3_MIRV_CONV_SILO", "MDL_MIRV_X32_CONV", 6, 0.0f, 20000.0f, 200.0f, false, false, "manual_aim", 0.0f},
    };
};

static Config g_cfg;

// ---------------------------------------------------------------------------
// Paths & Logging
// ---------------------------------------------------------------------------
static fs::path g_gameDir;
static uintptr_t g_gameBase = 0;
static SRWLOCK g_logLock = SRWLOCK_INIT;
static FILE* g_log = nullptr;

static void Log(const char* fmt, ...) {
    AcquireSRWLockExclusive(&g_logLock);
    if (g_log) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        std::fprintf(g_log, "[%04u-%02u-%02u %02u:%02u:%02u.%03u] ", st.wYear, st.wMonth, st.wDay,
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list ap;
        va_start(ap, fmt);
        std::vfprintf(g_log, fmt, ap);
        va_end(ap);
        std::fputc('\n', g_log);
        std::fflush(g_log);
    }
    ReleaseSRWLockExclusive(&g_logLock);
}

static void OpenLog() {
    std::error_code ec;
    fs::path dir = g_gameDir / "Modloader" / "logs";
    fs::create_directories(dir, ec);
    g_log = _wfsopen((dir / "mirv_extended.log").c_str(), L"w", _SH_DENYWR);
}

// ---------------------------------------------------------------------------
// SEH-guarded memory helpers (no C++ objects with destructors inside __try)
// ---------------------------------------------------------------------------
template <class T>
static bool SafeRead(uintptr_t addr, T& out) {
    __try {
        out = *reinterpret_cast<volatile T*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <class T>
static bool SafeWrite(uintptr_t addr, T value) {
    __try {
        *reinterpret_cast<volatile T*>(addr) = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SafeCopy(void* dst, const void* src, size_t n) {
    __try {
        std::memcpy(dst, src, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Reads an MSVC x64 std::string / EscadraString: 16-byte SSO buffer or heap
// pointer, size at +0x10, capacity at +0x18 (heap when capacity > 15).
static bool ReadEscadraString(uintptr_t addr, char* out, size_t outCap) {
    __try {
        uint64_t len = *reinterpret_cast<uint64_t*>(addr + 0x10);
        uint64_t cap = *reinterpret_cast<uint64_t*>(addr + 0x18);
        if (cap < 15 || len > cap || len > 4096) return false;
        const char* src = cap > 15 ? *reinterpret_cast<const char* const*>(addr)
                                   : reinterpret_cast<const char*>(addr);
        if (!src) return false;
        size_t n = static_cast<size_t>(std::min<uint64_t>(len, outCap - 1));
        for (size_t i = 0; i < n; ++i) out[i] = src[i];
        out[n] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SafeStrEq(const char* a, const char* b) {
    if (!a || !b) return false;
    __try {
        return std::strcmp(a, b) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static const MirvVariant* FindVariantByCarrier(const char* oid) {
    if (!oid || !oid[0]) return nullptr;
    for (const auto& v : g_cfg.variants) {
        if (!v.carrier_oid.empty() && SafeStrEq(oid, v.carrier_oid.c_str())) return &v;
    }
    return nullptr;
}

static bool IsCarrierOid(const char* oid) {
    if (FindVariantByCarrier(oid) != nullptr) return true;
    if (!oid || !oid[0]) return false;
    for (const auto& c : g_cfg.carrier_oids) {
        if (!c.empty() && SafeStrEq(oid, c.c_str())) return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Hook state & Detours
// ---------------------------------------------------------------------------
using SceneInitFn = void(__fastcall*)(void);
using StrikeSceneUpdateFn = bool(__fastcall*)(void);
using DefinePartExFn = void*(__fastcall*)(void* editorParts, const char* oid, void* parent, int flag);
using AssignMissileTargetFn = void(__fastcall*)(void* body, void* strategicMissile);
using LinkSetTargetFn = void(__fastcall*)(void* link, void* target);
using IsShipAliveFn = bool(__fastcall*)(void* ship);
using BodySetPositionFn = void(__fastcall*)(void* body, float x, float y);
using BodySetVelocityFn = void(__fastcall*)(void* body, float vx, float vy);
using BodySetAngleFn = void(__fastcall*)(void* body, float angle);
using BodySetHealthFn = void(__fastcall*)(void* body, float hp);
using BodyOnDestroyFn = void(__fastcall*)(void* body);
using CreateStrategicExplosionFn = void(__fastcall*)(void* missile, float dt, uint32_t param3);
using ApplyNukeFleetFn = void(__fastcall*)(void* fleet, float explosive, float dist, float angle, uint8_t singleShip);
using ExplosionRenderFn = void(__fastcall*)(void* explosion);
using CalcEmpStrengthFn = float(__fastcall*)(float explosive, float dist, float maxCap);

static SceneInitFn g_origInitMissileStrike = nullptr;
static StrikeSceneUpdateFn g_origUpdateMissileStrike = nullptr;
static SceneInitFn g_origInitCraftsVsMissile = nullptr;
static DefinePartExFn g_origDefinePartEx = nullptr;
static AssignMissileTargetFn g_origAssignMissileTarget = nullptr;
static LinkSetTargetFn g_linkSetTarget = nullptr;
static IsShipAliveFn g_isShipAlive = nullptr;
static BodySetPositionFn g_bodySetPosition = nullptr;
static BodySetVelocityFn g_bodySetVelocity = nullptr;
static BodySetAngleFn g_bodySetAngle = nullptr;
static BodySetHealthFn g_origBodySetHealth = nullptr;
static BodyOnDestroyFn g_origBodyOnDestroy = nullptr;
struct Vec2f {
    float x;
    float y;
};
using HudRenderFn = void(__fastcall*)(void* hud);
using ScreenToWorldFn = void(__fastcall*)(float* xy, uint8_t flag, float scale);
using GetNodeScreenPosFn = void*(__fastcall*)(void* node, float* outXY);
using DrawThickLineFn = void(__fastcall*)(Vec2f p1, Vec2f p2, float thickness, uint32_t color,
                                          uint64_t unused5, uint8_t isScreenSpace, float z,
                                          uint32_t color2, int32_t blendMode);
using GetGameFontFn = void*(__fastcall*)(const char* name, float scale, int32_t align, uint32_t color);
using DrawFontTextFn = void(__cdecl*)(void* font, float x, float y, int32_t align, const char* fmt, ...);

static CreateStrategicExplosionFn g_origCreateStrategicExplosion = nullptr;
static ApplyNukeFleetFn g_origApplyNukeFleet = nullptr;
static ExplosionRenderFn g_origExplosionRender = nullptr;
static CalcEmpStrengthFn g_origCalcEmpStrength = nullptr;
static HudRenderFn g_origHudRender = nullptr;
static ScreenToWorldFn g_screenToWorld = nullptr;
static GetNodeScreenPosFn g_getNodeScreenPos = nullptr;
static DrawThickLineFn g_drawThickLine = nullptr;
static GetGameFontFn g_getGameFont = nullptr;
static DrawFontTextFn g_drawFontText = nullptr;

struct ActiveManualWarhead {
    void* body = nullptr;
    size_t index = 0;
    float aimX = 0.0f;
    float diveSpeed = 20000.0f;
    uint64_t spawnMs = 0;
    uint64_t lastTickMs = 0;
    uint64_t lastSampleMs = 0;
    float lastY = 0.0f;
};
static SRWLOCK g_manualLock = SRWLOCK_INIT;
static std::vector<void*> g_manualReserveWarheads;
static std::vector<ActiveManualWarhead> g_manualActiveWarheads;
static std::atomic<bool> g_manualAimActive{false};
static std::atomic<float> g_manualAimWorldX{0.0f};
static std::atomic<float> g_manualAimWorldY{0.0f};
static std::atomic<float> g_manualCursorScreenX{0.0f};
static std::atomic<float> g_manualCursorScreenY{0.0f};
static std::atomic<bool> g_manualAutoMode{false};
static uintptr_t g_autoCurrentTargetShip = 0;
static bool g_autoHasTarget = false;
static float g_autoTargetX = 0.0f;
static float g_autoTargetY = 50.0f;
static size_t g_autoNextShipIdx = 0;
static uint64_t g_autoWaitUntilMs = 0;
static uint64_t g_autoLockSinceMs = 0;
static uint64_t g_autoLastTickMs = 0;
static uint32_t g_autoRngState = 0x13579BDFu;
static std::atomic<float> g_manualDiveSpeed{3600.0f};
static std::atomic<size_t> g_manualFiredCount{0};
static std::atomic<size_t> g_manualTotalCount{0};
static std::atomic<uint64_t> g_manualLastFireMs{0};
static std::atomic<bool> g_manualLmbWasDown{false};
static std::atomic<float> g_mirvStrategicExplosive{0.0f};
static std::atomic<bool> g_mirvStrikeSceneActive{false};
static std::atomic<uint64_t> g_mirvStrikeStartMs{0};
static std::atomic<uint64_t> g_mirvStrikeEndMs{0};

struct TrackedWarhead {
    void* body = nullptr;
    size_t index = 0;
    uint64_t spawnTickMs = 0;
    float spawnX = 0.f;
    float spawnY = 0.f;
    uintptr_t targetShip = 0;
    float targetX = 0.f;
    float targetY = 0.f;
    bool loggedSuppress = false;
};
static SRWLOCK g_trackLock = SRWLOCK_INIT;
static std::vector<TrackedWarhead> g_trackedWarheads;

static void TrackWarhead(void* body, size_t idx, float sx, float sy, uintptr_t ship, float tx, float ty) {
    AcquireSRWLockExclusive(&g_trackLock);
    if (g_trackedWarheads.size() > 64) g_trackedWarheads.clear();
    g_trackedWarheads.push_back({body, idx, GetTickCount64(), sx, sy, ship, tx, ty, false});
    ReleaseSRWLockExclusive(&g_trackLock);
}

static bool IsTrackedWarhead(void* body) {
    bool found = false;
    AcquireSRWLockShared(&g_trackLock);
    for (const auto& tw : g_trackedWarheads) {
        if (tw.body == body) {
            found = true;
            break;
        }
    }
    ReleaseSRWLockShared(&g_trackLock);
    return found;
}

static bool PeekTrackedWarhead(void* body, TrackedWarhead& out, bool markSuppressLogged) {
    bool found = false;
    AcquireSRWLockExclusive(&g_trackLock);
    for (auto& tw : g_trackedWarheads) {
        if (tw.body == body) {
            out = tw;
            if (markSuppressLogged) tw.loggedSuppress = true;
            found = true;
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_trackLock);
    return found;
}

static bool PopTrackedWarhead(void* body, TrackedWarhead& out) {
    bool found = false;
    AcquireSRWLockExclusive(&g_trackLock);
    for (auto it = g_trackedWarheads.begin(); it != g_trackedWarheads.end(); ++it) {
        if (it->body == body) {
            out = *it;
            g_trackedWarheads.erase(it);
            found = true;
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_trackLock);
    return found;
}

static void ClearTrackedWarheads() {
    AcquireSRWLockExclusive(&g_trackLock);
    g_trackedWarheads.clear();
    ReleaseSRWLockExclusive(&g_trackLock);
}

static thread_local bool t_mirvStrikeActive = false;
static thread_local bool t_mirvSwapOid = false;
static thread_local std::string t_mirvSubmunitionOid;
static thread_local float t_mirvDiveSpeed = 3600.0f;
static thread_local float t_mirvVerticalStagger = 1200.0f;
static thread_local bool t_mirvSpawnAboveTarget = true;
static thread_local bool t_mirvForceBallistic = false;
static thread_local std::string t_mirvEntryMode;
static thread_local float t_mirvIntervalSec = 0.0f;
static thread_local int t_mirvTotalWarheads = 0;
static thread_local int t_mirvSpawnedCount = 0;
static thread_local size_t t_mirvTargetIdx = 0;
static thread_local std::vector<void*> t_mirvWarheads;
static thread_local std::vector<std::pair<float, float>> t_mirvSpawnedPos;

static bool SafeCallBodySetPosition(void* body, float x, float y) {
    if (!g_bodySetPosition || !body) return false;
    __try {
        g_bodySetPosition(body, x, y);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SafeCallBodySetAngle(void* body, float angle) {
    if (!g_bodySetAngle || !body) return false;
    __try {
        g_bodySetAngle(body, angle);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SafeCallBodySetVelocity(void* body, float vx, float vy) {
    if (!g_bodySetVelocity || !body) return false;
    __try {
        g_bodySetVelocity(body, vx, vy);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void EnableBodyBulletCcd(void* body) {
    if (!body) return;
    uintptr_t b2 = 0;
    if (SafeRead(reinterpret_cast<uintptr_t>(body) + off::BodyB2Body, b2) && b2 != 0) {
        uint16_t flags = 0;
        if (SafeRead(b2 + 0x04, flags)) {
            SafeWrite<uint16_t>(b2 + 0x04, static_cast<uint16_t>(flags | 0x0008)); // b2Body::e_bulletFlag
        }
    }
}

static bool SafeCallScreenToWorld(float& x, float& y) {
    if (!g_screenToWorld) return false;
    float pt[2] = {x, y};
    __try {
        g_screenToWorld(pt, 0, 1.0f);
        if (std::isfinite(pt[0]) && std::isfinite(pt[1])) {
            x = pt[0];
            y = pt[1];
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SafeCallDrawLineWorld(float x1, float y1, float x2, float y2, float thickness, uint32_t color) {
    if (!g_drawThickLine) return false;
    __try {
        g_drawThickLine(Vec2f{x1, y1}, Vec2f{x2, y2}, thickness, color, 0, 0, 0.0f, 1, 2);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SafeCallDrawLineScreen(float x1, float y1, float x2, float y2, float thickness, uint32_t color) {
    if (!g_drawThickLine) return false;
    __try {
        g_drawThickLine(Vec2f{x1, y1}, Vec2f{x2, y2}, thickness, color, 0, 1, 0.0f, 1, 2);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static const char* SafeDrawHudText(float x, float y, int32_t align, float scale, uint32_t color, const char* text, void*& outFont) {
    outFont = nullptr;
    if (!g_getGameFont || !g_drawFontText || !text) return nullptr;
    static const char* kFonts[] = {"vcr_21", "dinpro_20_black", "dinpro_18_black_shadow", "dinpro_14_bold", "dinpro_14_reg", "flash_large"};
    __try {
        for (const char* name : kFonts) {
            void* font = g_getGameFont(name, scale, 2, color);
            if (font) {
                outFont = font;
                g_drawFontText(font, x, y, align, "%s", text);
                return name;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return nullptr;
}

static bool SafeCallGetNodeScreenPos(void* node, float& outX, float& outY) {
    if (!g_getNodeScreenPos || !node) return false;
    float xy[2] = {0.0f, 0.0f};
    __try {
        g_getNodeScreenPos(node, xy);
        if (std::isfinite(xy[0]) && std::isfinite(xy[1])) {
            outX = xy[0];
            outY = xy[1];
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SafeCallGetCursorScreenPos(float& outX, float& outY) {
    uintptr_t cursorNode = 0;
    if (!SafeRead(g_gameBase + rva::CursorNodeGlobal, cursorNode) || cursorNode == 0) return false;
    return SafeCallGetNodeScreenPos(reinterpret_cast<void*>(cursorNode), outX, outY);
}

constexpr float kAutoBtnX = 24.0f;
constexpr float kAutoBtnY = 74.0f;
constexpr float kAutoBtnW = 148.0f;
constexpr float kAutoBtnH = 34.0f;

static bool IsPointInAutoBtn(float sx, float sy) {
    return sx >= kAutoBtnX && sx <= (kAutoBtnX + kAutoBtnW) &&
           sy >= kAutoBtnY && sy <= (kAutoBtnY + kAutoBtnH);
}

static uint32_t AutoNextRand() {
    uint32_t x = g_autoRngState;
    if (x == 0) x = 0x2468ACE1u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_autoRngState = x;
    return x;
}

static void ResetAutoTargetingState() {
    g_manualAutoMode.store(false, std::memory_order_relaxed);
    g_autoCurrentTargetShip = 0;
    g_autoHasTarget = false;
    g_autoTargetX = 0.0f;
    g_autoTargetY = 50.0f;
    g_autoNextShipIdx = 0;
    g_autoWaitUntilMs = 0;
    g_autoLockSinceMs = 0;
    g_autoLastTickMs = 0;
}

static void UpdateManualAimCursor() {
    float sx = 0.0f, sy = 0.0f;
    bool gotScreen = SafeCallGetCursorScreenPos(sx, sy);

    if (!gotScreen) {
        HWND hwnd = GetForegroundWindow();
        if (!hwnd) return;
        DWORD fgPid = 0;
        GetWindowThreadProcessId(hwnd, &fgPid);
        if (fgPid != GetCurrentProcessId()) return;

        POINT pt{};
        RECT rc{};
        if (!GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt) || !GetClientRect(hwnd, &rc)) return;
        const float cw = static_cast<float>(std::max<LONG>(rc.right - rc.left, 1));
        const float ch = static_cast<float>(std::max<LONG>(rc.bottom - rc.top, 1));

        int32_t gameW = 0, gameH = 0;
        SafeRead(g_gameBase + rva::ScreenWidthGlobal, gameW);
        SafeRead(g_gameBase + rva::ScreenHeightGlobal, gameH);
        sx = (gameW > 0) ? (static_cast<float>(pt.x) * (static_cast<float>(gameW) / cw))
                         : static_cast<float>(pt.x);
        sy = (gameH > 0) ? (static_cast<float>(pt.y) * (static_cast<float>(gameH) / ch))
                         : static_cast<float>(pt.y);
    }

    g_manualCursorScreenX.store(sx, std::memory_order_relaxed);
    g_manualCursorScreenY.store(sy, std::memory_order_relaxed);

    // When Auto-Targeting is active, the auto state machine drives the aiming laser world X/Y.
    if (g_manualAutoMode.load(std::memory_order_relaxed)) {
        return;
    }

    float wx = sx, wy = sy;
    if (SafeCallScreenToWorld(wx, wy)) {
        g_manualAimWorldX.store(std::clamp(wx, -4000.0f, 4000.0f), std::memory_order_relaxed);
        g_manualAimWorldY.store(std::clamp(wy, -3000.0f, 300.0f), std::memory_order_relaxed);
    }
}

static void ClearManualAimState() {
    g_manualAimActive.store(false, std::memory_order_relaxed);
    ResetAutoTargetingState();
    AcquireSRWLockExclusive(&g_manualLock);
    g_manualReserveWarheads.clear();
    g_manualActiveWarheads.clear();
    ReleaseSRWLockExclusive(&g_manualLock);
}

static void ApplyWarheadBuffs(void* body, float angleRad) {
    if (!body) return;
    const uintptr_t b = reinterpret_cast<uintptr_t>(body);
    if (g_cfg.warhead_health > 0.0f) {
        SafeWrite<float>(b + off::BodyHealthMax, g_cfg.warhead_health);
        SafeWrite<float>(b + off::BodyHealth, g_cfg.warhead_health);
    }
    const float diveSpeed = (t_mirvDiveSpeed >= 0.0f) ? t_mirvDiveSpeed : g_cfg.warhead_dive_speed;
    if (diveSpeed > 0.0f) {
        // HighFleet forward vector for angle `a` is (+sin(a), -cos(a)).
        const float vx = std::sin(angleRad) * diveSpeed;
        const float vy = -std::cos(angleRad) * diveSpeed;
        SafeCallBodySetVelocity(body, vx, vy);
    }
}

static bool ReadCreatureMedianXY(uintptr_t creature, float& outX, float& outY) {
    outX = 0.f;
    outY = 0.f;
    if (creature == 0) return false;

    uintptr_t begin = 0, end = 0;
    if (SafeRead(creature + off::CreaturePartsVec, begin) &&
        SafeRead(creature + off::CreaturePartsVec + 8, end) &&
        begin != 0 && end > begin) {
        const size_t rawCount = static_cast<size_t>((end - begin) / off::LinkStride);
        const size_t capped = std::min<size_t>(rawCount, 512);
        std::vector<float> xs;
        std::vector<float> ys;
        xs.reserve(capped);
        ys.reserve(capped);
        for (size_t i = 0; i < capped; ++i) {
            uintptr_t part = 0;
            if (!SafeRead(begin + i * off::LinkStride + off::LinkTarget, part) || part == 0) continue;
            float px = 0.f, py = 0.f;
            if (SafeRead(part + off::BodyPosX, px) && SafeRead(part + off::BodyPosY, py) &&
                std::isfinite(px) && std::isfinite(py) && (std::fabs(px) > 1.0f || std::fabs(py) > 1.0f)) {
                xs.push_back(px);
                ys.push_back(py);
            }
        }
        if (!xs.empty()) {
            const size_t mid = xs.size() / 2;
            std::nth_element(xs.begin(), xs.begin() + mid, xs.end());
            std::nth_element(ys.begin(), ys.begin() + mid, ys.end());
            outX = xs[mid];
            outY = ys[mid];
            return true;
        }
    }

    float cx = 0.f, cy = 0.f;
    if (SafeRead(creature + off::BodyPosX, cx) && SafeRead(creature + off::BodyPosY, cy) &&
        std::isfinite(cx) && std::isfinite(cy) && (std::fabs(cx) > 1.0f || std::fabs(cy) > 1.0f)) {
        outX = cx;
        outY = cy;
        return true;
    }
    return false;
}

static bool ReadCreatureCenterXY(uintptr_t creature, float& outX, float& outY) {
    outX = 0.f;
    outY = 0.f;
    if (creature == 0) return false;

    uintptr_t begin = 0, end = 0;
    if (SafeRead(creature + off::CreaturePartsVec, begin) &&
        SafeRead(creature + off::CreaturePartsVec + 8, end) &&
        begin != 0 && end > begin) {
        const size_t rawCount = static_cast<size_t>((end - begin) / off::LinkStride);
        const size_t capped = std::min<size_t>(rawCount, 512);
        double sumX = 0.0;
        double sumY = 0.0;
        size_t valid = 0;
        for (size_t i = 0; i < capped; ++i) {
            uintptr_t part = 0;
            if (!SafeRead(begin + i * off::LinkStride + off::LinkTarget, part) || part == 0) continue;
            float px = 0.f, py = 0.f;
            if (SafeRead(part + off::BodyPosX, px) && SafeRead(part + off::BodyPosY, py) &&
                std::isfinite(px) && std::isfinite(py)) {
                sumX += static_cast<double>(px);
                sumY += static_cast<double>(py);
                ++valid;
            }
        }
        if (valid > 0) {
            outX = static_cast<float>(sumX / static_cast<double>(valid));
            outY = static_cast<float>(sumY / static_cast<double>(valid));
            return true;
        }
    }

    // Fallback to Creature's own Body::x/y if parts vector is empty
    float cx = 0.f, cy = 0.f;
    if (SafeRead(creature + off::BodyPosX, cx) && SafeRead(creature + off::BodyPosY, cy) &&
        std::isfinite(cx) && std::isfinite(cy) && (cx != 0.f || cy != 0.f)) {
        outX = cx;
        outY = cy;
        return true;
    }
    return false;
}

static void StaggerWarheadPosition(void* body, size_t idx, size_t total, bool allowTopDown,
                                   bool hasTargetPos, float targetX, float targetY,
                                   float& outX, float& outY, float& outAngle) {
    outX = 0.f;
    outY = 0.f;
    outAngle = 0.f;
    if (!body) return;

    float curX = 0.f, curY = 0.f;
    uint8_t fromRight = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(body) + off::BodyPosX, curX) ||
        !SafeRead(reinterpret_cast<uintptr_t>(body) + off::BodyPosY, curY) ||
        !SafeRead(g_gameBase + rva::StrikeFromRight, fromRight)) {
        return;
    }

    if (allowTopDown && t_mirvEntryMode == "top_corners") {
        // Approach from ONE top corner matching the missile's arrival side (StrikeFromRight),
        // staggered along the entry vector by `idx * interval_sec * speed` (e.g. 0.2s apart)
        // with a slight vertical fan so warheads enter one-by-one without colliding.
        constexpr float kPi = 3.14159265358979323846f;
        const float sideSign = (fromRight != 0) ? 1.0f : -1.0f;
        const float cornerX = sideSign * 1450.0f;
        const float cornerY = -950.0f + static_cast<float>(idx) * 70.0f;

        const float aimX = hasTargetPos ? targetX : 0.0f;
        const float aimY = hasTargetPos ? (targetY + 60.0f) : 100.0f;
        const float dx = aimX - cornerX;
        const float dy = aimY - cornerY;
        float newAngle = std::atan2(dx, -dy);

        // Aim cleanly into the ship (~16..42 deg below horizontal) so fast warheads don't skim over the roof.
        if (sideSign < 0.0f) {
            newAngle = std::clamp(newAngle, 1.85f, 2.30f); // +106 deg .. +132 deg (down-right)
        } else {
            newAngle = std::clamp(newAngle, -2.30f, -1.85f); // -132 deg .. -106 deg (down-left)
        }

        const float speed = (t_mirvDiveSpeed > 0.0f) ? t_mirvDiveSpeed : 1600.0f;
        // Cap spacing speed at 1600 so later warheads (#5/#6) never spawn too far off-screen and time out on fuel.
        const float spacingSpeed = std::min(speed, 1600.0f);
        const float delayDist = static_cast<float>(idx) * std::max(t_mirvIntervalSec, 0.0f) * spacingSpeed;
        // Pull back opposite to forward direction (+sin(a), -cos(a))
        const float newX = cornerX - std::sin(newAngle) * delayDist;
        const float newY = cornerY + std::cos(newAngle) * delayDist;

        t_mirvSpawnedPos.push_back({newX, newY});
        if (SafeCallBodySetPosition(body, newX, newY)) {
            outX = newX;
            outY = newY;
        } else {
            outX = curX;
            outY = curY;
        }
        SafeCallBodySetAngle(body, newAngle);
        ApplyWarheadBuffs(body, newAngle);
        outAngle = newAngle * (180.0f / kPi);
        return;
    }

    if (allowTopDown && g_cfg.top_down_attack && t_mirvEntryMode != "side") {
        // HighFleet angle convention (verified via Body::SetAngle 0x51850):
        //   0 = UP (-y), +pi/2 = RIGHT (+x), -pi/2 = LEFT (-x), pi = DOWN (+y)
        //   direction(a) = (+sin(a), -cos(a)) => atan2(dx, -dy) aims along (dx, dy).
        constexpr float kPi = 3.14159265358979323846f;
        const float baseAlt = std::clamp(g_cfg.top_down_altitude, 1050.0f, 4000.0f);
        const float stepY = std::max(g_cfg.salvo_spacing_x, 0.0f);

        float newX = 0.0f;
        float newY = -baseAlt;
        float newAngle = kPi;

        if (t_mirvSpawnAboveTarget && hasTargetPos) {
            // Simultaneous top-down reentry directly above each assigned target ship:
            //   - Place each warhead at distance `baseAlt` above its ship's actual Y (at least -baseAlt),
            //     so ships at different altitudes (landed vs airborne) are hit simultaneously.
            //   - Ships separated by >= 220 horizontally dive in parallel and impact at the same instant,
            //     preventing any warhead from lingering above another warhead's nuclear shockwave.
            //   - Only when two warheads share nearly the same X (< 220, e.g., multiple warheads on one ship),
            //     step the follow-up warhead up by >= 1200 units so the first blast dissipates first.
            // Always reserve the last 2 warheads (when total >= 4) as left/right flankers
            // diving straight down from the top-left and top-right edges of the strike scene.
            if (total >= 4 && idx == total - 2) {
                newX = -1250.0f;
                newY = -baseAlt;
            } else if (total >= 4 && idx == total - 1) {
                newX = 1250.0f;
                newY = -baseAlt;
            } else {
                newX = std::clamp(targetX, -1400.0f, 1400.0f);
                newY = std::min(-baseAlt, targetY - baseAlt);
            }

            const float horizClearance = (t_mirvVerticalStagger < 500.0f) ? 120.0f : 220.0f;
            const float vertClearance = (t_mirvVerticalStagger > 0.0f) ? t_mirvVerticalStagger : std::max(stepY, 250.0f);
            int verticalBumps = 0;

            for (int iter = 0; iter < 32; ++iter) {
                bool conflict = false;
                for (const auto& prev : t_mirvSpawnedPos) {
                    if (std::fabs(newX - prev.first) < horizClearance &&
                        std::fabs(newY - prev.second) < vertClearance) {
                        conflict = true;
                        break;
                    }
                }
                if (!conflict) break;
                newY -= vertClearance;
                ++verticalBumps;
            }

            // Subtle alternating horizontal nudge if multiple warheads stack vertically on the same ship.
            if (verticalBumps > 0) {
                const float nudge = (verticalBumps % 2 == 1 ? 40.0f : -40.0f);
                newX = std::clamp(newX + nudge, -1400.0f, 1400.0f);
            }

            t_mirvSpawnedPos.push_back({newX, newY});
            newAngle = kPi; // straight down onto the target ship
        } else {
            // Evenly spread across the top edge of the screen; if we know the assigned target ship's
            // center (targetX, targetY), aim directly at it for a clean diagonal ballistic dive.
            if (total > 1) {
                const float t = static_cast<float>(idx) / static_cast<float>(total - 1);
                const float halfSpan = std::min(900.0f, 300.0f * static_cast<float>(total - 1));
                newX = -halfSpan + t * (2.0f * halfSpan);
                if (fromRight != 0) newX = -newX;
            }
            const float spreadStepY = (t_mirvVerticalStagger > 0.0f && t_mirvVerticalStagger < stepY)
                                          ? t_mirvVerticalStagger
                                          : stepY;
            newY = -(baseAlt + static_cast<float>(idx) * spreadStepY);
            const float dx = hasTargetPos ? (targetX - newX) : (-newX * 0.35f);
            const float dy = hasTargetPos ? (targetY - newY) : ((-150.0f) - newY);
            newAngle = std::atan2(dx, -dy);
            t_mirvSpawnedPos.push_back({newX, newY});
        }

        if (SafeCallBodySetPosition(body, newX, newY)) {
            outX = newX;
            outY = newY;
        } else {
            outX = curX;
            outY = curY;
        }
        SafeCallBodySetAngle(body, newAngle);
        ApplyWarheadBuffs(body, newAngle);
        outAngle = newAngle * (180.0f / kPi);
        return;
    }

    if (total <= 1 || g_cfg.salvo_spacing_x <= 0.f) {
        outX = curX;
        outY = curY;
        float curAngle = 0.f;
        if (SafeRead(reinterpret_cast<uintptr_t>(body) + off::BodyAngle, curAngle)) {
            ApplyWarheadBuffs(body, curAngle);
        }
        return;
    }

    // Side-entry fallback (also used for aircraft interception scene):
    // Push later warheads further behind the entry edge and distribute altitude evenly.
    const float dir = (fromRight != 0) ? 1.0f : -1.0f;
    const float newX = curX + dir * (static_cast<float>(idx) * g_cfg.salvo_spacing_x);
    const float t = static_cast<float>(idx) / static_cast<float>(total - 1);
    const float newY = -960.0f + t * 360.0f;

    if (SafeCallBodySetPosition(body, newX, newY)) {
        outX = newX;
        outY = newY;
    } else {
        outX = curX;
        outY = curY;
    }
    float curAngle = 0.f;
    if (SafeRead(reinterpret_cast<uintptr_t>(body) + off::BodyAngle, curAngle)) {
        ApplyWarheadBuffs(body, curAngle);
    }
}

static bool SafeCallIsShipAlive(void* ship) {
    if (!g_isShipAlive || !ship) return false;
    __try {
        return g_isShipAlive(ship);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SafeCallLinkSetTarget(void* link, void* target) {
    if (!g_linkSetTarget || !link) return false;
    __try {
        g_linkSetTarget(link, target);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void PrepareMirvStrike(const char* sceneName) {
    if (!g_cfg.enabled || g_cfg.warhead_count <= 1) return;

    uintptr_t vecBegin = 0, vecEnd = 0;
    if (!SafeRead(g_gameBase + rva::IncomingMissilesVec, vecBegin) ||
        !SafeRead(g_gameBase + rva::IncomingMissilesVec + 8, vecEnd)) {
        Log("[%s] failed to read incoming missiles vector", sceneName);
        return;
    }
    if (vecBegin == 0 || vecEnd <= vecBegin) return;

    uintptr_t missile = 0;
    if (!SafeRead(vecBegin + off::LinkTarget, missile) || missile == 0) return;

    char oid[96] = {};
    if (!ReadEscadraString(missile + off::MissileOid, oid, sizeof(oid))) {
        Log("[%s] missile %p: could not read m_oid", sceneName, reinterpret_cast<void*>(missile));
        return;
    }

    int32_t oldCount = 0;
    if (!SafeRead(missile + off::MissileCount, oldCount)) return;

    Log("[%s] incoming strategic missile %p: m_oid=\"%s\" count=%d", sceneName,
        reinterpret_cast<void*>(missile), oid, oldCount);

    const MirvVariant* var = FindVariantByCarrier(oid);
    if (oldCount <= 0 || (!var && !IsCarrierOid(oid))) return;

    const int warheadCount = var ? var->warhead_count : g_cfg.warhead_count;
    const std::string& subOid = var ? var->submunition_oid : g_cfg.submunition_oid;
    if (warheadCount <= 1) return;

    const int32_t newCount = std::clamp(oldCount * warheadCount, 1, 32);
    if (SafeWrite<int32_t>(missile + off::MissileCount, newCount)) {
        t_mirvStrikeActive = true;
        t_mirvSwapOid = !subOid.empty();
        t_mirvSubmunitionOid = subOid;
        t_mirvDiveSpeed = (var && var->warhead_dive_speed >= 0.0f) ? var->warhead_dive_speed : g_cfg.warhead_dive_speed;
        t_mirvVerticalStagger = var ? var->vertical_stagger : 1200.0f;
        t_mirvSpawnAboveTarget = var ? var->spawn_above_target : g_cfg.spawn_above_target;
        t_mirvForceBallistic = var ? var->force_ballistic_logic : false;
        t_mirvEntryMode = var ? var->entry_mode : std::string{};
        t_mirvIntervalSec = var ? var->interval_sec : 0.0f;
        t_mirvTotalWarheads = newCount;
        t_mirvSpawnedCount = 0;
        t_mirvTargetIdx = 0;
        t_mirvWarheads.clear();
        t_mirvSpawnedPos.clear();
        ClearTrackedWarheads();
        Log("[MIRV] %s: multiplied \"%s\" count %d -> %d (submunition=\"%s\", mode=\"%s\", speed=%.0f, interval=%.2fs, ballistic=%d)",
            sceneName, oid, oldCount, newCount,
            subOid.empty() ? oid : subOid.c_str(),
            t_mirvEntryMode.empty() ? "default" : t_mirvEntryMode.c_str(),
            t_mirvDiveSpeed, t_mirvIntervalSec, t_mirvForceBallistic ? 1 : 0);
    }
}

static void __fastcall HookInitMissileStrikeScene() {
    t_mirvStrikeActive = false;
    t_mirvSwapOid = false;
    g_mirvStrikeSceneActive.store(false, std::memory_order_relaxed);
    g_mirvStrikeEndMs.store(0, std::memory_order_relaxed);
    ClearManualAimState();
    PrepareMirvStrike("InitMissileStrikeScene");
    g_origInitMissileStrike();
    if (t_mirvStrikeActive) {
        g_mirvStrikeSceneActive.store(true, std::memory_order_relaxed);
        g_mirvStrikeStartMs.store(GetTickCount64(), std::memory_order_relaxed);
        g_mirvStrikeEndMs.store(0, std::memory_order_relaxed);
        if (t_mirvEntryMode == "manual_aim") {
            AcquireSRWLockShared(&g_manualLock);
            const size_t n = g_manualReserveWarheads.size();
            ReleaseSRWLockShared(&g_manualLock);
            if (n > 0) {
                g_manualDiveSpeed.store(t_mirvDiveSpeed > 0.0f ? t_mirvDiveSpeed : 3600.0f, std::memory_order_relaxed);
                g_manualFiredCount.store(0, std::memory_order_relaxed);
                g_manualTotalCount.store(n, std::memory_order_relaxed);
                g_manualLastFireMs.store(0, std::memory_order_relaxed);
                g_manualLmbWasDown.store((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0, std::memory_order_relaxed);
                g_manualAimWorldX.store(0.0f, std::memory_order_relaxed);
                g_manualAimWorldY.store(50.0f, std::memory_order_relaxed);
                g_manualAimActive.store(true, std::memory_order_relaxed);
                Log("[MIRV-MANUAL] Manual vertical aiming active: %zu warhead(s) ready (LMB to launch, speed=%.0f)",
                    n, g_manualDiveSpeed.load(std::memory_order_relaxed));
            }
        }
        Log("[MIRV] InitMissileStrikeScene finished: spawned %d warhead(s), assigned %zu target(s)",
            t_mirvSpawnedCount, t_mirvTargetIdx);
        t_mirvStrikeActive = false;
        t_mirvSwapOid = false;
    }
}

struct StrikeTargetInfo {
    uintptr_t ship = 0;
    float worldX = 0.0f;
    float worldY = 0.0f;
};

static std::vector<StrikeTargetInfo> CollectAliveStrikeTargets() {
    std::vector<StrikeTargetInfo> out;
    auto scanVec = [&](uintptr_t vecRva) {
        uintptr_t begin = 0, end = 0;
        if (!SafeRead(g_gameBase + vecRva, begin) || !SafeRead(g_gameBase + vecRva + 8, end) ||
            begin == 0 || end <= begin) {
            return;
        }
        const size_t rawCount = static_cast<size_t>((end - begin) / off::LinkStride);
        const size_t capped = std::min<size_t>(rawCount, 128);
        for (size_t i = 0; i < capped; ++i) {
            uintptr_t ship = 0;
            if (!SafeRead(begin + i * off::LinkStride + off::LinkTarget, ship) || ship == 0) continue;
            if (!SafeCallIsShipAlive(reinterpret_cast<void*>(ship))) continue;

            float sx = 0.f, sy = 0.f;
            if (!SafeCallGetNodeScreenPos(reinterpret_cast<void*>(ship), sx, sy)) continue;
            float wx = sx, wy = sy;
            if (!SafeCallScreenToWorld(wx, wy)) continue;
            if (!std::isfinite(wx) || !std::isfinite(wy)) continue;

            out.push_back({ship, std::clamp(wx, -3500.0f, 3500.0f), std::clamp(wy, -2500.0f, 250.0f)});
        }
    };

    scanVec(rva::DefendingShipsVec);
    if (out.empty()) {
        scanVec(rva::ActiveStrikeShipsVec);
    }
    std::sort(out.begin(), out.end(),
              [](const StrikeTargetInfo& a, const StrikeTargetInfo& b) { return a.worldX < b.worldX; });
    return out;
}

static bool __fastcall HookUpdateMissileStrikeScene() {
    const bool keepOpen = g_origUpdateMissileStrike();
    if (!g_mirvStrikeSceneActive.load(std::memory_order_relaxed)) {
        return keepOpen;
    }

    const uint64_t now = GetTickCount64();
    const uint64_t startMs = g_mirvStrikeStartMs.load(std::memory_order_relaxed);

    // Manual / Auto vertical laser aiming loop: hold reserve warheads off-screen and release 1 per click or auto-lock.
    if (g_manualAimActive.load(std::memory_order_relaxed)) {
        UpdateManualAimCursor();

        void* launchBody = nullptr;
        size_t remaining = 0;
        const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const bool wasDown = g_manualLmbWasDown.exchange(lmbDown, std::memory_order_relaxed);
        const bool lmbClick = lmbDown && !wasDown;

        // Check click on top-left AUTO button first (consumes click so it never fires a stray warhead).
        bool clickedAutoBtn = false;
        if (lmbClick) {
            const float csx = g_manualCursorScreenX.load(std::memory_order_relaxed);
            const float csy = g_manualCursorScreenY.load(std::memory_order_relaxed);
            if (IsPointInAutoBtn(csx, csy)) {
                clickedAutoBtn = true;
                const bool newAuto = !g_manualAutoMode.load(std::memory_order_relaxed);
                g_manualAutoMode.store(newAuto, std::memory_order_relaxed);
                g_autoCurrentTargetShip = 0;
                g_autoHasTarget = false;
                g_autoLockSinceMs = 0;
                g_autoWaitUntilMs = now + 80ULL;
                g_autoLastTickMs = now;
                g_autoRngState = static_cast<uint32_t>(now ^ 0x9E3779B9ULL);
                Log("[MIRV-AUTO] Auto-targeting %s", newAuto ? "ENABLED" : "DISABLED");
            }
        }

        bool wantFire = false;
        if (g_manualAutoMode.load(std::memory_order_relaxed)) {
            const float dtSec = (g_autoLastTickMs > 0)
                                    ? std::clamp(static_cast<float>(now - g_autoLastTickMs) * 0.001f, 0.0f, 0.05f)
                                    : 0.016f;
            g_autoLastTickMs = now;

            AcquireSRWLockShared(&g_manualLock);
            const size_t avail = g_manualReserveWarheads.size();
            ReleaseSRWLockShared(&g_manualLock);

            if (avail > 0 && now >= g_autoWaitUntilMs) {
                if (!g_autoHasTarget) {
                    const auto targets = CollectAliveStrikeTargets();
                    if (!targets.empty()) {
                        const StrikeTargetInfo& chosen = targets[g_autoNextShipIdx % targets.size()];
                        ++g_autoNextShipIdx;
                        g_autoCurrentTargetShip = chosen.ship;
                        g_autoTargetX = chosen.worldX;
                        g_autoTargetY = chosen.worldY;
                        g_autoHasTarget = true;
                        g_autoLockSinceMs = 0;
                    } else {
                        // All enemy ships destroyed: pick random X in [-1400, +1400] for remaining warheads.
                        const float u = static_cast<float>(AutoNextRand() & 0xFFFFu) / 65535.0f;
                        g_autoCurrentTargetShip = 0;
                        g_autoTargetX = -1400.0f + u * 2800.0f;
                        g_autoTargetY = 50.0f;
                        g_autoHasTarget = true;
                        g_autoLockSinceMs = 0;
                    }
                } else if (g_autoCurrentTargetShip != 0) {
                    // Refresh live position of locked ship (or immediately re-target if it just died).
                    if (!SafeCallIsShipAlive(reinterpret_cast<void*>(g_autoCurrentTargetShip))) {
                        g_autoHasTarget = false;
                        g_autoCurrentTargetShip = 0;
                        g_autoLockSinceMs = 0;
                    } else {
                        float sx = 0.f, sy = 0.f;
                        if (SafeCallGetNodeScreenPos(reinterpret_cast<void*>(g_autoCurrentTargetShip), sx, sy)) {
                            float wx = sx, wy = sy;
                            if (SafeCallScreenToWorld(wx, wy) && std::isfinite(wx) && std::isfinite(wy)) {
                                g_autoTargetX = std::clamp(wx, -3500.0f, 3500.0f);
                                g_autoTargetY = std::clamp(wy, -2500.0f, 250.0f);
                            }
                        }
                    }
                }

                if (g_autoHasTarget) {
                    float curX = g_manualAimWorldX.load(std::memory_order_relaxed);
                    float curY = g_manualAimWorldY.load(std::memory_order_relaxed);
                    const float maxStepX = 3200.0f * dtSec;
                    const float maxStepY = 2400.0f * dtSec;
                    const float dx = g_autoTargetX - curX;
                    const float dy = g_autoTargetY - curY;

                    if (std::fabs(dx) <= maxStepX) curX = g_autoTargetX;
                    else curX += (dx > 0.0f ? maxStepX : -maxStepX);

                    if (std::fabs(dy) <= maxStepY) curY = g_autoTargetY;
                    else curY += (dy > 0.0f ? maxStepY : -maxStepY);

                    g_manualAimWorldX.store(curX, std::memory_order_relaxed);
                    g_manualAimWorldY.store(curY, std::memory_order_relaxed);

                    if (std::fabs(g_autoTargetX - curX) <= 8.0f) {
                        if (g_autoLockSinceMs == 0) {
                            g_autoLockSinceMs = now;
                        } else if (now - g_autoLockSinceMs >= 90ULL) {
                            wantFire = true;
                            g_autoHasTarget = false;
                            g_autoCurrentTargetShip = 0;
                            g_autoLockSinceMs = 0;
                            // Wait ~480ms so the diving warhead impacts and IsShipAlive updates before next pick.
                            g_autoWaitUntilMs = now + 480ULL;
                        }
                    }
                }
            }
        } else if (!clickedAutoBtn) {
            wantFire = lmbClick && (now - g_manualLastFireMs.load(std::memory_order_relaxed) >= 120ULL);
        }

        AcquireSRWLockExclusive(&g_manualLock);
        if (wantFire && !g_manualReserveWarheads.empty()) {
            launchBody = g_manualReserveWarheads.back();
            g_manualReserveWarheads.pop_back();
            g_manualLastFireMs.store(now, std::memory_order_relaxed);
        }
        // Keep all remaining reserve warheads frozen off-screen so gravity / fuel never affects them.
        for (size_t i = 0; i < g_manualReserveWarheads.size(); ++i) {
            void* wb = g_manualReserveWarheads[i];
            if (!wb) continue;
            SafeWrite<int32_t>(reinterpret_cast<uintptr_t>(wb) + off::BodyLogic, 0);
            SafeCallBodySetPosition(wb, 0.0f, -9000.0f - static_cast<float>(i) * 120.0f);
            SafeCallBodySetVelocity(wb, 0.0f, 0.0f);
        }
        remaining = g_manualReserveWarheads.size();
        ReleaseSRWLockExclusive(&g_manualLock);

        if (launchBody) {
            constexpr float kPi = 3.14159265358979323846f;
            const float aimX = g_manualAimWorldX.load(std::memory_order_relaxed);
            const float speed = g_manualDiveSpeed.load(std::memory_order_relaxed);
            const size_t shotNo = g_manualFiredCount.fetch_add(1, std::memory_order_relaxed) + 1;

            // Compute exact world Y at 2x the top-edge altitude of the current camera view.
            int32_t gameW = 1920;
            SafeRead(g_gameBase + rva::ScreenWidthGlobal, gameW);
            float topX = static_cast<float>(gameW) * 0.5f;
            float topY = -40.0f;
            float spawnY = -4400.0f;
            if (SafeCallScreenToWorld(topX, topY)) {
                spawnY = std::min(topY, -1400.0f) * 2.0f;
            }

            const uintptr_t lb = reinterpret_cast<uintptr_t>(launchBody);
            SafeWrite<int32_t>(lb + off::BodyLogic, 0);
            // Arm the conventional warhead explicitly since logic=0 skips tick-0 missile arming.
            SafeWrite<float>(lb + off::BodyExplosive, 1900.0f);
            SafeWrite<float>(lb + off::BodyAp, 180.0f);
            SafeWrite<int32_t>(lb + off::BodyBlastType, 1);
            if (g_cfg.warhead_health > 0.0f) {
                SafeWrite<float>(lb + off::BodyHealthMax, g_cfg.warhead_health);
                SafeWrite<float>(lb + off::BodyHealth, g_cfg.warhead_health);
            }
            EnableBodyBulletCcd(launchBody);
            SafeCallBodySetPosition(launchBody, aimX, spawnY);
            SafeCallBodySetAngle(launchBody, kPi);
            SafeCallBodySetVelocity(launchBody, 0.0f, speed);

            AcquireSRWLockExclusive(&g_manualLock);
            g_manualActiveWarheads.push_back({launchBody, shotNo, aimX, speed, now, now, now, spawnY});
            ReleaseSRWLockExclusive(&g_manualLock);

            TrackWarhead(launchBody, shotNo, aimX, spawnY, 0, aimX, 50.0f);

            Log("[MIRV-MANUAL] FIRED warhead #%zu (%p) straight down at pos=(%.0f, %.0f) speed=%.0f (%zu remaining)",
                shotNo, launchBody, aimX, spawnY, speed, remaining);
        }
    }

    // Break Box2D's 2000 u/s (100 m/s) translation cap above the ship zone (y < -150)
    // for ALL hypersonic MIRV warheads (both Nuclear and Manual CONV), then hand off
    // to Box2D Bullet CCD at 2000 u/s right before ship contact (zero tunneling!).
    {
        AcquireSRWLockExclusive(&g_manualLock);
        for (auto it = g_manualActiveWarheads.begin(); it != g_manualActiveWarheads.end();) {
            void* wb = it->body;
            if (!wb || !IsTrackedWarhead(wb)) {
                it = g_manualActiveWarheads.erase(it);
                continue;
            }
            const uintptr_t b = reinterpret_cast<uintptr_t>(wb);
            float curY = 0.0f;
            SafeRead(b + off::BodyPosY, curY);

            const float stepDtSec = std::clamp(static_cast<float>(now - it->lastTickMs) * 0.001f, 0.0f, 0.05f);
            it->lastTickMs = now;
            if (it->diveSpeed > 2000.0f && curY < -150.0f && stepDtSec > 0.0f) {
                const float extraDy = (it->diveSpeed - 2000.0f) * stepDtSec;
                const float nextY = std::min(curY + extraDy, -150.0f);
                if (SafeCallBodySetPosition(wb, it->aimX, nextY)) {
                    curY = nextY;
                }
            }
            SafeCallBodySetVelocity(wb, 0.0f, it->diveSpeed);
            ++it;
        }
        ReleaseSRWLockExclusive(&g_manualLock);
    }

    if (g_manualAimActive.load(std::memory_order_relaxed)) {
        AcquireSRWLockShared(&g_manualLock);
        const size_t rem = g_manualReserveWarheads.size();
        ReleaseSRWLockShared(&g_manualLock);
        if (rem > 0 && (now - startMs < 90000ULL)) {
            g_mirvStrikeEndMs.store(0, std::memory_order_relaxed);
            return true;
        }
    }

    if (keepOpen) {
        g_mirvStrikeEndMs.store(0, std::memory_order_relaxed);
        return true;
    }

    // Hard safety cap (12s for auto, 95s for manual) so the scene can never hang if a missile gets stuck.
    const uint64_t hardCapMs = g_manualAimActive.load(std::memory_order_relaxed) ? 95000ULL : 12000ULL;
    if (now - startMs >= hardCapMs) {
        ClearManualAimState();
        g_mirvStrikeSceneActive.store(false, std::memory_order_relaxed);
        return false;
    }

    // Keep the scene open while any MIRV warheads are still actively diving in ActiveStrikeMissilesVec
    // (even if earlier warheads already wiped out all defending ships).
    uintptr_t mBegin = 0, mEnd = 0;
    if (SafeRead(g_gameBase + rva::ActiveStrikeMissilesVec, mBegin) &&
        SafeRead(g_gameBase + rva::ActiveStrikeMissilesVec + 8, mEnd) &&
        mBegin != 0 && mEnd > mBegin) {
        g_mirvStrikeEndMs.store(0, std::memory_order_relaxed);
        return true;
    }

    // Once all warheads have detonated, hold the scene open for strike_scene_extra_sec seconds.
    const uint64_t extraMs = static_cast<uint64_t>(std::clamp(g_cfg.strike_scene_extra_sec, 0.0f, 10.0f) * 1000.0f);
    if (extraMs == 0) {
        ClearManualAimState();
        g_mirvStrikeSceneActive.store(false, std::memory_order_relaxed);
        return false;
    }

    uint64_t endMs = g_mirvStrikeEndMs.load(std::memory_order_relaxed);
    if (endMs == 0) {
        g_mirvStrikeEndMs.store(now, std::memory_order_relaxed);
        return true;
    }
    if (now - endMs < extraMs) {
        return true;
    }

    ClearManualAimState();
    g_mirvStrikeSceneActive.store(false, std::memory_order_relaxed);
    return false;
}

static void __fastcall HookInitCraftsVsMissileScene() {
    t_mirvStrikeActive = false;
    t_mirvSwapOid = false;
    t_mirvWarheads.clear();
    PrepareMirvStrike("InitCraftsVsMissileScene");
    g_origInitCraftsVsMissile();
    if (t_mirvStrikeActive) {
        if (t_mirvWarheads.size() > 1 && g_cfg.salvo_spacing_x > 0.f) {
            for (size_t i = 0; i < t_mirvWarheads.size(); ++i) {
                float nx = 0.f, ny = 0.f, ang = 0.f;
                StaggerWarheadPosition(t_mirvWarheads[i], i, t_mirvWarheads.size(), false, false, 0.f, 0.f, nx, ny, ang);
                Log("[MIRV]   crafts-intercept warhead #%zu (%p) -> pos=(%.0f, %.0f)",
                    i + 1, t_mirvWarheads[i], nx, ny);
            }
        }
        Log("[MIRV] InitCraftsVsMissileScene finished: spawned %d warhead(s)", t_mirvSpawnedCount);
        t_mirvStrikeActive = false;
        t_mirvSwapOid = false;
        t_mirvWarheads.clear();
    }
}

static void* __fastcall HookDefinePartEx(void* editorParts, const char* oid, void* parent, int flag) {
    if (t_mirvStrikeActive && oid && IsCarrierOid(oid)) {
        ++t_mirvSpawnedCount;
        const char* spawnOid = (t_mirvSwapOid && !t_mirvSubmunitionOid.empty())
                                   ? t_mirvSubmunitionOid.c_str()
                                   : oid;
        void* body = g_origDefinePartEx(editorParts, spawnOid, parent, flag);
        if (body) t_mirvWarheads.push_back(body);
        return body;
    }
    return g_origDefinePartEx(editorParts, oid, parent, flag);
}

static void __fastcall HookAssignMissileTarget(void* body, void* strategicMissile) {
    g_origAssignMissileTarget(body, strategicMissile);
    if (!t_mirvStrikeActive || !body) return;

    if (t_mirvEntryMode == "manual_aim") {
        // Hold this warhead off-screen in reserve until the player clicks LMB in the strike scene.
        const size_t warheadNo = t_mirvTargetIdx++;
        constexpr float kPi = 3.14159265358979323846f;
        SafeWrite<int32_t>(reinterpret_cast<uintptr_t>(body) + off::BodyLogic, 0);
        void* targetLink = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(body) + off::BodyTargetLink);
        SafeCallLinkSetTarget(targetLink, nullptr);
        SafeCallBodySetPosition(body, 0.0f, -9000.0f - static_cast<float>(warheadNo) * 120.0f);
        SafeCallBodySetAngle(body, kPi);
        SafeCallBodySetVelocity(body, 0.0f, 0.0f);
        if (g_cfg.warhead_health > 0.0f) {
            SafeWrite<float>(reinterpret_cast<uintptr_t>(body) + off::BodyHealthMax, g_cfg.warhead_health);
            SafeWrite<float>(reinterpret_cast<uintptr_t>(body) + off::BodyHealth, g_cfg.warhead_health);
        }
        AcquireSRWLockExclusive(&g_manualLock);
        g_manualReserveWarheads.push_back(body);
        ReleaseSRWLockExclusive(&g_manualLock);
        return;
    }

    if (t_mirvForceBallistic) {
        // Switch _CONV warheads from cruise logic=1 (which pulls up into horizontal flight)
        // to ballistic dive logic=10 while preserving their conventional blastType=1/explosive/AP.
        SafeWrite<int32_t>(reinterpret_cast<uintptr_t>(body) + off::BodyLogic, 10);
    }

    const size_t warheadNo = t_mirvTargetIdx++;
    const size_t total = static_cast<size_t>(std::max(t_mirvTotalWarheads, 1));

    uintptr_t chosenShip = 0;
    size_t pickIdx = 0;
    size_t shipCount = 0;
    float chosenScore = 0.f;
    bool linkOk = true;

    if (g_cfg.independent_targeting) {
        uintptr_t shipsBegin = 0, shipsEnd = 0;
        if (SafeRead(g_gameBase + rva::DefendingShipsVec, shipsBegin) &&
            SafeRead(g_gameBase + rva::DefendingShipsVec + 8, shipsEnd) &&
            shipsBegin != 0 && shipsEnd > shipsBegin) {
            struct ShipEntry {
                uintptr_t ptr;
                float score;
            };
            std::vector<ShipEntry> ships;
            const size_t rawCount = static_cast<size_t>((shipsEnd - shipsBegin) / off::LinkStride);
            const size_t capped = std::min<size_t>(rawCount, 128);
            ships.reserve(capped);

            for (size_t i = 0; i < capped; ++i) {
                uintptr_t ship = 0;
                if (!SafeRead(shipsBegin + i * off::LinkStride + off::LinkTarget, ship) || ship == 0) continue;
                if (!SafeCallIsShipAlive(reinterpret_cast<void*>(ship))) continue;

                uint8_t noVal = 0;
                float val = 0.f;
                SafeRead(ship + off::CreatureNoValueFlag, noVal);
                if (noVal == 0) SafeRead(ship + off::CreatureCombatValue, val);
                ships.push_back({ship, val});
            }

            if (!ships.empty()) {
                // Prioritize highest combat value ships first (same priority as vanilla), then distribute round-robin.
                std::stable_sort(ships.begin(), ships.end(),
                                 [](const ShipEntry& a, const ShipEntry& b) { return a.score > b.score; });

                shipCount = ships.size();
                pickIdx = warheadNo % ships.size();
                chosenShip = ships[pickIdx].ptr;
                chosenScore = ships[pickIdx].score;

                void* targetLink = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(body) + off::BodyTargetLink);
                linkOk = SafeCallLinkSetTarget(targetLink, reinterpret_cast<void*>(chosenShip));
            }
        }
    } else {
        // Read vanilla-assigned target ship from Body::projectile_link_1 (+0x490)
        SafeRead(reinterpret_cast<uintptr_t>(body) + off::BodyTargetLink + off::LinkTarget, chosenShip);
    }

    float targetX = 0.f, targetY = 0.f;
    const bool hasTargetPos = ReadCreatureCenterXY(chosenShip, targetX, targetY);

    float posX = 0.f, posY = 0.f, angDeg = 0.f;
    StaggerWarheadPosition(body, warheadNo, total, true, hasTargetPos, targetX, targetY, posX, posY, angDeg);
    TrackWarhead(body, warheadNo + 1, posX, posY, chosenShip, targetX, targetY);
    if (g_cfg.top_down_attack && t_mirvSpawnAboveTarget && t_mirvDiveSpeed > 2000.0f) {
        EnableBodyBulletCcd(body);
        const uint64_t nowMs = GetTickCount64();
        AcquireSRWLockExclusive(&g_manualLock);
        g_manualActiveWarheads.push_back({body, warheadNo + 1, posX, t_mirvDiveSpeed, nowMs, nowMs, nowMs, posY});
        ReleaseSRWLockExclusive(&g_manualLock);
    }

    if (chosenShip != 0) {
        char shipName[64] = {};
        if (!ReadEscadraString(chosenShip + off::NodeName, shipName, sizeof(shipName)))
            std::strcpy(shipName, "<unnamed>");

        if (g_cfg.independent_targeting && shipCount > 0) {
            Log("[MIRV]   warhead #%zu (%p) pos=(%.0f, %.0f) ang=%.1fdeg -> target ship [%zu/%zu] \"%s\" (%p, ship=(%.0f, %.0f), value=%.1f) link=%s",
                warheadNo + 1, body, posX, posY, angDeg, pickIdx + 1, shipCount, shipName,
                reinterpret_cast<void*>(chosenShip), targetX, targetY, chosenScore, linkOk ? "ok" : "FAILED");
        } else {
            Log("[MIRV]   warhead #%zu (%p) pos=(%.0f, %.0f) ang=%.1fdeg -> vanilla target \"%s\" (%p, ship=(%.0f, %.0f))",
                warheadNo + 1, body, posX, posY, angDeg, shipName,
                reinterpret_cast<void*>(chosenShip), targetX, targetY);
        }
    } else {
        Log("[MIRV]   warhead #%zu (%p) pos=(%.0f, %.0f) ang=%.1fdeg (no target ship found)",
            warheadNo + 1, body, posX, posY, angDeg);
    }
}

static void __fastcall HookBodySetHealth(void* body, float hp) {
    if (body && g_cfg.warhead_health > 0.f) {
        const uintptr_t retAddr = reinterpret_cast<uintptr_t>(_ReturnAddress());
        const uintptr_t callerRva = (retAddr >= g_gameBase) ? (retAddr - g_gameBase) : retAddr;
        // Vanilla case 10 tick-0 init hardcodes Body::SetHealth(body, 10.0f) at 0x38407.
        // Preserve our configured warhead_health instead of letting vanilla nerf it back to 10.
        if (callerRva == rva::Logic10InitHealthRet && IsTrackedWarhead(body)) {
            hp = g_cfg.warhead_health;
        }
    }
    g_origBodySetHealth(body, hp);
}

static void __fastcall HookBodyOnDestroy(void* body) {
    TrackedWarhead tw{};
    if (body && PeekTrackedWarhead(body, tw, false)) {
        const uintptr_t b = reinterpret_cast<uintptr_t>(body);
        float x = 0.f, y = 0.f, vx = 0.f, vy = 0.f, hp = 0.f, hpMax = 0.f;
        int32_t logic = 0;
        SafeRead(b + off::BodyPosX, x);
        SafeRead(b + off::BodyPosY, y);
        SafeRead(b + off::BodyVelX, vx);
        SafeRead(b + off::BodyVelY, vy);
        SafeRead(b + off::BodyHealth, hp);
        SafeRead(b + off::BodyHealthMax, hpMax);
        SafeRead(b + off::BodyLogic, logic);

        // Compute live 2D distance to the assigned target ship.
        float tx = tw.targetX, ty = tw.targetY;
        if (tw.targetShip != 0 && SafeCallIsShipAlive(reinterpret_cast<void*>(tw.targetShip))) {
            float lx = 0.f, ly = 0.f;
            if (ReadCreatureCenterXY(tw.targetShip, lx, ly)) {
                tx = lx;
                ty = ly;
            }
        }

        const uint64_t dtMs = GetTickCount64() - tw.spawnTickMs;
        const uintptr_t retAddr = reinterpret_cast<uintptr_t>(_ReturnAddress());
        const uintptr_t callerRva = (retAddr >= g_gameBase) ? (retAddr - g_gameBase) : retAddr;
        const float dx = x - tx;
        const float dy = y - ty;
        const float dist = std::sqrt(dx * dx + dy * dy);

        float explosive = 0.f;
        int32_t blastType = 0;
        SafeRead(b + off::BodyExplosive, explosive);
        SafeRead(b + off::BodyBlastType, blastType);

        // Suppress vanilla X-only airburst (0x3816A):
        //   - Nuclear (blastType == 4): suppress when dist2D > 300 units.
        //   - Conventional (blastType != 4): suppress completely so warheads detonate on direct hull impact.
        if (callerRva == rva::Logic10AirburstRet && (blastType != 4 || dist > 300.0f)) {
            if (!tw.loggedSuppress) {
                PeekTrackedWarhead(body, tw, true);
                Log("[MIRV-GUARD] suppressed premature X-only airburst for warhead #%zu (%p) at pos=(%.0f, %.0f) dist2D=%.0f (dt=%llums)",
                    tw.index, body, x, y, dist, static_cast<unsigned long long>(dtMs));
            }
            return;
        }

        PopTrackedWarhead(body, tw);
        const float avgVy = (dtMs > 0) ? ((y - tw.spawnY) / (static_cast<float>(dtMs) * 0.001f)) : 0.0f;
        Log("[MIRV-DETONATE] warhead #%zu (%p) dt=%llums pos=(%.0f, %.0f) vel=(%.0f, %.0f) avgVy=%.0f u/s hp=%.1f/%.1f logic=%d blastType=%d exp=%.2e distToTarget=%.0f callerRVA=0x%llX",
            tw.index, body, static_cast<unsigned long long>(dtMs), x, y, vx, vy, avgVy, hp, hpMax, logic,
            blastType, explosive, dist, static_cast<unsigned long long>(callerRva));
    }
    g_origBodyOnDestroy(body);
}

static void __fastcall HookCreateStrategicExplosion(void* missile, float dt, uint32_t param3) {
    if (missile && g_cfg.enabled) {
        const uintptr_t m = reinterpret_cast<uintptr_t>(missile);
        int32_t count = 0;
        float oldExplosive = 0.0f;
        char oid[96] = {};
        if (SafeRead(m + off::MissileCount, count) && count != 0 &&
            SafeRead(m + off::MissileExplosive, oldExplosive) && oldExplosive > 100000.0f &&
            ReadEscadraString(m + off::MissileOid, oid, sizeof(oid))) {
            const MirvVariant* var = FindVariantByCarrier(oid);
            const float blastKm = var ? var->strategic_blast_radius_km
                                      : (IsCarrierOid(oid) ? g_cfg.strategic_blast_radius_km : 0.0f);
            if (blastKm > 0.0f) {
                // Verified in Explosion::Update (RVA 0x116040):
                //   1 map unit = 0.7 km (700m), intensity(R) = (E / 700) / R^3 > 0.1
                //   => E = 70.0 * (radius_km / 0.7)^3 (clamped > 100,000 so isNuclear stays true).
                const float radiusUnits = blastKm / 0.7f;
                const float newExplosive = std::max(100001.0f, 70.0f * radiusUnits * radiusUnits * radiusUnits);
                if (SafeWrite<float>(m + off::MissileExplosive, newExplosive)) {
                    g_mirvStrategicExplosive.store(newExplosive, std::memory_order_relaxed);
                    Log("[MIRV-EMP] strategic \"%s\" (%p): radius=%.1fkm explosive %.3e -> %.3e",
                        oid, missile, blastKm, oldExplosive, newExplosive);
                }
            }
        }
    }
    g_origCreateStrategicExplosion(missile, dt, param3);
}

static void __fastcall HookExplosionRender(void* exp) {
    float savedIntensity = 0.0f;
    bool boosted = false;
    if (exp && g_cfg.enabled && g_cfg.strategic_blast_radius_km > 0.0f) {
        const uintptr_t e = reinterpret_cast<uintptr_t>(exp);
        float intensity = 0.0f, radius = 0.0f, explosive = 0.0f;
        uint8_t isNuclear = 0;
        if (SafeRead(e + off::ExpIsNuclear, isNuclear) && isNuclear != 0 &&
            SafeRead(e + off::ExpIntensity, intensity) && intensity > 0.1f &&
            SafeRead(e + off::ExpRadius, radius) &&
            SafeRead(e + off::ExpExplosive, explosive) && explosive > 100000.0f) {
            const float rMax = std::cbrt(explosive / 70.0f);
            if (rMax > 0.0f && radius < rMax) {
                const float progress = std::clamp(radius / rMax, 0.0f, 1.0f);
                // Vanilla render computes alpha = clamp(intensity / 100, 0, 1), which vanishes at ~200km
                // because intensity falls off as 1/R^3. Temporarily boost render intensity linearly
                // so the red ring stays clearly visible all the way out to rMax, then restore immediately.
                const float visIntensity = (1.0f - progress * 0.85f) * 100.0f;
                if (visIntensity > intensity) {
                    savedIntensity = intensity;
                    if (SafeWrite<float>(e + off::ExpIntensity, visIntensity)) {
                        boosted = true;
                    }
                }
            }
        }
    }
    g_origExplosionRender(exp);
    if (boosted) {
        SafeWrite<float>(reinterpret_cast<uintptr_t>(exp) + off::ExpIntensity, savedIntensity);
    }
}

static void __fastcall HookApplyNukeFleet(void* fleet, float explosive, float dist, float angle, uint8_t singleShip) {
    size_t shipsBefore = 0;
    char fleetName[64] = {};
    if (fleet) {
        const uintptr_t f = reinterpret_cast<uintptr_t>(fleet);
        SafeRead(f + off::FleetShipCount, shipsBefore);
        if (!ReadEscadraString(f + off::NodeName, fleetName, sizeof(fleetName)))
            strcpy_s(fleetName, sizeof(fleetName), "<unnamed>");
    }

    g_origApplyNukeFleet(fleet, explosive, dist, angle, singleShip);

    if (fleet && shipsBefore > 0) {
        size_t shipsAfter = 0;
        SafeRead(reinterpret_cast<uintptr_t>(fleet) + off::FleetShipCount, shipsAfter);
        const size_t destroyed = (shipsBefore > shipsAfter) ? (shipsBefore - shipsAfter) : 0;
        Log("[MIRV-BDA] Strategic nuke hit fleet \"%s\" (%p) at dist=%.1fkm (exp=%.2e): %zu -> %zu ship(s) (%zu DESTROYED, %zu SURVIVED)",
            fleetName, fleet, dist * 0.7f, explosive, shipsBefore, shipsAfter, destroyed, shipsAfter);
    }
}

static void DrawStrikeTargetBoxes() {
    auto drawFromVec = [](uintptr_t vecRva) -> size_t {
        uintptr_t begin = 0, end = 0;
        if (!SafeRead(g_gameBase + vecRva, begin) || !SafeRead(g_gameBase + vecRva + 8, end) ||
            begin == 0 || end <= begin) {
            return 0;
        }
        const size_t rawCount = static_cast<size_t>((end - begin) / off::LinkStride);
        const size_t capped = std::min<size_t>(rawCount, 128);
        size_t drawn = 0;
        constexpr uint32_t kBoxColor = 0xEEFFF070; // Tactical pale yellow matching HighFleet target reticle
        constexpr float kThickness = 2.0f;
        constexpr float kHalfPx = 26.0f;           // Crisp 52x52 px screen-space square

        for (size_t i = 0; i < capped; ++i) {
            uintptr_t ship = 0;
            if (!SafeRead(begin + i * off::LinkStride + off::LinkTarget, ship) || ship == 0) continue;
            if (!SafeCallIsShipAlive(reinterpret_cast<void*>(ship))) continue;

            float sx = 0.f, sy = 0.f;
            if (!SafeCallGetNodeScreenPos(reinterpret_cast<void*>(ship), sx, sy)) continue;
            if (sx < -100.f || sx > 4000.f || sy < -100.f || sy > 2500.f) continue;

            const float x0 = sx - kHalfPx;
            const float x1 = sx + kHalfPx;
            const float y0 = sy - kHalfPx;
            const float y1 = sy + kHalfPx;

            SafeCallDrawLineScreen(x0, y0, x1, y0, kThickness, kBoxColor);
            SafeCallDrawLineScreen(x0, y1, x1, y1, kThickness, kBoxColor);
            SafeCallDrawLineScreen(x0, y0, x0, y1, kThickness, kBoxColor);
            SafeCallDrawLineScreen(x1, y0, x1, y1, kThickness, kBoxColor);
            ++drawn;
        }
        return drawn;
    };

    if (drawFromVec(rva::DefendingShipsVec) == 0) {
        drawFromVec(rva::ActiveStrikeShipsVec);
    }
}

static std::atomic<bool> g_manualRenderLogged{false};

static void __fastcall HookHudRender(void* hud) {
    g_origHudRender(hud);

    if (g_mirvStrikeSceneActive.load(std::memory_order_relaxed)) {
        DrawStrikeTargetBoxes();
    }

    const bool manualOn = g_manualAimActive.load(std::memory_order_relaxed);
    if (!manualOn) {
        g_manualRenderLogged.store(false, std::memory_order_relaxed);
        return;
    }

    UpdateManualAimCursor();
    size_t remaining = 0;
    AcquireSRWLockShared(&g_manualLock);
    remaining = g_manualReserveWarheads.size();
    ReleaseSRWLockShared(&g_manualLock);

    bool worldOk = true;
    const bool autoOn = g_manualAutoMode.load(std::memory_order_relaxed);
    if (remaining > 0) {
        const float ax = g_manualAimWorldX.load(std::memory_order_relaxed);
        const float ay = g_manualAimWorldY.load(std::memory_order_relaxed);

        // Ultra-thin hairline vertical aiming laser from top edge of screen to ground
        const uint32_t glowCol = autoOn ? 0x3855FF88 : 0x2699DDFF;
        const uint32_t coreCol = autoOn ? 0xEEAAFFCC : 0xEEFFFFFF;
        worldOk = SafeCallDrawLineWorld(ax, -4500.0f, ax, 250.0f, 1.8f, glowCol) && worldOk;
        worldOk = SafeCallDrawLineWorld(ax, -4500.0f, ax, 250.0f, 0.6f, coreCol) && worldOk;

        // Crosshair reticle at target/cursor elevation along the vertical laser
        SafeCallDrawLineWorld(ax - 24.0f, ay, ax + 24.0f, ay, 1.0f, coreCol);
        SafeCallDrawLineWorld(ax - 10.0f, ay - 10.0f, ax + 10.0f, ay - 10.0f, 1.0f, coreCol);
        SafeCallDrawLineWorld(ax - 10.0f, ay + 10.0f, ax + 10.0f, ay + 10.0f, 1.0f, coreCol);
        SafeCallDrawLineWorld(ax - 10.0f, ay - 10.0f, ax - 10.0f, ay + 10.0f, 1.0f, coreCol);
        SafeCallDrawLineWorld(ax + 10.0f, ay - 10.0f, ax + 10.0f, ay + 10.0f, 1.0f, coreCol);
    }

    // Top-left HUD panel: "Warheads: X" rendered inside active HUD::Render pass with native game font
    const float bx = 24.0f;
    const float by = 24.0f;
    const float bw = 220.0f;
    const float bh = 42.0f;
    const uint32_t borderCol = (remaining > 0) ? 0xCCFFCC55 : 0x88888888;
    const uint32_t textCol = (remaining > 0) ? 0xFFFFE066 : 0xFF999999;

    const bool boxOk = SafeCallDrawLineScreen(bx, by + bh * 0.5f, bx + bw, by + bh * 0.5f, bh, 0xB8101418);
    SafeCallDrawLineScreen(bx, by, bx + bw, by, 1.5f, borderCol);
    SafeCallDrawLineScreen(bx, by + bh, bx + bw, by + bh, 1.5f, borderCol);
    SafeCallDrawLineScreen(bx, by, bx, by + bh, 1.5f, borderCol);
    SafeCallDrawLineScreen(bx + bw, by, bx + bw, by + bh, 1.5f, borderCol);

    char hudBuf[64];
    std::snprintf(hudBuf, sizeof(hudBuf), "Warheads: %zu", remaining);
    void* fontPtr = nullptr;
    const char* fontName = SafeDrawHudText(bx + 14.0f, by + 10.0f, 0, 1.0f, textCol, hudBuf, fontPtr);

    // Clickable "AUTO" toggle button directly below the Warheads counter
    const float csx = g_manualCursorScreenX.load(std::memory_order_relaxed);
    const float csy = g_manualCursorScreenY.load(std::memory_order_relaxed);
    const bool hovered = IsPointInAutoBtn(csx, csy);
    const uint32_t btnFill = autoOn ? 0xCC102A18 : (hovered ? 0xCC222C34 : 0xB8101418);
    const uint32_t btnBorder = autoOn ? 0xEE55FF88 : (hovered ? 0xFFFFFFFF : 0xCCFFCC55);
    const uint32_t btnText = autoOn ? 0xFF66FF99 : (hovered ? 0xFFFFFFFF : 0xFFFFE066);

    SafeCallDrawLineScreen(kAutoBtnX, kAutoBtnY + kAutoBtnH * 0.5f, kAutoBtnX + kAutoBtnW, kAutoBtnY + kAutoBtnH * 0.5f, kAutoBtnH, btnFill);
    SafeCallDrawLineScreen(kAutoBtnX, kAutoBtnY, kAutoBtnX + kAutoBtnW, kAutoBtnY, 1.5f, btnBorder);
    SafeCallDrawLineScreen(kAutoBtnX, kAutoBtnY + kAutoBtnH, kAutoBtnX + kAutoBtnW, kAutoBtnY + kAutoBtnH, 1.5f, btnBorder);
    SafeCallDrawLineScreen(kAutoBtnX, kAutoBtnY, kAutoBtnX, kAutoBtnY + kAutoBtnH, 1.5f, btnBorder);
    SafeCallDrawLineScreen(kAutoBtnX + kAutoBtnW, kAutoBtnY, kAutoBtnX + kAutoBtnW, kAutoBtnY + kAutoBtnH, 1.5f, btnBorder);

    void* btnFontPtr = nullptr;
    SafeDrawHudText(kAutoBtnX + 14.0f, kAutoBtnY + 6.0f, 0, 0.95f, btnText, autoOn ? "AUTO: ON" : "AUTO", btnFontPtr);

    bool expected = false;
    if (g_manualRenderLogged.compare_exchange_strong(expected, true, std::memory_order_relaxed)) {
        Log("[MIRV-HUD] first manual_aim HUD::Render frame: remaining=%zu font=\"%s\" (%p) worldOk=%d boxOk=%d",
            remaining, fontName ? fontName : "<none>", fontPtr, worldOk ? 1 : 0, boxOk ? 1 : 0);
    }
}

static float __fastcall HookCalcEmpStrength(float explosive, float dist, float maxCap) {
    const float orig = g_origCalcEmpStrength(explosive, dist, maxCap);
    const uintptr_t retAddr = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const uintptr_t callerRva = (retAddr >= g_gameBase) ? (retAddr - g_gameBase) : retAddr;

    // CalcEmpStrength (0x2123E0) has only two callers in HighFleet:
    //   1. Explosion::Update (call @ 0x1162CC, ret @ 0x1162D1): fleet EMP blackout duration (maxCap = 999.0f)
    //   2. ApplyNuclearDamageToShip (call @ 0xE6B75): physical nuclear blast damage (maxCap = 999.0f for AI, 50.0f for player)
    // Filter strictly by callerRva == ExplosionUpdateEmpRet so physical blast damage is NEVER capped.
    const float mirvE = g_mirvStrategicExplosive.load(std::memory_order_relaxed);
    if (callerRva == rva::ExplosionUpdateEmpRet &&
        g_cfg.enabled && g_cfg.strategic_blast_radius_km > 0.0f && g_cfg.emp_max_hours > 0.0f &&
        mirvE > 100000.0f && std::fabs(explosive - mirvE) <= mirvE * 0.01f) {
        const float rMax = std::cbrt(explosive / 70.0f);
        if (rMax > 0.0f && dist >= 0.0f && dist < rMax) {
            const float progress = std::clamp(dist / rMax, 0.0f, 1.0f);
            const float maxStrength = g_cfg.emp_max_hours / 15.0f;
            const float empStrength = std::clamp(1.0f - progress * 0.80f, 0.20f, 1.0f) * maxStrength;
            Log("[MIRV-EMP-HIT] fleet at dist=%.1fkm / %.1fkm: emp=%.2fh (strength %.4f -> %.4f)",
                dist * 0.7f, rMax * 0.7f, empStrength * 15.0f, orig, empStrength);
            return empStrength;
        }
    }
    return orig;
}

// ---------------------------------------------------------------------------
// Startup & Config
// ---------------------------------------------------------------------------
static bool CallTargets(uintptr_t base, uintptr_t callRva, uintptr_t targetRva) {
    uint8_t op = 0;
    int32_t rel = 0;
    if (!SafeRead(base + callRva, op) || !SafeRead(base + callRva + 1, rel)) return false;
    return op == 0xE8 && base + callRva + 5 + static_cast<intptr_t>(rel) == base + targetRva;
}

static bool ReadDiskBytes(uintptr_t base, uintptr_t rvaAddr, uint8_t* out, size_t len) {
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (rvaAddr >= sec->VirtualAddress && rvaAddr + len <= sec->VirtualAddress + sec->SizeOfRawData) {
            wchar_t path[MAX_PATH];
            GetModuleFileNameW(nullptr, path, MAX_PATH);
            std::ifstream f(path, std::ios::binary);
            if (!f) return false;
            f.seekg(sec->PointerToRawData + (rvaAddr - sec->VirtualAddress));
            f.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(len));
            return static_cast<size_t>(f.gcount()) == len;
        }
    }
    return false;
}

// SteamStub decrypts .text at startup; wait until instructions are readable.
static bool WaitForDecryptedCode(uintptr_t base) {
    uint8_t disk[16] = {};
    const bool haveDisk = ReadDiskBytes(base, rva::BodySetAngle, disk, sizeof(disk));
    for (int i = 0; i < 1200; ++i) {
        if (CallTargets(base, rva::FireShellSetAngleCall1, rva::BodySetAngle) ||
            CallTargets(base, rva::FireShellSetAngleCall2, rva::BodySetAngle)) {
            Log("[init] code check: Steam 1.163 layout verified");
            return true;
        }
        uint8_t mem[16] = {};
        if (haveDisk && i > 20 && SafeCopy(mem, reinterpret_cast<void*>(base + rva::BodySetAngle), sizeof(mem)) &&
            std::memcmp(mem, disk, sizeof(disk)) != 0) {
            Log("[init] code check: .text decrypted (FireShell sites modified by another mod) - continuing");
            return true;
        }
        Sleep(50);
    }
    return false;
}

static void WriteDefaultConfig(const fs::path& p) {
    json j = {
        {"enabled", true},
        {"carrier_oid", "MDL_R3_MIRV_SILO"},
        {"submunition_oid", "MDL_NUKE_04"},
        {"warhead_count", 4},
        {"independent_targeting", true},
        {"top_down_attack", true},
        {"spawn_above_target", true},
        {"top_down_altitude", 1400.0},
        {"salvo_spacing_x", 450.0},
        {"warhead_health", 80.0},
        {"warhead_dive_speed", 3600.0},
        {"strategic_blast_radius_km", 1000.0},
        {"emp_max_hours", 4.0},
        {"strike_scene_extra_sec", 2.0},
        {"variants", json::array({
            {
                {"carrier_oid", "MDL_R3_MIRV_SILO"},
                {"submunition_oid", "MDL_NUKE_04"},
                {"warhead_count", 6},
                {"strategic_blast_radius_km", 1000.0},
                {"warhead_dive_speed", 5000.0},
                {"vertical_stagger", 1200.0},
                {"spawn_above_target", true},
                {"force_ballistic_logic", false},
                {"entry_mode", "above_target"},
                {"interval_sec", 0.0},
            },
            {
                {"carrier_oid", "MDL_R3_MIRV_CONV_SILO"},
                {"submunition_oid", "MDL_MIRV_X32_CONV"},
                {"warhead_count", 6},
                {"strategic_blast_radius_km", 0.0},
                {"warhead_dive_speed", 20000.0},
                {"vertical_stagger", 200.0},
                {"spawn_above_target", false},
                {"force_ballistic_logic", false},
                {"entry_mode", "manual_aim"},
                {"interval_sec", 0.0},
            },
        })},
    };
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream(p) << j.dump(4) << '\n';
}

static void LoadConfig() {
    const fs::path p = g_gameDir / "Modloader" / "config" / "mirv.json";
    if (!fs::exists(p)) {
        WriteDefaultConfig(p);
        Log("[config] %s not found - default written", p.string().c_str());
    }
    try {
        std::ifstream f(p);
        json j = json::parse(f, nullptr, true, true);
        Config c;
        c.enabled = j.value("enabled", c.enabled);
        if (j.contains("carrier_oids") && j["carrier_oids"].is_array()) {
            c.carrier_oids.clear();
            for (auto& e : j["carrier_oids"])
                if (e.is_string()) c.carrier_oids.push_back(e.get<std::string>());
        } else if (j.contains("carrier_oid") && j["carrier_oid"].is_string()) {
            c.carrier_oids = {j["carrier_oid"].get<std::string>()};
        }
        c.submunition_oid = j.value("submunition_oid", c.submunition_oid);
        c.warhead_count = std::clamp(j.value("warhead_count", c.warhead_count), 1, 32);
        c.independent_targeting = j.value("independent_targeting", c.independent_targeting);
        c.top_down_attack = j.value("top_down_attack", c.top_down_attack);
        c.spawn_above_target = j.value("spawn_above_target", c.spawn_above_target);
        c.top_down_altitude = std::clamp(j.value("top_down_altitude", c.top_down_altitude), 1050.0f, 4000.0f);
        c.salvo_spacing_x = std::clamp(j.value("salvo_spacing_x", c.salvo_spacing_x), 0.0f, 2000.0f);
        c.warhead_health = std::clamp(j.value("warhead_health", c.warhead_health), 0.0f, 10000.0f);
        c.warhead_dive_speed = std::clamp(j.value("warhead_dive_speed", c.warhead_dive_speed), 0.0f, 50000.0f);
        c.strategic_blast_radius_km = std::clamp(j.value("strategic_blast_radius_km", c.strategic_blast_radius_km), 0.0f, 2000.0f);
        c.emp_max_hours = std::clamp(j.value("emp_max_hours", c.emp_max_hours), 0.0f, 72.0f);
        c.strike_scene_extra_sec = std::clamp(j.value("strike_scene_extra_sec", c.strike_scene_extra_sec), 0.0f, 10.0f);
        if (j.contains("variants") && j["variants"].is_array()) {
            c.variants.clear();
            for (const auto& item : j["variants"]) {
                if (!item.is_object()) continue;
                MirvVariant v;
                v.carrier_oid = item.value("carrier_oid", std::string{});
                v.submunition_oid = item.value("submunition_oid", c.submunition_oid);
                v.warhead_count = std::clamp(item.value("warhead_count", c.warhead_count), 1, 32);
                v.strategic_blast_radius_km = std::clamp(item.value("strategic_blast_radius_km", 0.0f), 0.0f, 2000.0f);
                v.warhead_dive_speed = item.contains("warhead_dive_speed")
                                           ? std::clamp(item.value("warhead_dive_speed", c.warhead_dive_speed), 0.0f, 50000.0f)
                                           : -1.0f;
                v.vertical_stagger = std::clamp(item.value("vertical_stagger", v.strategic_blast_radius_km > 0.0f ? 1200.0f : 200.0f), 50.0f, 3000.0f);
                v.spawn_above_target = item.value("spawn_above_target", c.spawn_above_target);
                v.force_ballistic_logic = item.value("force_ballistic_logic", false);
                v.entry_mode = item.value("entry_mode", std::string{});
                v.interval_sec = std::clamp(item.value("interval_sec", 0.0f), 0.0f, 3.0f);
                if (!v.carrier_oid.empty()) c.variants.push_back(std::move(v));
            }
        }
        g_cfg = std::move(c);
    } catch (const std::exception& e) {
        Log("[config] failed to parse mirv.json (%s) - using defaults", e.what());
    }

    std::string vars;
    for (const auto& v : g_cfg.variants) {
        char buf[192];
        std::snprintf(buf, sizeof(buf), "%s->%dx%s(emp=%.0fkm)",
                      v.carrier_oid.c_str(), v.warhead_count,
                      v.submunition_oid.empty() ? v.carrier_oid.c_str() : v.submunition_oid.c_str(),
                      v.strategic_blast_radius_km);
        vars += (vars.empty() ? "" : ", ") + std::string(buf);
    }
    Log("[config] enabled=%d variants=[%s] independent_targeting=%d top_down=%d above_target=%d alt=%.0f spacing=%.0f hp=%.0f speed=%.0f emp_h=%.1f extra_s=%.1f",
        g_cfg.enabled, vars.c_str(),
        g_cfg.independent_targeting ? 1 : 0, g_cfg.top_down_attack ? 1 : 0,
        g_cfg.spawn_above_target ? 1 : 0, g_cfg.top_down_altitude, g_cfg.salvo_spacing_x,
        g_cfg.warhead_health, g_cfg.warhead_dive_speed,
        g_cfg.emp_max_hours, g_cfg.strike_scene_extra_sec);
}

static bool CreateEntryHook(uintptr_t base, uintptr_t r, void* detour, void** orig, const char* name) {
    void* target = reinterpret_cast<void*>(base + r);
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    Log("[hook] %s @ RVA 0x%llX (%p): %s", name, static_cast<unsigned long long>(r), target,
        MH_StatusToString(st));
    return st == MH_OK;
}

static std::atomic<bool> g_started{false};
static std::atomic<bool> g_mhInit{false};

static DWORD WINAPI InitThread(LPVOID) {
    g_gameBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    Log("[init] mirv_extended (Strategic 1->N MIRV) loaded, game base=%p",
        reinterpret_cast<void*>(g_gameBase));
    LoadConfig();
    if (!g_cfg.enabled) {
        Log("[init] disabled in config - no hooks installed");
        return 0;
    }

    if (!WaitForDecryptedCode(g_gameBase)) {
        Log("[init] game code never became readable - aborting");
        return 0;
    }

    if (MH_Initialize() != MH_OK) {
        Log("[init] MH_Initialize failed - aborting");
        return 0;
    }
    g_mhInit = true;

    g_linkSetTarget = reinterpret_cast<LinkSetTargetFn>(g_gameBase + rva::LinkSetTarget);
    g_isShipAlive = reinterpret_cast<IsShipAliveFn>(g_gameBase + rva::IsShipAlive);
    g_bodySetPosition = reinterpret_cast<BodySetPositionFn>(g_gameBase + rva::BodySetPosition);
    g_bodySetVelocity = reinterpret_cast<BodySetVelocityFn>(g_gameBase + rva::BodySetVelocity);
    g_bodySetAngle = reinterpret_cast<BodySetAngleFn>(g_gameBase + rva::BodySetAngle);
    g_screenToWorld = reinterpret_cast<ScreenToWorldFn>(g_gameBase + rva::ScreenToWorld);
    g_getNodeScreenPos = reinterpret_cast<GetNodeScreenPosFn>(g_gameBase + rva::GetNodeScreenPos);
    g_drawThickLine = reinterpret_cast<DrawThickLineFn>(g_gameBase + rva::DrawThickLine);
    g_getGameFont = reinterpret_cast<GetGameFontFn>(g_gameBase + rva::GetGameFont);
    g_drawFontText = reinterpret_cast<DrawFontTextFn>(g_gameBase + rva::DrawFontText);

    const bool hStrike = CreateEntryHook(
        g_gameBase, rva::InitMissileStrikeScene, reinterpret_cast<void*>(&HookInitMissileStrikeScene),
        reinterpret_cast<void**>(&g_origInitMissileStrike), "InitMissileStrikeScene");
    const bool hStrikeUpd = CreateEntryHook(
        g_gameBase, rva::UpdateMissileStrikeScene, reinterpret_cast<void*>(&HookUpdateMissileStrikeScene),
        reinterpret_cast<void**>(&g_origUpdateMissileStrike), "UpdateMissileStrikeScene");
    const bool hCrafts = CreateEntryHook(
        g_gameBase, rva::InitCraftsVsMissileScene, reinterpret_cast<void*>(&HookInitCraftsVsMissileScene),
        reinterpret_cast<void**>(&g_origInitCraftsVsMissile), "InitCraftsVsMissileScene");
    const bool hDefine = CreateEntryHook(
        g_gameBase, rva::DefinePartEx, reinterpret_cast<void*>(&HookDefinePartEx),
        reinterpret_cast<void**>(&g_origDefinePartEx), "DefinePartEx");
    const bool hTarget = CreateEntryHook(
        g_gameBase, rva::AssignMissileTarget, reinterpret_cast<void*>(&HookAssignMissileTarget),
        reinterpret_cast<void**>(&g_origAssignMissileTarget), "AssignMissileTargetAndLogic");
    const bool hDestroy = CreateEntryHook(
        g_gameBase, rva::BodyOnDestroy, reinterpret_cast<void*>(&HookBodyOnDestroy),
        reinterpret_cast<void**>(&g_origBodyOnDestroy), "BodyOnDestroy");
    const bool hHealth = CreateEntryHook(
        g_gameBase, rva::BodySetHealth, reinterpret_cast<void*>(&HookBodySetHealth),
        reinterpret_cast<void**>(&g_origBodySetHealth), "BodySetHealth");
    const bool hStratExp = CreateEntryHook(
        g_gameBase, rva::CreateStrategicExplosion, reinterpret_cast<void*>(&HookCreateStrategicExplosion),
        reinterpret_cast<void**>(&g_origCreateStrategicExplosion), "CreateStrategicExplosion");
    const bool hNukeFleet = CreateEntryHook(
        g_gameBase, rva::ApplyNukeFleet, reinterpret_cast<void*>(&HookApplyNukeFleet),
        reinterpret_cast<void**>(&g_origApplyNukeFleet), "ApplyNukeFleet");
    const bool hExpRender = CreateEntryHook(
        g_gameBase, rva::ExplosionRender, reinterpret_cast<void*>(&HookExplosionRender),
        reinterpret_cast<void**>(&g_origExplosionRender), "ExplosionRender");
    const bool hEmpStr = CreateEntryHook(
        g_gameBase, rva::CalcEmpStrength, reinterpret_cast<void*>(&HookCalcEmpStrength),
        reinterpret_cast<void**>(&g_origCalcEmpStrength), "CalcEmpStrength");
    const bool hHud = CreateEntryHook(
        g_gameBase, rva::HudRender, reinterpret_cast<void*>(&HookHudRender),
        reinterpret_cast<void**>(&g_origHudRender), "HudRender");

    Log("[init] hooks: strikeScene=%d strikeUpd=%d craftsVsMissile=%d definePart=%d assignTarget=%d bodyDestroy=%d bodySetHealth=%d stratExp=%d nukeFleet=%d expRender=%d empStr=%d hudRender=%d",
        hStrike, hStrikeUpd, hCrafts, hDefine, hTarget, hDestroy, hHealth, hStratExp, hNukeFleet, hExpRender, hEmpStr, hHud);
    if (hStrike) {
        Log("[init] MIRV ready! Launch 1 %s on the strategic map -> %d %s will dive in the strike scene.",
            g_cfg.carrier_oids.empty() ? "<none>" : g_cfg.carrier_oids.front().c_str(),
            g_cfg.warhead_count,
            g_cfg.submunition_oid.empty() ? "carrier(s)" : g_cfg.submunition_oid.c_str());
    }
    return 0;
}

static void StartOnce() {
    bool expected = false;
    if (!g_started.compare_exchange_strong(expected, true)) return;
    if (HANDLE h = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr)) CloseHandle(h);
}

extern "C" __declspec(dllexport) bool version(const char* v) {
    const bool ok = v && std::strcmp(v, "Steam 1.163") == 0;
    Log("[init] modloader reports game version \"%s\" - %s", v ? v : "(null)",
        ok ? "supported" : "NOT supported (addresses are for Steam 1.163)");
    return ok;
}

extern "C" __declspec(dllexport) bool init() {
    StartOnce();
    return true;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        g_gameDir = fs::path(path).parent_path();
        OpenLog();
        StartOnce();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved == nullptr && g_mhInit) {
            MH_DisableHook(MH_ALL_HOOKS);
            MH_Uninitialize();
        }
        if (g_log) std::fclose(g_log);
    }
    return TRUE;
}
