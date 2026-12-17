// Offline test of the DCS compatibility check (src/compat.cpp) and the per-build address table (src/dcs_build.cpp):
//  1. the table: every supported build has every address and its fingerprints, oldest first;
//  2. with a DCS install, its modules mapped with DONT_RESOLVE_DLL_REFERENCES (no DCS code runs):
//     - before they are mapped the check waits (pending);
//     - the installed build as DCS.exe's version: verified, no fingerprint differs, its own addresses;
//     - a build ILARTS does not know: matched to the installed build (same code), its addresses;
//     - any other supported build as DCS.exe's version: still "verified" (a supported build is trusted), but the
//       mismatches are logged as a warning;
//     - one fingerprinted byte changed and an unknown build: not compatible, the newest build's addresses kept;
//  3. the installed build's row of the table agrees with its DLLs (calls, vtables, imports and exports);
//  4. the map objects and hull refresh patches (sites checked with their displacements masked) installed and removed
//     on the real Visualizer.dll; refused with another build's addresses.
// DCS.exe itself (packed) is not checked offline.
//
//   compat_test.exe ["C:\Program Files\Eagle Dynamics\DCS World"]
#include "../src/compat.h"
#include "../src/dcs_build.h"
#include "../src/hull_refresh.h"
#include "../src/map_objects.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
std::vector<std::string> g_logs;
}

namespace lsodiag {
void Log(const char* format, ...) {
    char line[2048];
    va_list ap;
    va_start(ap, format);
    vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    g_logs.push_back(line);
}
bool SafeRead(const void* address, void* out, size_t size) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), address, out, size, &got) && got == size;
}
std::string Utf8(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s += static_cast<char>(c < 128 ? c : '?');
    return s;
}
// hull_refresh.cpp's partners (never called here: no DCS code runs)
bool PlatCamPose(double*) { return false; }
bool LsoLastCameraPosition(double*, double*) { return false; }
void PlatCamNoteObject(void*, const double*, void*) {}
}  // namespace lsodiag

using namespace lsodiag;

namespace {

int g_fail = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            printf("  FAIL line %d: %s\n", __LINE__, #c);                \
            ++g_fail;                                                    \
        }                                                                \
    } while (0)

int Logged(const char* text) {
    int n = 0;
    for (const auto& l : g_logs)
        if (l.find(text) != std::string::npos) ++n;
    return n;
}

void TestTable() {
    printf("address table:\n");
    int n = 0;
    const DcsBuild* b = DcsBuilds(&n);
    CHECK(n >= 2);
    for (int i = 0; i < n; ++i) {
        printf("  %s\n", b[i].version);
        CHECK(FindBuild(b[i].version) == &b[i]);
        if (i > 0) CHECK(strcmp(b[i - 1].version, b[i].version) < 0);   // oldest first (same digit counts so far)
        // every field set (DCS.exe's slot 31 may be unknown: read from a running DCS)
        const uintptr_t* f = reinterpret_cast<const uintptr_t*>(&b[i].a);
        const size_t count = sizeof(DcsAddrs) / sizeof(uintptr_t);
        size_t zeros = 0;
        for (size_t k = 0; k < count; ++k)
            if (!f[k]) ++zeros;
        CHECK(zeros == (b[i].a.exeLsoGetter ? 0u : 1u));
    }
    CHECK(NewestBuild() == &b[n - 1]);
    CHECK(&ActiveBuild() == NewestBuild());
    CHECK(SupportedBuilds().find("2.9.31.29434") != std::string::npos && SupportedBuilds().find("2.9.32.30490") != std::string::npos &&
          SupportedBuilds().find("2.9.33.31054") != std::string::npos &&
          SupportedBuilds().find("2.9.34.31370") != std::string::npos);
    CHECK(FindBuild("2.9.30.0") == nullptr);
    CHECK(At("Visualizer.dll", 0x1912C1) == "Visualizer+0x1912C1" && At("", 0x10) == "+0x10");
}

const wchar_t* kModules[] = {L"Visualizer.dll", L"SceneRenderer.dll", L"NGModel.dll", L"GraphicsVista.dll", L"enlight.dll",
                             L"GraphicsCore.dll", L"dx11backend.dll", L"SpaceRenderer.dll", L"Effects2.dll", L"Weather.dll"};

