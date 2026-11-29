// The DCS builds this ILARTS supports, and every DCS address it uses in each (tools/dcs_builds.py generates the
// table). DCS moves code and data between builds; the code itself has so far stayed the same, so supporting a
// build is a new row of addresses (docs/DEVELOPMENT.md, "DCS compatibility check").
//
// The compatibility check (compat.h) picks the build at mission start: the one DCS.exe reports if it is in the
// table, else the newest one whose code fingerprints all match the running DCS. Addr() then gives its addresses.
// Every install path asks CompatOk() before it uses them. Addresses quoted as numbers in comments elsewhere in src/
// are 2.9.31.29434's unless a field of DcsAddrs is named.
#pragma once

#include <windows.h>

#include <cstdint>
#include <initializer_list>
#include <string>

namespace lsodiag {

#include "dcs_addrs.inc"  // struct DcsAddrs

struct DcsBuild {
    const char* version;
    DcsAddrs a;
};

// The supported builds, oldest first.
const DcsBuild* DcsBuilds(int* count);
const DcsBuild* FindBuild(const std::string& version);  // null when not supported
const DcsBuild* NewestBuild();
std::string SupportedBuilds();  // "2.9.31.29434, 2.9.32.30490"

// The build in use (the newest until the compatibility check picks one) and its addresses.
const DcsBuild& ActiveBuild();
const DcsAddrs& Addr();
void SelectBuild(const DcsBuild* b);  // the compatibility check; the offline tests (null = the newest)

// The file version of a loaded module ("2.9.32.30490"), "" if it has none.
std::string ModuleVersion(HMODULE m);

// "Visualizer+0x1912C1" (for messages): the module name without ".dll" and the RVA.
std::string At(const char* module, uintptr_t rva);

// The code at `at` equals `expected`, except the 4-byte displacements that start at the offsets in `rel`:
// RIP-relative operands and calls into other functions, which change whenever DCS moves code or data (the
// compatibility check compares those bytes exactly, per build). Reads through SafeRead.
bool CodeMatches(const void* at, const unsigned char* expected, size_t n, std::initializer_list<size_t> rel = {});

}  // namespace lsodiag
