// Offline test of a section of the hook (deploy/Scripts/Hooks/ILARTS-hook.lua) in DCS's own Lua 5.1 (lua.dll from
// the DCS installation, nothing written; no DCS running). The test file names the section with two lines,
//   -- section-from: <the line the section starts with>
//   -- section-to: <the first line of the section's last function>   (the section ends with that function's "end")
// and has a line "--@SECTION" where the section goes: mocks before it, cases after it. The cases raise an error
// when one fails; the exit code is 0 only if the whole file ran.
//
//   hook_test.exe "<DCS World folder>" deploy\Scripts\Hooks\ILARTS-hook.lua tools\hook_wires_test.lua
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

using NewState = void* (*)();
using OpenLibs = void (*)(void*);
using LoadBuffer = int (*)(void*, const char*, size_t, const char*);
using PCall = int (*)(void*, int, int, int);
using ToLString = const char* (*)(void*, int, size_t*);

std::string Slurp(const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    std::string s = ss.str();
    std::string o;
    for (char c : s)
        if (c != '\r') o += c;
    return o;
}

std::string Directive(const std::string& test, const char* name) {
    const std::string key = std::string("-- ") + name + ": ";
    const size_t a = test.find(key);
    if (a == std::string::npos) return {};
    const size_t e = test.find('\n', a);
    return test.substr(a + key.size(), e - a - key.size());
}

int main(int argc, char** argv) {
    if (argc < 4) {
        std::printf("usage: hook_test.exe <DCS World folder> <ILARTS-hook.lua> <test.lua>\n");
        return 2;
    }
    const std::string hook = Slurp(argv[2]), test = Slurp(argv[3]);
    const std::string from = Directive(test, "section-from"), to = Directive(test, "section-to");
    const size_t a = from.empty() ? std::string::npos : hook.find(from);
    const size_t b = a == std::string::npos || to.empty() ? std::string::npos : hook.find(to, a);
    const size_t e = b == std::string::npos ? std::string::npos : hook.find("\nend\n", b);
    const size_t at = test.find("--@SECTION");
    if (e == std::string::npos || at == std::string::npos) {
        std::printf("FAIL the section or the --@SECTION line was not found\n");
        return 2;
    }
    const std::string script = test.substr(0, at) + hook.substr(a, e + 5 - a) + test.substr(at + 10);
    for (const char* bin : {"\\bin-mt\\lua.dll", "\\bin\\lua.dll"}) {
        const std::string dll = std::string(argv[1]) + bin;
        HMODULE m = LoadLibraryExA(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!m) continue;
        auto newState = reinterpret_cast<NewState>(GetProcAddress(m, "luaL_newstate"));
        auto openLibs = reinterpret_cast<OpenLibs>(GetProcAddress(m, "luaL_openlibs"));
        auto load = reinterpret_cast<LoadBuffer>(GetProcAddress(m, "luaL_loadbuffer"));
        auto pcall = reinterpret_cast<PCall>(GetProcAddress(m, "lua_pcall"));
        auto str = reinterpret_cast<ToLString>(GetProcAddress(m, "lua_tolstring"));
        if (!newState || !openLibs || !load || !pcall || !str) break;
        void* L = newState();
        openLibs(L);
        if (load(L, script.data(), script.size(), argv[3]) || pcall(L, 0, 0, 0)) {
            std::printf("FAIL %s\n", str(L, -1, nullptr));
            return 1;
        }
        return 0;
    }
    std::printf("FAIL no lua.dll in %s\\bin-mt or \\bin\n", argv[1]);
    return 2;
}
