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
constexpr uintptr_t InitCraftsVsMissileScene = 0x2D0D20; // void __fastcall(void)
constexpr uintptr_t DefinePartEx = 0x21B190;             // void* __fastcall(void*, const char*, void*, int)
constexpr uintptr_t AssignMissileTarget = 0x263700;      // void __fastcall(void* body, void* strategicMissile)
constexpr uintptr_t LinkSetTarget = 0x194DE0;            // void __fastcall(void* link, void* target)
constexpr uintptr_t IsShipAlive = 0x73450;               // bool __fastcall(void* ship)
constexpr uintptr_t BodySetPosition = 0x521F0;           // void __fastcall(void* body, float x, float y)
constexpr uintptr_t BodySetVelocity = 0x51E20;           // void __fastcall(void* body, float vx, float vy)
constexpr uintptr_t StrikeFromRight = 0x3C2B69;          // uint8_t: 0 = left (-1500), 1 = right (+1500)
constexpr uintptr_t IncomingMissilesVec = 0x3A159C0;     // std::vector<Link> (begin at +0, end at +8)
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
constexpr uintptr_t BodyAngle = 0x138;          // float Body::angle
constexpr uintptr_t BodyHealth = 0x2C8;         // float Body::m_health
constexpr uintptr_t BodyHealthMax = 0x2CC;      // float Body::m_health_max
constexpr uintptr_t MissileCount = 0x248;       // int32_t m_count in strategic Missile object
constexpr uintptr_t MissileOid = 0x2B8;         // EscadraString m_oid in strategic Missile object
constexpr uintptr_t BodyTargetLink = 0x490;     // Body::projectile_link_1 (guided target Link)
constexpr uintptr_t CreatureNoValueFlag = 0xC19;
constexpr uintptr_t CreatureCombatValue = 0x15F8;
} // namespace off

