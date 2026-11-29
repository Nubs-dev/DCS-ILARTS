#include "compat.h"

#include "common.h"
#include "dcs_build.h"

#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace lsodiag {
namespace {

enum class SigKind { Code, Export, Ptrs };

struct Sig {
    const wchar_t* module;
    SigKind kind;
    uintptr_t rva;           // Code / Ptrs
    const char* exportName;  // Export
    const unsigned char* bytes;
    const unsigned char* mask;  // 0 = relocated by the loader, not compared
    const uint32_t* rvas;       // Ptrs: expected targets as RVAs
    int count;                  // bytes (Code / Export) or pointers (Ptrs)
    const char* why;
};

struct BuildSigs {
    const char* version;
    const Sig* sigs;
    size_t count;
};

#include "compat/sigs_index.inc"  // kBuildSigs: each supported build's fingerprints (tools/dcs_builds.py)

// DCS.exe is packed (its code is not on disk), so it is checked by structure at run time: the globalView
// object's vtable and its slot 31 (the LSO camera getter the PLAT patches build on).
constexpr int kSlot31 = 31;

std::mutex g_mutex;
CompatResult g_result;
bool g_final = false;
#ifdef COMPAT_TEST
std::string g_testExeVersion;
#endif

std::string Hex(uintptr_t v) {
    char b[24];
    _snprintf_s(b, _countof(b), _TRUNCATE, "0x%llX", static_cast<unsigned long long>(v));
    return b;
}

std::string Narrow(const wchar_t* w) { return Utf8(w); }

// "" if the fingerprint matches, else a short description.
std::string CheckSig(const Sig& s) {
    HMODULE m = GetModuleHandleW(s.module);
    if (!m) return Narrow(s.module) + " not loaded";
    const uintptr_t base = reinterpret_cast<uintptr_t>(m);
    const unsigned char* at = nullptr;
    std::string where;
    if (s.kind == SigKind::Export) {
        at = reinterpret_cast<const unsigned char*>(GetProcAddress(m, s.exportName));
        where = Narrow(s.module) + "!" + s.exportName;
        if (!at) return where + " missing (" + s.why + ")";
    } else {
        at = reinterpret_cast<const unsigned char*>(base + s.rva);
        where = Narrow(s.module) + "+" + Hex(s.rva);
    }
    if (s.kind == SigKind::Ptrs) {
        for (int i = 0; i < s.count; ++i) {
            uintptr_t p = 0;
            if (!SafeRead(at + 8 * i, &p, sizeof(p))) return where + " unreadable (" + s.why + ")";
            if (p - base != s.rvas[i]) return where + " differs (" + s.why + ")";
        }
        return {};
    }
    std::vector<unsigned char> cur(static_cast<size_t>(s.count));
    if (!SafeRead(at, cur.data(), cur.size())) return where + " unreadable (" + s.why + ")";
    for (int i = 0; i < s.count; ++i) {
        if (s.mask[i] && cur[i] != s.bytes[i]) return where + " differs (" + s.why + ")";
    }
    return {};
}

// DCS.exe structure check against build b. "" = matches; skipped when the vtable is already this DLL's private
// copy (the check passed before the PLAT patch was installed). *slotRva: where slot 31 points (0 if not read).
std::string CheckGlobalView(const DcsAddrs& a, uintptr_t* slotRva) {
    *slotRva = 0;
#ifdef COMPAT_TEST
    (void)a;
    return {};  // the test process has no DCS.exe
#else
    HMODULE exe = GetModuleHandleW(nullptr);
    HMODULE inter = GetModuleHandleW(L"Inter.dll");
    if (!inter) return "Inter.dll not loaded";
    auto sym = reinterpret_cast<const void*>(GetProcAddress(inter, "?globalView@@3PEAVIView@@EA"));
    const void* view = nullptr;
    if (!sym || !SafeReadPtr(sym, &view) || !view) return "globalView not available yet";
    uintptr_t vtbl = 0, slot = 0;
    if (!SafeRead(view, &vtbl, sizeof(vtbl))) return "globalView unreadable";
    HMODULE owner = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(vtbl), &owner);
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&CheckGlobalView), &self);
    if (owner && owner == self) return {};
    const uintptr_t exeBase = reinterpret_cast<uintptr_t>(exe);
    if (vtbl - exeBase != a.exeGlobalViewVtbl) return "DCS.exe globalView vtable moved (" + Hex(vtbl - exeBase) + ")";
    if (!SafeRead(reinterpret_cast<const void*>(vtbl + 8 * kSlot31), &slot, sizeof(slot))) return "DCS.exe globalView vtable unreadable";
    *slotRva = slot - exeBase;
    if (a.exeLsoGetter) {
        if (slot - exeBase != a.exeLsoGetter) return "DCS.exe LSO camera getter moved (" + Hex(slot - exeBase) + ")";
    } else {
        // Not known for this build (DCS.exe can only be read while DCS runs): it must at least be DCS.exe's code.
        HMODULE slotOwner = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(slot), &slotOwner);
        if (slotOwner != exe) return "DCS.exe globalView slot 31 is not in DCS.exe (" + Hex(slot) + ")";
    }
    return {};
#endif
}

bool Pending(const std::string& why) {
    return why.find("not loaded") != std::string::npos || why.find("not available yet") != std::string::npos;
}

const BuildSigs* SigsOf(const DcsBuild& b) {
    for (const BuildSigs& s : kBuildSigs)
        if (strcmp(s.version, b.version) == 0) return &s;
    return nullptr;
}