void TestInstall(const std::wstring& dcs) {
    printf("check against %ls:\n", dcs.c_str());
    // Not loaded yet: the check waits for the mission.
    CompatTestReset("2.9.99.0");
    CompatResult r = CompatCheck();
    CHECK(r.state == CompatState::Pending && r.detail.find("not loaded") != std::string::npos);
    CHECK(!CompatOk());
    CHECK(CompatWhy().find("not checked yet") != std::string::npos);

    HMODULE vis = nullptr;
    for (const wchar_t* m : kModules) {
        HMODULE h = LoadLibraryExW((dcs + L"\\bin\\" + m).c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
        if (!h) {
            printf("  skipped: cannot map %ls (%lu)\n", m, GetLastError());
            ++g_fail;
            return;
        }
        if (!vis) vis = h;
    }
    const std::string installed = ModuleVersion(vis);
    const DcsBuild* b = FindBuild(installed);
    printf("  installed DCS %s (%s)\n", installed.c_str(), b ? "supported" : "NOT in the table");
    CHECK(b != nullptr);
    if (!b) return;

    // The installed build itself.
    g_logs.clear();
    CompatTestReset(installed);
    r = CompatCheck();
    printf("  as %s: %s, %d checked, %d differ, addresses of %s\n", installed.c_str(), CompatStateName(r.state), r.checked, r.failed,
           r.build.c_str());
    CHECK(r.state == CompatState::Verified && r.failed == 0 && r.build == installed && r.checked > 100);
    CHECK(&ActiveBuild() == b && memcmp(&Addr(), &b->a, sizeof(DcsAddrs)) == 0);
    CHECK(CompatOk() && CompatWhy().empty());
    CHECK(Logged("COMPAT mismatch") == 0 && Logged(("addresses of " + installed).c_str()) == 1);

    // A build ILARTS does not know whose code is the installed one's: runs with the installed build's addresses.
    g_logs.clear();
    CompatTestReset("2.9.99.0");
    SelectBuild(nullptr);
    r = CompatCheck();
    printf("  as 2.9.99.0: %s, %d checked, %d differ, addresses of %s\n", CompatStateName(r.state), r.checked, r.failed, r.build.c_str());
    CHECK(r.state == CompatState::Matched && r.failed == 0 && r.build == installed);
    CHECK(&ActiveBuild() == b);
    CHECK(CompatOk());

    // Every other supported build named by DCS.exe: trusted, but its fingerprints differ here (they are another build's).
    int n = 0;
    const DcsBuild* all = DcsBuilds(&n);
    for (int i = 0; i < n; ++i) {
        if (&all[i] == b) continue;
        g_logs.clear();
        CompatTestReset(all[i].version);
        r = CompatCheck();
        printf("  as %s: %s, %d of %d differ\n", all[i].version, CompatStateName(r.state), r.failed, r.checked);
        CHECK(r.state == CompatState::Verified && r.failed > 0 && r.build == all[i].version);
        CHECK(&ActiveBuild() == &all[i]);
        CHECK(Logged("COMPAT WARNING") == 1 && Logged("COMPAT mismatch") == r.failed);
    }

    // One fingerprinted byte changed (the hull refresh site's test al,40h): no supported build matches any more.
    unsigned char* site = reinterpret_cast<unsigned char*>(vis) + b->a.visHullSite;
    DWORD old = 0;
    CHECK(VirtualProtect(site, 1, PAGE_EXECUTE_READWRITE, &old));
    const unsigned char keep = *site;
    CHECK(keep == 0xA8);
    *site = 0x90;
    g_logs.clear();
    CompatTestReset("2.9.99.0");
    r = CompatCheck();
    printf("  as 2.9.99.0 with a changed byte: %s, %d of %d differ (%s)\n", CompatStateName(r.state), r.failed, r.checked, r.detail.c_str());
    CHECK(r.state == CompatState::Incompatible && r.failed >= 1 && r.build.empty());
    CHECK(r.detail.find(At("Visualizer.dll", b->a.visHullSite).substr(10)) != std::string::npos);
    CHECK(&ActiveBuild() == NewestBuild());
    CHECK(!CompatOk() && CompatWhy().find("is not compatible") != std::string::npos);
    CHECK(Logged("against the fingerprints of") == n);
    *site = keep;
    DWORD tmp = 0;
    VirtualProtect(site, 1, old, &tmp);
    CompatTestReset("2.9.99.0");
    CHECK(CompatCheck().state == CompatState::Matched);
}

// The name of the import whose address table slot is at `rva` in `mod` ("" if none).
std::string ImportAt(HMODULE mod, uintptr_t rva) {
    auto base = reinterpret_cast<const unsigned char*>(mod);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (auto d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        auto names = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + d->OriginalFirstThunk);
        for (uintptr_t slot = d->FirstThunk; names->u1.AddressOfData; ++names, slot += 8) {
            if (slot != rva || IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) continue;
            return std::string(reinterpret_cast<const char*>(base + d->Name)) + "!" +
                   reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData)->Name;
        }
    }
    return "";
}

