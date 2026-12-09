// Offline test of the arresting wire state (src/wires.h, src/arresting_wires.cpp; no DCS):
//   1. WireState: a wire whose argument hides it (negative, or 1.0) is out; between 0 and 1 it is shown; two at once;
//   2. the watch: only Nimitz-class types, model names matched case-insensitively ("Nimitz_CVN_71");
//   3. WiresNote / WiresPoll: the mask and the values, and "none" once the carrier has not been parsed for 2 s.
//
//   wires_test.exe
#include "../src/arresting_wires.h"
#include "../src/wires.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace lsodiag {
void Log(const char* format, ...) {  // the DLL's log, to the console
    va_list a;
    va_start(a, format);
    std::printf("     log: ");
    std::vprintf(format, a);
    std::printf("\n");
    va_end(a);
}
}  // namespace lsodiag

int g_fail = 0;
void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fail;
}

int main() {
    using wires::WireState;
    {
        WireState w;
        const float shown[4] = {0, 0, 0, 0};
        Check(w.Update(shown) == 0, "1. all four shown: none out");
        const float c3[4] = {0, 0, 1.0f, 0};
        Check(w.Update(c3) == 4 && wires::FirstWire(w.Mask()) == 3, "1. wire 3 hidden with 1.0: wire 3");
        const float c2n[4] = {0, -1.0f, 0, 0};
        Check(w.Update(c2n) == 2, "1. wire 2 hidden with a negative value: wire 2");
        const float part[4] = {0.5f, 0.99f, 0.0f, 0.2f};
        Check(w.Update(part) == 0, "1. values between 0 and 1: shown");
        const float two[4] = {-0.3f, 0, 0, 1.0f};
        Check(w.Update(two) == 9, "1. wires 1 and 4 hidden together: both");
        Check(w.Update(shown) == 0, "1. shown again (back at the ready position): none");
    }
    {
        using namespace lsodiag;
        WiresWatch("Stennis");
        Check(!WiresModelMatches("Stennis") && !WiresModelMatches("Nimitz_CVN_71"), "2. not a Nimitz-class type: nothing watched");
        WiresWatch("CVN_71");
        Check(WiresModelMatches("Nimitz_CVN_71") && WiresModelMatches("NIMITZ_cvn_71.edm") && !WiresModelMatches("Nimitz_CVN_72") &&
                  !WiresModelMatches("fa-18c"),
              "2. CVN_71: Nimitz_CVN_71 matches, not CVN_72 or an aircraft");
        Check(WiresPoll() == "none", "3. not parsed yet: none");
        float args[200] = {};
        WiresNote(args, 200, "Nimitz_CVN_71");
        std::string s = WiresPoll();
        Check(s.rfind("0 ", 0) == 0 && s.find("Nimitz_CVN_71") != std::string::npos, ("3. parsed, at rest: " + s).c_str());
        args[142] = 1.0f;  // wire 2 hidden
        WiresNote(args, 200, "Nimitz_CVN_71");
        s = WiresPoll();
        Check(s.rfind("2 ", 0) == 0, ("3. wire 2 out: " + s).c_str());
        WiresNote(args, 140, "Nimitz_CVN_71");  // too short: ignored
        Sleep(2100);
        Check(WiresPoll() == "none", "3. not parsed for 2 s: none");
    }
    std::printf("%d failure(s)\n", g_fail);
    return g_fail;
}
