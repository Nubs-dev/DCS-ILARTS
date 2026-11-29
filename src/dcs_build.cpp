#include "dcs_build.h"

#include "common.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

namespace lsodiag {
namespace {

#include "dcs_builds.inc"  // kBuilds

constexpr int kBuildCount = static_cast<int>(sizeof(kBuilds) / sizeof(kBuilds[0]));
std::atomic<const DcsBuild*> g_active{&kBuilds[kBuildCount - 1]};

}  // namespace

const DcsBuild* DcsBuilds(int* count) {
    *count = kBuildCount;
    return kBuilds;
}

const DcsBuild* FindBuild(const std::string& version) {
    for (const DcsBuild& b : kBuilds)
        if (version == b.version) return &b;
    return nullptr;
}

const DcsBuild* NewestBuild() { return &kBuilds[kBuildCount - 1]; }

std::string SupportedBuilds() {
    std::string s;
    for (const DcsBuild& b : kBuilds) s += (s.empty() ? "" : ", ") + std::string(b.version);
    return s;
}

const DcsBuild& ActiveBuild() { return *g_active.load(std::memory_order_acquire); }

const DcsAddrs& Addr() { return ActiveBuild().a; }

void SelectBuild(const DcsBuild* b) { g_active.store(b ? b : NewestBuild(), std::memory_order_release); }

std::string ModuleVersion(HMODULE m) {
    wchar_t path[MAX_PATH];
    const DWORD n = m ? GetModuleFileNameW(m, path, MAX_PATH) : 0;
    if (!n || n >= MAX_PATH) return "";
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(path, &handle);
    if (!size) return "";
    std::vector<unsigned char> data(size);
    VS_FIXEDFILEINFO* fi = nullptr;
    UINT len = 0;
    if (!GetFileVersionInfoW(path, 0, size, data.data()) || !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&fi), &len) ||
        !fi || len < sizeof(*fi))
        return "";
    char b[64];
    _snprintf_s(b, _countof(b), _TRUNCATE, "%u.%u.%u.%u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS),
                HIWORD(fi->dwFileVersionLS), LOWORD(fi->dwFileVersionLS));
    return b;
}

bool CodeMatches(const void* at, const unsigned char* expected, size_t n, std::initializer_list<size_t> rel) {
    std::vector<unsigned char> cur(n);
    if (!SafeRead(at, cur.data(), n)) return false;
    for (size_t r : rel)
        for (size_t i = r; i < r + 4 && i < n; ++i) cur[i] = expected[i];
    return memcmp(cur.data(), expected, n) == 0;
}

std::string At(const char* module, uintptr_t rva) {
    std::string m = module;
    if (m.size() > 4 && _stricmp(m.c_str() + m.size() - 4, ".dll") == 0) m.resize(m.size() - 4);
    char b[24];
    _snprintf_s(b, _countof(b), _TRUNCATE, "+0x%llX", static_cast<unsigned long long>(rva));
    return m + b;
}

}  // namespace lsodiag