struct Outcome {
    bool pending = false;
    std::string pendingWhy;
    int checked = 0;
    std::vector<std::string> fails;
    uintptr_t slotRva = 0;
};

// Compares the running DCS with build b's fingerprints and DCS.exe structure.
Outcome Compare(const DcsBuild& b) {
    Outcome o;
    const BuildSigs* sigs = SigsOf(b);
    if (!sigs) {
        o.fails.push_back(std::string("no fingerprints for ") + b.version);
        return o;
    }
    for (size_t i = 0; i < sigs->count; ++i) {
        std::string why = CheckSig(sigs->sigs[i]);
        if (Pending(why)) {
            o.pending = true;
            o.pendingWhy = why;  // a module is not loaded yet: ask again later
            return o;
        }
        ++o.checked;
        if (!why.empty()) o.fails.push_back(why);
    }
    std::string why = CheckGlobalView(b.a, &o.slotRva);
    if (Pending(why)) {
        o.pending = true;
        o.pendingWhy = why;
        return o;
    }
    ++o.checked;
    if (!why.empty()) o.fails.push_back(why);
    return o;
}

std::string Detail(const std::vector<std::string>& fails) {
    std::string d;
    for (size_t i = 0; i < fails.size() && i < 3; ++i) d += (i ? "; " : "") + fails[i];
    if (fails.size() > 3) d += "; +" + std::to_string(fails.size() - 3) + " more";
    return d;
}

}  // namespace

const char* CompatStateName(CompatState s) {
    switch (s) {
        case CompatState::Verified: return "verified";
        case CompatState::Matched: return "matched";
        case CompatState::Incompatible: return "incompatible";
        default: return "pending";
    }
}

CompatResult CompatCheck() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_final) return g_result;
    CompatResult r;
#ifdef COMPAT_TEST
    r.dcsVersion = g_testExeVersion;
#else
    r.dcsVersion = FileVersion(ModulePath(GetModuleHandleW(nullptr)));
#endif
    const DcsBuild* exact = FindBuild(r.dcsVersion);
    SelectBuild(exact);  // until the check is done: the build DCS.exe reports, else the newest
    int n = 0;
    const DcsBuild* builds = DcsBuilds(&n);
    // A supported build is compared with its own fingerprints only. Any other build: newest first, the first
    // supported build whose fingerprints all match lends it its addresses.
    std::vector<const DcsBuild*> order;
    if (exact) {
        order.push_back(exact);
    } else {
        for (int i = n - 1; i >= 0; --i) order.push_back(&builds[i]);
    }
    Outcome first;
    for (size_t k = 0; k < order.size(); ++k) {
        const DcsBuild& b = *order[k];
        Outcome o = Compare(b);
        if (o.pending) {
            r.detail = o.pendingWhy;
            return g_result = r;
        }
        if (k == 0) first = o;
        if (!exact && !o.fails.empty()) {
            Log("COMPAT DCS %s against the fingerprints of %s: %d of %d differ", r.dcsVersion.c_str(), b.version,
                static_cast<int>(o.fails.size()), o.checked);
            continue;
        }
        // The build itself (on its own build a mismatch means the fingerprint table is wrong, not DCS: keep running,
        // as before this check existed, and say so loudly in the log), or another build with the same code.
        r.state = exact ? CompatState::Verified : CompatState::Matched;
        r.build = b.version;
        r.checked = o.checked;
        r.failed = static_cast<int>(o.fails.size());
        r.detail = Detail(o.fails);
        SelectBuild(&b);
        for (const auto& f : o.fails) Log("COMPAT mismatch: %s", f.c_str());
        if (r.failed)
            Log("COMPAT WARNING: DCS %s is a supported build but %d of %d fingerprints differ: %s", r.dcsVersion.c_str(), r.failed,
                r.checked, r.detail.c_str());
        if (o.slotRva) Log("COMPAT DCS.exe globalView slot 31 at +0x%llX", static_cast<unsigned long long>(o.slotRva));
        Log("COMPAT DCS %s (supported %s): %s, %d fingerprints checked, %d differ, addresses of %s", r.dcsVersion.c_str(),
            SupportedBuilds().c_str(), CompatStateName(r.state), r.checked, r.failed, b.version);
        g_final = true;
        return g_result = r;
    }
    // Not supported and no supported build's code matches: report against the newest.
    r.state = CompatState::Incompatible;
    r.checked = first.checked;
    r.failed = static_cast<int>(first.fails.size());
    r.detail = Detail(first.fails);
    SelectBuild(nullptr);
    for (const auto& f : first.fails) Log("COMPAT mismatch: %s", f.c_str());
    Log("COMPAT DCS %s (supported %s): %s, %d fingerprints of %s checked, %d differ", r.dcsVersion.c_str(), SupportedBuilds().c_str(),
        CompatStateName(r.state), r.checked, NewestBuild()->version, r.failed);
    g_final = true;
    return g_result = r;
}

bool CompatOk() {
    const CompatResult r = CompatCheck();
    return r.state == CompatState::Verified || r.state == CompatState::Matched;
}

std::string CompatWhy() {
    const CompatResult r = CompatCheck();
    switch (r.state) {
        case CompatState::Verified:
        case CompatState::Matched: return {};
        case CompatState::Pending: return "DCS compatibility not checked yet (" + r.detail + ")";
        default: return "DCS " + r.dcsVersion + " is not compatible (" + r.detail + ")";
    }
}

#ifdef COMPAT_TEST
void CompatTestReset(const std::string& exeVersion) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_testExeVersion = exeVersion;
    g_result = CompatResult{};
    g_final = false;
    SelectBuild(nullptr);
}
#endif

}  // namespace lsodiag