// rel32 call (E8) at base + at leads to base + target.
bool CallsTo(const unsigned char* base, uintptr_t at, uintptr_t target) {
    int32_t rel = 0;
    memcpy(&rel, base + at + 1, 4);
    return base[at] == 0xE8 && at + 5 + rel == target;
}

uintptr_t Slot(const unsigned char* base, uintptr_t vtbl, int i) {
    uintptr_t p = 0;
    memcpy(&p, base + vtbl + 8 * i, 8);
    return p - reinterpret_cast<uintptr_t>(base);
}

uintptr_t Export(HMODULE m, const char* name) {
    auto p = reinterpret_cast<const unsigned char*>(GetProcAddress(m, name));
    return p ? static_cast<uintptr_t>(p - reinterpret_cast<const unsigned char*>(m)) : 0;
}

// A RIP-relative instruction within [from, from + len) addresses `target`.
bool RipTo(const unsigned char* base, uintptr_t from, size_t len, uintptr_t target) {
    for (uintptr_t o = from; o < from + len; ++o)
        for (size_t extra : {0, 1, 4}) {
            int32_t d = 0;
            memcpy(&d, base + o, 4);
            if (o + 4 + extra + d == target) return true;
        }
    return false;
}

// What the code relies on between the addresses of the installed build, read from the DLLs themselves: the table
// row agrees with the code (calls, vtables, imports and exports lead where the fields say).
void TestAddresses(const std::wstring& dcs) {
    printf("address table against the installed DLLs:\n");
    HMODULE vis = GetModuleHandleW(L"Visualizer.dll"), ng = GetModuleHandleW(L"NGModel.dll"),
            sr = GetModuleHandleW(L"SceneRenderer.dll"), gv = GetModuleHandleW(L"GraphicsVista.dll"),
            en = GetModuleHandleW(L"enlight.dll"), gc = GetModuleHandleW(L"GraphicsCore.dll"),
            sp = GetModuleHandleW(L"SpaceRenderer.dll"), fx = GetModuleHandleW(L"Effects2.dll");
    HMODULE tr = LoadLibraryExW((dcs + L"\\bin\\Transport.dll").c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    HMODULE ed = LoadLibraryExW((dcs + L"\\bin\\edObjects.dll").c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!vis || !ng || !sr || !gv || !en || !gc || !sp || !fx || !tr || !ed) {
        printf("  FAIL: modules not mapped\n");
        ++g_fail;
        return;
    }
    const DcsBuild* b = FindBuild(ModuleVersion(vis));
    CHECK(b != nullptr);
    if (!b) return;
    const DcsAddrs& a = b->a;
    auto V = reinterpret_cast<const unsigned char*>(vis);
    auto N = reinterpret_cast<const unsigned char*>(ng);
    auto S = reinterpret_cast<const unsigned char*>(sr);
    auto E = reinterpret_cast<const unsigned char*>(en);
    auto G = reinterpret_cast<const unsigned char*>(gc);
    auto P = reinterpret_cast<const unsigned char*>(sp);
    const unsigned char slot31[] = {0xFF, 0x90, 0xF8, 0x00, 0x00, 0x00};   // call [rax+0F8h]
    // Visualizer
    CHECK(CallsTo(V, a.visExtraCall, a.visPlatSetup));
    CHECK(a.visExtraCall > a.visExtraCallSite && a.visExtraCall < a.visExtraCallSite + 0x48);
    CHECK(memcmp(V + a.visPlatSetupRet - 6, slot31, 6) == 0 && a.visPlatSetupRet > a.visPlatSetup &&
          a.visPlatSetupRet < a.visPlatSetup + 0x98);
    {
        bool found = false;
        for (uintptr_t o = a.visPlatOverlay; o < a.visPlatOverlay + 0x30; ++o) found = found || memcmp(V + o, slot31, 6) == 0;
        CHECK(found);
    }
    CHECK(V[a.visHullSite] == 0xA8 && V[a.visHullSite + 2] == 0x0F && V[a.visHullSite + 3] == 0x84);
    {
        int32_t je = 0;
        memcpy(&je, V + a.visHullSite + 4, 4);
        CHECK(a.visHullSite + 8 + je == a.visHullRefresh);
        bool calls = false;
        for (uintptr_t o = a.visHullRefresh; o < a.visHullRefresh + 0x48; ++o) calls = calls || CallsTo(V, o, a.visObjMatrix);
        CHECK(calls);
    }
    CHECK(a.visHullSite > a.visHullFn && a.visHullSite < a.visHullFn + 0x80);
    CHECK(CallsTo(V, a.visMapAfterCall - 5, a.visSearchFn));
    CHECK(RipTo(V, a.visMapSite, 8, a.visGatePtr));
    CHECK(Slot(V, a.visSmrgVtbl, 43) == a.visEnforceMfd);
    CHECK(Slot(V, a.visGraphObjVtbl, 1) == a.visCollectThunk);
    CHECK(V[a.visCollectThunk] == 0xFF && V[a.visCollectThunk + 1] == 0x25 && RipTo(V, a.visCollectThunk + 2, 1, a.visCollectIat));
    CHECK(ImportAt(vis, a.visCollectIat).find("GraphicsVista.dll!?collectRenderables@GraphSceneObject@Graphics@@") == 0);
    CHECK(Slot(V, a.visRainVtbl, 0) == a.visRainSlot0 && Slot(V, a.visRainVtbl, 1) == a.visRainDraw);
    CHECK(Slot(V, a.visProvVtbl, 0) == a.visProvSlot0 && Slot(V, a.visProvVtbl, 1) == a.visProvCollect);
    CHECK(ImportAt(vis, a.visRainDrawIat) == "Effects2.dll!?draw@Rain@Effects@@QEAAXMMMAEBVVec3d@osg@@AEBVVec3f@4@AEBVMatrixf@4@2_N@Z");
    CHECK(RipTo(V, a.visRainDraw, 0xFB, a.visRainDrawIat));
    CHECK(a.visProvRainCall > a.visProvCollect && a.visProvSnowCall == a.visProvRainCall + 0x25 &&
          a.visProvTypes > a.visProvCollect && a.visProvBuild > a.visProvTypes && a.visProvSnow > a.visProvBuild);
    CHECK(RipTo(V, a.visProvBuild, 0x58, a.visRainVtbl));
    CHECK(RipTo(V, a.visMeteoCam, 0x3D, a.visMainCam + 0x60));   // the camera position (matrix row 3)
    CHECK(RipTo(V, a.visMapSite + 47, 7, a.visMapCam));            // lea rdx,[map camera] before the search call
    for (uintptr_t g : {a.visFrameTime, a.visFrameStep, a.visMainCam, a.visGatePtr, a.visSearchFlag, a.visDescSlots}) {
        bool used = false;   // some instruction of Visualizer reads it (the compat fingerprints hold three of each)
        const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(V + reinterpret_cast<const IMAGE_DOS_HEADER*>(V)->e_lfanew);
        used = RipTo(V, 0x1000, nt->OptionalHeader.SizeOfCode, g);
        CHECK(used);
    }
    // NGModel
    CHECK(Slot(N, a.ngLodsVtbl, 31) == a.ngParse);
    CHECK(Export(ng, "?ParseMT2@NGModelLodsMT@model@@UEAAXAEAVModelInstance@Graphics@@IPEAPEBUCollectionInfo@render@@QEB_NPEAPEAV?$vector@"
                     "PEAUISceneRenderable@render@@V?$allocator@PEAUISceneRenderable@render@@@ed@@@ed@@AEAUILightProbeSampler@6@AEBV?$wPosition3@M@@@Z") ==
          a.ngParse);
    CHECK(CallsTo(N, a.ngFetchCall, a.ngFetch));
    CHECK(a.ngFetchCall > a.ngFetchCallSite && a.ngFetchCall < a.ngFetchCallSite + 0x90);
    CHECK(a.ngParseParams > a.ngParse && a.ngParseWalk > a.ngParse && a.ngFetchCopy > a.ngFetch);
    // GraphicsCore
    CHECK(RipTo(G, Export(gc, "?registerRendererCallback@Graphics@@YAXPEAVRendererCallback@1@W4RendererCallbackEvent@1@H@Z"), 0x40,
                a.gcRegistry));
    CHECK(Export(gc, "?updateBuffers@ContextBase@GraphicsCore@@QEAAXH@Z") == a.gcUpdate);
    CHECK(Export(gc, "?setCloudVolumeTransform@ContextBase@GraphicsCore@@QEAAXAEBVVec3f@osg@@0@Z") == a.gcSetCloud);
    CHECK(RipTo(G, a.gcSetCloud, 0x20, a.gcIndex) && RipTo(G, a.gcSetCloud, 0x20, a.gcArray));
    CHECK(a.gcUpdEntry > a.gcUpdate && a.gcUpdOrigin > a.gcUpdEntry && a.gcUpdUpload > a.gcUpdOrigin);
    // SceneRenderer
    CHECK(CallsTo(S, a.srSnapCall, a.srSnapFn) && CallsTo(S, a.srFrameCall, a.srFrameFn));
    CHECK(CallsTo(S, a.srExtraViewRet - 5, a.srViewSetup));
    CHECK(a.srSnapCall > a.srSnapCallSite && a.srFrameCall > a.srFrameCallSite && a.srExtraViewRet > a.srExtraViewSite);
    // GraphicsVista
    CHECK(Export(gv, "?collectRenderables@GraphSceneObject@Graphics@@UEAAXIPEAPEBUCollectionInfo@render@@QEB_NPEAPEAV?$vector@"
                     "PEAUISceneRenderable@render@@V?$allocator@PEAUISceneRenderable@render@@@ed@@@ed@@AEAUILightProbeSampler@4@@Z") ==
          a.gvCollect);
    // enlight
    CHECK(Export(en, "??_7SplineRopeParsable@enlight@@6B@") == a.enRopeVtbl && Slot(E, a.enRopeVtbl, 1) == a.enRopeFn);
    CHECK(CallsTo(E, a.enRopeVisible + 0x10, a.enRopePoints) && CallsTo(E, a.enRopeShadow + 0x10, a.enRopePoints));
    CHECK(Slot(E, a.enFacadeVtbl, 12) == a.enGetOff && Slot(E, a.enFacadeVtbl, 13) == a.enGetScale);
    CHECK(Export(en, "?getCloudVolumeOffset@CloudsModule@render@@QEBA?AVVec3f@osg@@XZ") == a.enExpOff);
    CHECK(Export(en, "?getCloudVolumeScale@CloudsModule@render@@QEBA?AVVec3f@osg@@XZ") == a.enExpScale);
    CHECK(Export(en, "?clouds@enlight@@3AEAVClouds@1@EA") == a.enCloudsRef);
    CHECK(RipTo(E, a.enGetOff, 7, a.enImpl));
    CHECK(a.enRayPick > a.enRayPickSite && a.enRayPick < a.enRayPickSite + 0x40 && E[a.enRayPick] == 0x4C && E[a.enRayPick + 1] == 0x8D);
    // SpaceRenderer, Effects2, Transport, edObjects
    CHECK(Slot(P, a.spBodiesVtbl, 1) == a.spRender);
    CHECK(Export(sp, "?draw@StarMaterial@Graphics@@QEAAXAEBUStarObject@2@@Z") == a.spStarDraw);
    CHECK(CallsTo(P, a.spCallStars, a.spStarDraw) && CallsTo(P, a.spCallLayer, a.spStarDraw));
    CHECK(Export(fx, "?draw@Rain@Effects@@QEAAXMMMAEBVVec3d@osg@@AEBVVec3f@4@AEBVMatrixf@4@2_N@Z") == a.fxRainDraw);
    CHECK(CallsTo(reinterpret_cast<const unsigned char*>(fx), a.fxRainDraw + 0x36, a.fxUpdate));
    CHECK(Export(tr, "?Position@woShip@@UEAAAEBV?$wPosition3@M@@N@Z") == a.trShipPosition);
    CHECK(Export(ed, "?getObjectPosition@viObjectShape@@UEBA?AVMatrixd@osg@@XZ") == a.edShapePosition);
    // The function starts the patches check before they copy them (extra_cams.cpp, ship_trace.cpp, own_canopy.cpp).
    const unsigned char dtor[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20};
    CHECK(memcmp(V + a.visDescDtor, dtor, sizeof(dtor)) == 0);
    const unsigned char mat[] = {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48, 0x89, 0x70, 0x10, 0x48, 0x89, 0x78, 0x18};
    CHECK(memcmp(V + a.visObjMatrix, mat, sizeof(mat)) == 0);
    const unsigned char pos[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x55, 0x48, 0x8D, 0x6C, 0x24, 0xA9, 0x48, 0x81, 0xEC, 0x00, 0x01, 0x00, 0x00};
    CHECK(memcmp(reinterpret_cast<const unsigned char*>(tr) + a.trShipPosition, pos, sizeof(pos)) == 0);
    const unsigned char shape[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8B, 0x41, 0xB8, 0x48, 0x8D, 0x59, 0x88};
    CHECK(memcmp(reinterpret_cast<const unsigned char*>(ed) + a.edShapePosition, shape, sizeof(shape)) == 0);
    const unsigned char parse[] = {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57};
    const unsigned char fetch[] = {0x40, 0x56, 0x41, 0x54, 0x41, 0x55, 0x48, 0x83, 0xEC, 0x40};
    CHECK(memcmp(N + a.ngParse, parse, sizeof(parse)) == 0 && memcmp(N + a.ngFetch, fetch, sizeof(fetch)) == 0);
    printf("  %s: checked\n", b->version);
}

// The two code patches whose sites are checked with their displacements masked: installed and removed on the real
// Visualizer.dll, the bytes restored exactly.
void TestPatches() {
    printf("patches on Visualizer.dll:\n");
    HMODULE vis = GetModuleHandleW(L"Visualizer.dll");
    const DcsBuild* b = vis ? FindBuild(ModuleVersion(vis)) : nullptr;
    CHECK(b != nullptr);
    if (!b) return;
    CompatTestReset(b->version);
    CHECK(CompatOk());
    auto V = reinterpret_cast<unsigned char*>(vis);
    unsigned char mapBefore[16], hullBefore[16];
    memcpy(mapBefore, V + b->a.visMapSite, 16);
    memcpy(hullBefore, V + b->a.visHullSite, 16);
    for (int mission = 0; mission < 2; ++mission) {
        std::string why = MapObjectsInstall();
        printf("  map objects: %s\n", why.empty() ? "ok" : why.c_str());
        CHECK(why.empty() && V[b->a.visMapSite] == 0xE9 && memcmp(V + b->a.visMapSite + 8, mapBefore + 8, 8) == 0);
        why = HullRefreshInstall();
        printf("  hull refresh: %s\n", why.empty() ? "ok" : why.c_str());
        CHECK(why.empty() && V[b->a.visHullSite] == 0xE9 && memcmp(V + b->a.visHullSite + 8, hullBefore + 8, 8) == 0);
        MapObjectsRemove();
        HullRefreshRemove();
        CHECK(memcmp(V + b->a.visMapSite, mapBefore, 16) == 0 && memcmp(V + b->a.visHullSite, hullBefore, 16) == 0);
    }
    // Another build's addresses on this DLL: refused, nothing written.
    int n = 0;
    const DcsBuild* all = DcsBuilds(&n);
    for (int i = 0; i < n; ++i) {
        if (&all[i] == b) continue;
        // A patch whose addresses are the same in the other build is the same code, so it installs (2.9.34 moved the
        // map object search but not the hull refresh).
        const bool sameMap = all[i].a.visMapSite == b->a.visMapSite && all[i].a.visGatePtr == b->a.visGatePtr;
        const bool sameHull = all[i].a.visHullSite == b->a.visHullSite && all[i].a.visHullRefresh == b->a.visHullRefresh;
        if (sameMap && sameHull) continue;
        CompatTestReset(all[i].version);
        CompatCheck();
        if (!sameMap) {
            const std::string why = MapObjectsInstall();
            printf("  map objects with %s's addresses: %s\n", all[i].version, why.c_str());
            CHECK(!why.empty() && memcmp(V + b->a.visMapSite, mapBefore, 16) == 0);
        }
        if (!sameHull) {
            const std::string hw = HullRefreshInstall();
            printf("  hull refresh with %s's addresses: %s\n", all[i].version, hw.c_str());
            CHECK(!hw.empty() && memcmp(V + b->a.visHullSite, hullBefore, 16) == 0);
        }
    }
    CompatTestReset(b->version);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    TestTable();
    const std::wstring dcs = argc > 1 ? argv[1] : L"C:\\Program Files\\Eagle Dynamics\\DCS World";
    TestInstall(dcs);
    TestAddresses(dcs);
    TestPatches();
    if (g_fail) {
        printf("compat_test: %d FAILED\n", g_fail);
        return 1;
    }
    printf("compat_test: all passed\n");
    return 0;
}
