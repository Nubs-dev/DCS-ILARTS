#include "arresting_wires.h"

#include "common.h"
#include "wires.h"

#include <windows.h>

#include <cctype>
#include <cstdio>
#include <cstring>

namespace lsodiag {
namespace {

SRWLOCK g_lock = SRWLOCK_INIT;     // guards the fields below
char g_type[16] = "";              // watched carrier type, lower case ("cvn_71")
volatile long g_gen = 1;
float g_args[wires::kWires] = {};
char g_model[48] = "";
ULONGLONG g_tick = 0;              // when the carrier was last parsed for ILARTS's views
bool g_logged = false;

wires::WireState g_state;          // Lua thread only
unsigned g_lastMask = 0;

}  // namespace

void WiresWatch(const char* carrierType) {
    char t[16] = "";
    // only the Nimitz class has its wires on arguments 141..144
    if (carrierType && _strnicmp(carrierType, "CVN_7", 5) == 0 && strlen(carrierType) < sizeof(t)) {
        for (size_t i = 0; carrierType[i]; ++i) t[i] = static_cast<char>(tolower(static_cast<unsigned char>(carrierType[i])));
    }
    AcquireSRWLockExclusive(&g_lock);
    const bool changed = strcmp(t, g_type) != 0;
    if (changed) {
        strcpy_s(g_type, t);
        g_tick = 0;
        g_logged = false;
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (changed) {
        InterlockedIncrement(&g_gen);
        g_state.Reset();
        g_lastMask = 0;
        Log("WIRES watching %s", t[0] ? t : "nothing (not a Nimitz-class carrier)");
    }
}

long WiresGeneration() { return g_gen; }

bool WiresModelMatches(const char* modelName) {
    if (!modelName || !modelName[0]) return false;
    char low[64];
    size_t i = 0;
    for (; i + 1 < sizeof(low) && modelName[i]; ++i) low[i] = static_cast<char>(tolower(static_cast<unsigned char>(modelName[i])));
    low[i] = 0;
    AcquireSRWLockShared(&g_lock);
    const bool m = g_type[0] && strstr(low, g_type) != nullptr;
    ReleaseSRWLockShared(&g_lock);
    return m;
}

void WiresNote(const float* args, size_t count, const char* modelName) {
    if (!args || count < static_cast<size_t>(wires::kFirstArg + wires::kWires)) return;
    float v[wires::kWires];
    memcpy(v, args + wires::kFirstArg, sizeof(v));  // the caller has checked the array is readable
    bool first = false;
    AcquireSRWLockExclusive(&g_lock);
    memcpy(g_args, v, sizeof(v));
    g_tick = GetTickCount64();
    if (modelName) strncpy_s(g_model, modelName, _TRUNCATE);
    if (!g_logged) first = g_logged = true;
    ReleaseSRWLockExclusive(&g_lock);
    if (first)
        Log("WIRES carrier model '%s' parsed for ILARTS's views, %zu arguments; wires 1-4 (arguments %d-%d) = %.3f %.3f %.3f %.3f",
            modelName ? modelName : "?", count, wires::kFirstArg, wires::kFirstArg + 3, v[0], v[1], v[2], v[3]);
}

std::string WiresPoll() {
    float v[wires::kWires];
    char model[48];
    ULONGLONG tick;
    AcquireSRWLockShared(&g_lock);
    memcpy(v, g_args, sizeof(v));
    memcpy(model, g_model, sizeof(model));
    tick = g_tick;
    ReleaseSRWLockShared(&g_lock);
    const ULONGLONG now = GetTickCount64();
    if (!tick || now - tick > 2000) return "none";
    const unsigned m = g_state.Update(v);
    if (m != g_lastMask) {
        Log("WIRES out of the ready position (hidden for the dynamic wire): %s%s%s%s%s (wires 1-4 = %.3f %.3f %.3f %.3f)", m ? "" : "none",
            m & 1 ? "1 " : "", m & 2 ? "2 " : "", m & 4 ? "3 " : "", m & 8 ? "4" : "", v[0], v[1], v[2], v[3]);
        g_lastMask = m;
    }
    char b[160];
    _snprintf_s(b, _countof(b), _TRUNCATE, "%u %llu %.4f %.4f %.4f %.4f %s", m, static_cast<unsigned long long>(now - tick), v[0], v[1], v[2],
                v[3], model[0] ? model : "?");
    return b;
}

void WiresReset() {
    AcquireSRWLockExclusive(&g_lock);
    g_type[0] = 0;
    g_tick = 0;
    g_logged = false;
    ReleaseSRWLockExclusive(&g_lock);
    InterlockedIncrement(&g_gen);
    g_state.Reset();
    g_lastMask = 0;
}

}  // namespace lsodiag