// ---------------------------------------------------------------------------
// Config
// ---------------------------------------------------------------------------
struct Config {
    bool enabled = true;
    std::vector<std::string> carrier_oids{"MDL_R3_MIRV_SILO"};
    std::string submunition_oid = "MDL_NUKE_04"; // empty = spawn warhead_count copies of carrier_oid
    int warhead_count = 4;
    bool independent_targeting = true;           // assign each warhead to a different enemy ship
    bool top_down_attack = true;                 // dive vertically from top of screen instead of side entry
    float top_down_altitude = 1400.0f;           // starting altitude above ground (y = -altitude) for warhead #1
    float salvo_spacing_x = 450.0f;              // stagger spacing between warheads (vertical in top-down, horizontal in side mode)
    float warhead_health = 80.0f;                // > 0: override Body::m_health & m_health_max (vanilla MDL_NUKE_04 is 10)
    float warhead_dive_speed = 3600.0f;          // > 0: initial reentry velocity along nose direction (units/sec)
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

static bool IsCarrierOid(const char* oid) {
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
using DefinePartExFn = void*(__fastcall*)(void* editorParts, const char* oid, void* parent, int flag);
using AssignMissileTargetFn = void(__fastcall*)(void* body, void* strategicMissile);
using LinkSetTargetFn = void(__fastcall*)(void* link, void* target);
using IsShipAliveFn = bool(__fastcall*)(void* ship);
using BodySetPositionFn = void(__fastcall*)(void* body, float x, float y);
using BodySetVelocityFn = void(__fastcall*)(void* body, float vx, float vy);
using BodySetAngleFn = void(__fastcall*)(void* body, float angle);

static SceneInitFn g_origInitMissileStrike = nullptr;
static SceneInitFn g_origInitCraftsVsMissile = nullptr;
static DefinePartExFn g_origDefinePartEx = nullptr;
static AssignMissileTargetFn g_origAssignMissileTarget = nullptr;
static LinkSetTargetFn g_linkSetTarget = nullptr;
static IsShipAliveFn g_isShipAlive = nullptr;
static BodySetPositionFn g_bodySetPosition = nullptr;
static BodySetVelocityFn g_bodySetVelocity = nullptr;
static BodySetAngleFn g_bodySetAngle = nullptr;

static thread_local bool t_mirvStrikeActive = false;
static thread_local bool t_mirvSwapOid = false;
static thread_local int t_mirvTotalWarheads = 0;
static thread_local int t_mirvSpawnedCount = 0;
static thread_local size_t t_mirvTargetIdx = 0;
static thread_local std::vector<void*> t_mirvWarheads;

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

static void ApplyWarheadBuffs(void* body, float angleRad) {
    if (!body) return;
    const uintptr_t b = reinterpret_cast<uintptr_t>(body);
    if (g_cfg.warhead_health > 0.0f) {
        SafeWrite<float>(b + off::BodyHealthMax, g_cfg.warhead_health);
        SafeWrite<float>(b + off::BodyHealth, g_cfg.warhead_health);
    }
    if (g_cfg.warhead_dive_speed > 0.0f) {
        // HighFleet forward vector for angle `a` is (+sin(a), -cos(a)).
        const float vx = std::sin(angleRad) * g_cfg.warhead_dive_speed;
        const float vy = -std::cos(angleRad) * g_cfg.warhead_dive_speed;
        SafeCallBodySetVelocity(body, vx, vy);
    }
}

static void StaggerWarheadPosition(void* body, size_t idx, size_t total, bool allowTopDown,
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

    if (allowTopDown && g_cfg.top_down_attack) {
        // Ballistic MIRV reentry from the top of the screen:
        //   - Spread X evenly across [-750, +750] (centered above the enemy fleet)
        //   - Stagger Y upward (-altitude - idx * spacing) so warheads dive in a clean wave
        //   - HighFleet angle convention (verified via Body::SetAngle 0x51850):
        //       0 = UP (-y), +pi/2 = RIGHT (+x), -pi/2 = LEFT (-x), pi = DOWN (+y)
        //       direction(a) = (+sin(a), -cos(a)) => atan2(dx, -dy) aims along (dx, dy).
        constexpr float kPi = 3.14159265358979323846f;
        float newX = 0.0f;
        if (total > 1) {
            const float t = static_cast<float>(idx) / static_cast<float>(total - 1);
            const float halfSpan = std::min(750.0f, 250.0f * static_cast<float>(total - 1));
            newX = -halfSpan + t * (2.0f * halfSpan);
            if (fromRight != 0) newX = -newX; // enter right-to-left if strategic missile approached from right
        }

        const float baseAlt = std::clamp(g_cfg.top_down_altitude, 1050.0f, 4000.0f);
        const float stepY = std::max(g_cfg.salvo_spacing_x, 0.0f);
        const float newY = -(baseAlt + static_cast<float>(idx) * stepY);

        // Aim steeply downward with a gentle inward slant toward arena center (x=0, y=-150).
        const float dx = -newX * 0.35f;
        const float dy = (-150.0f) - newY; // positive (downward)
        const float newAngle = std::atan2(dx, -dy);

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

    if (oldCount <= 0 || !IsCarrierOid(oid)) return;

    const int32_t newCount = std::clamp(oldCount * g_cfg.warhead_count, 1, 32);
    if (SafeWrite<int32_t>(missile + off::MissileCount, newCount)) {
        t_mirvStrikeActive = true;
        t_mirvSwapOid = !g_cfg.submunition_oid.empty();
        t_mirvTotalWarheads = newCount;
        t_mirvSpawnedCount = 0;
        t_mirvTargetIdx = 0;
        t_mirvWarheads.clear();
        Log("[MIRV] %s: multiplied \"%s\" count %d -> %d (submunition=\"%s\", independent_targeting=%d, spacing_x=%.0f)",
            sceneName, oid, oldCount, newCount,
            g_cfg.submunition_oid.empty() ? oid : g_cfg.submunition_oid.c_str(),
            g_cfg.independent_targeting ? 1 : 0, g_cfg.salvo_spacing_x);
    }
}

static void __fastcall HookInitMissileStrikeScene() {
    t_mirvStrikeActive = false;
    t_mirvSwapOid = false;
    PrepareMirvStrike("InitMissileStrikeScene");
    g_origInitMissileStrike();
    if (t_mirvStrikeActive) {
        Log("[MIRV] InitMissileStrikeScene finished: spawned %d warhead(s), assigned %zu target(s)",
            t_mirvSpawnedCount, t_mirvTargetIdx);
        t_mirvStrikeActive = false;
        t_mirvSwapOid = false;
    }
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
                StaggerWarheadPosition(t_mirvWarheads[i], i, t_mirvWarheads.size(), false, nx, ny, ang);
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
        const char* spawnOid = (t_mirvSwapOid && !g_cfg.submunition_oid.empty())
                                   ? g_cfg.submunition_oid.c_str()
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

    const size_t warheadNo = t_mirvTargetIdx++;
    const size_t total = static_cast<size_t>(std::max(t_mirvTotalWarheads, 1));
    float posX = 0.f, posY = 0.f, angDeg = 0.f;
    StaggerWarheadPosition(body, warheadNo, total, true, posX, posY, angDeg);

    if (!g_cfg.independent_targeting) {
        Log("[MIRV]   warhead #%zu (%p) -> pos=(%.0f, %.0f) ang=%.1fdeg (vanilla targeting)",
            warheadNo + 1, body, posX, posY, angDeg);
        return;
    }

    uintptr_t shipsBegin = 0, shipsEnd = 0;
    if (!SafeRead(g_gameBase + rva::DefendingShipsVec, shipsBegin) ||
        !SafeRead(g_gameBase + rva::DefendingShipsVec + 8, shipsEnd) ||
        shipsBegin == 0 || shipsEnd <= shipsBegin) {
        return;
    }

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

    if (ships.empty()) {
        Log("[MIRV] warhead %p: no alive defending ships found for independent targeting", body);
        return;
    }

    // Prioritize highest combat value ships first (same priority as vanilla), then distribute round-robin.
    std::stable_sort(ships.begin(), ships.end(),
                     [](const ShipEntry& a, const ShipEntry& b) { return a.score > b.score; });

    const size_t pick = warheadNo % ships.size();
    const uintptr_t chosenShip = ships[pick].ptr;

    void* targetLink = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(body) + off::BodyTargetLink);
    const bool ok = SafeCallLinkSetTarget(targetLink, reinterpret_cast<void*>(chosenShip));

    char shipName[64] = {};
    if (!ReadEscadraString(chosenShip + off::NodeName, shipName, sizeof(shipName)))
        std::strcpy(shipName, "<unnamed>");

    Log("[MIRV]   warhead #%zu (%p) pos=(%.0f, %.0f) ang=%.1fdeg -> target ship [%zu/%zu] \"%s\" (%p, value=%.1f) link=%s",
        warheadNo + 1, body, posX, posY, angDeg, pick + 1, ships.size(), shipName,
        reinterpret_cast<void*>(chosenShip), ships[pick].score, ok ? "ok" : "FAILED");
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
        {"top_down_altitude", 1400.0},
        {"salvo_spacing_x", 450.0},
        {"warhead_health", 80.0},
        {"warhead_dive_speed", 3600.0},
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
        c.top_down_altitude = std::clamp(j.value("top_down_altitude", c.top_down_altitude), 1050.0f, 4000.0f);
        c.salvo_spacing_x = std::clamp(j.value("salvo_spacing_x", c.salvo_spacing_x), 0.0f, 2000.0f);
        c.warhead_health = std::clamp(j.value("warhead_health", c.warhead_health), 0.0f, 10000.0f);
        c.warhead_dive_speed = std::clamp(j.value("warhead_dive_speed", c.warhead_dive_speed), 0.0f, 15000.0f);
        g_cfg = std::move(c);
    } catch (const std::exception& e) {
        Log("[config] failed to parse mirv.json (%s) - using defaults", e.what());
    }

    std::string oids;
    for (auto& o : g_cfg.carrier_oids) oids += (oids.empty() ? "" : ", ") + o;
    Log("[config] enabled=%d carrier_oid=[%s] submunition_oid=\"%s\" warhead_count=%d independent_targeting=%d top_down=%d alt=%.0f spacing=%.0f hp=%.0f speed=%.0f",
        g_cfg.enabled, oids.c_str(), g_cfg.submunition_oid.c_str(), g_cfg.warhead_count,
        g_cfg.independent_targeting ? 1 : 0, g_cfg.top_down_attack ? 1 : 0,
        g_cfg.top_down_altitude, g_cfg.salvo_spacing_x, g_cfg.warhead_health, g_cfg.warhead_dive_speed);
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

    const bool hStrike = CreateEntryHook(
        g_gameBase, rva::InitMissileStrikeScene, reinterpret_cast<void*>(&HookInitMissileStrikeScene),
        reinterpret_cast<void**>(&g_origInitMissileStrike), "InitMissileStrikeScene");
    const bool hCrafts = CreateEntryHook(
        g_gameBase, rva::InitCraftsVsMissileScene, reinterpret_cast<void*>(&HookInitCraftsVsMissileScene),
        reinterpret_cast<void**>(&g_origInitCraftsVsMissile), "InitCraftsVsMissileScene");
    const bool hDefine = CreateEntryHook(
        g_gameBase, rva::DefinePartEx, reinterpret_cast<void*>(&HookDefinePartEx),
        reinterpret_cast<void**>(&g_origDefinePartEx), "DefinePartEx");
    const bool hTarget = CreateEntryHook(
        g_gameBase, rva::AssignMissileTarget, reinterpret_cast<void*>(&HookAssignMissileTarget),
        reinterpret_cast<void**>(&g_origAssignMissileTarget), "AssignMissileTargetAndLogic");

    Log("[init] hooks: strikeScene=%d craftsVsMissile=%d definePart=%d assignTarget=%d",
        hStrike, hCrafts, hDefine, hTarget);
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
