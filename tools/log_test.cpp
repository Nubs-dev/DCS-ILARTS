// Offline test of the session log files (src/common.cpp; no DCS):
//  1. the first OpenLog names the log "ILARTS <date> <time>.log" in %LOCALAPPDATA%\ILARTS, and the same process keeps
//     writing to that file across close / open;
//  2. with 35 older session logs (and an old ILARTS.log and an unrelated file) in the folder, only the 30 newest
//     session logs are left, the one in use among them; the other files are untouched;
//  3. a log over 5 MB is continued in a new file at the next open.
//
//   log_test.exe <empty scratch folder>      (it becomes LOCALAPPDATA for this process)
#include "../src/common.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace lsodiag;

int g_fail = 0;
void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fail;
}

bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

void Touch(const std::wstring& p, size_t bytes = 1) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<char> buf(bytes, 'x');
    DWORD w = 0;
    WriteFile(h, buf.data(), static_cast<DWORD>(buf.size()), &w, nullptr);
    CloseHandle(h);
}

std::vector<std::wstring> SessionLogs(const std::wstring& dir) {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\ILARTS ????-??-?? ??-??-??*.log").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do out.push_back(fd.cFileName);
    while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: log_test.exe <empty scratch folder>\n");
        return 2;
    }
    wchar_t root[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, root, MAX_PATH);
    SetEnvironmentVariableW(L"LOCALAPPDATA", root);
    const std::wstring dir = std::wstring(root) + L"\\ILARTS";
    CreateDirectoryW(dir.c_str(), nullptr);
    // older session logs (2025), a pre-1.2.0 log and something else
    for (int i = 0; i < 35; ++i) {
        wchar_t n[64];
        swprintf_s(n, L"\\ILARTS 2025-01-%02d 10-00-00.log", i + 1 > 28 ? 28 : i + 1);
        if (i >= 28) swprintf_s(n, L"\\ILARTS 2025-02-%02d 10-00-00.log", i - 27);
        Touch(dir + n);
    }
    Touch(dir + L"\\ILARTS.log");
    Touch(dir + L"\\hdgtrace.log");

    Check(OpenLog(), "1. OpenLog");
    Log("first line");
    const std::wstring first = LogPath();
    std::wprintf(L"     log: %s\n", first.c_str());
    const size_t slash = first.find_last_of(L'\\');
    const std::wstring name = first.substr(slash + 1);
    Check(first.substr(0, slash) == dir, "1. in %LOCALAPPDATA%\\ILARTS");
    Check(name.size() == wcslen(L"ILARTS 2026-11-29 18-25-08.log") && name.rfind(L"ILARTS 20", 0) == 0 && name[17] == L' ' &&
              name.substr(name.size() - 4) == L".log",
          "1. named ILARTS <date> <time>.log");
    CloseLog();
    Check(OpenLog(), "1. OpenLog again");
    Log("second line");
    Check(LogPath() == first, "1. same file across close / open");
    CloseLog();

    const auto logs = SessionLogs(dir);
    bool inUse = false;
    for (const auto& n : logs) inUse |= dir + L"\\" + n == first;
    Check(logs.size() == 30, "2. 30 session logs kept");
    Check(inUse, "2. the log in use kept");
    Check(!Exists(dir + L"\\ILARTS 2025-01-01 10-00-00.log") && !Exists(dir + L"\\ILARTS 2025-01-06 10-00-00.log"),
          "2. the oldest deleted");
    Check(Exists(dir + L"\\ILARTS 2025-02-07 10-00-00.log"), "2. a newer one kept");
    Check(Exists(dir + L"\\ILARTS.log") && Exists(dir + L"\\hdgtrace.log"), "2. other files untouched");

    // 3. over 5 MB: the next open continues in a new file
    Touch(first, 5 * 1024 * 1024 + 10);
    Sleep(1100);  // a new second, so a new name
    Check(OpenLog(), "3. OpenLog after 5 MB");
    Log("after rotation");
    Check(LogPath() != first && Exists(LogPath()), "3. continued in a new file");
    CloseLog();

    std::printf("%d failure(s)\n", g_fail);
    return g_fail;
}
