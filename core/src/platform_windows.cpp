// Windows implementation of the platform layer. SPDX-License-Identifier: MIT
#include "core.hpp"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mutex>

namespace tt {

static std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
static std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

bool fileInfo(const std::string& path, FileInfo& o) {
    HANDLE h = CreateFileW(wide(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION i;
    bool ok = GetFileInformationByHandle(h, &i) != 0;
    CloseHandle(h);
    if (!ok) return false;
    o.device = i.dwVolumeSerialNumber;
    o.inode = (uint64_t)i.nFileIndexHigh << 32 | i.nFileIndexLow;
    o.size = (int64_t)((uint64_t)i.nFileSizeHigh << 32 | i.nFileSizeLow);
    uint64_t t = (uint64_t)i.ftLastWriteTime.dwHighDateTime << 32 | i.ftLastWriteTime.dwLowDateTime;
    o.mtime = (int64_t)(t / 10000000ULL) - 11644473600LL;
    o.regular = !(i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    return true;
}

bool replaceFile(const std::string& from, const std::string& to, std::string& error) {
    if (ReplaceFileW(wide(to).c_str(), wide(from).c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr)) return true;
    error = "cannot replace the file (error " + std::to_string(GetLastError()) + ")";
    return false;
}

std::string findFfmpeg() {
    static const std::string found = [] {
        wchar_t buf[32768];
        DWORD n = GetEnvironmentVariableW(L"TWINTUNE_FFMPEG", buf, 32768);
        if (n && n < 32768 && GetFileAttributesW(buf) != INVALID_FILE_ATTRIBUTES) return narrow(std::wstring(buf, n));
        n = GetModuleFileNameW(nullptr, buf, 32768);
        std::wstring dir(buf, n);
        dir.resize(dir.find_last_of(L'\\') + 1);
        if (GetFileAttributesW((dir + L"ffmpeg.exe").c_str()) != INVALID_FILE_ATTRIBUTES) return narrow(dir + L"ffmpeg.exe");
        // PATH only: SearchPath would also look in the current directory.
        n = GetEnvironmentVariableW(L"PATH", buf, 32768);
        std::wstring path(buf, n);
        for (size_t p = 0; p < path.size();) {
            size_t e = path.find(L';', p);
            if (e == std::wstring::npos) e = path.size();
            std::wstring c = path.substr(p, e - p) + L"\\ffmpeg.exe";
            if (e > p && GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) return narrow(c);
            p = e + 1;
        }
        return std::string();
    }();
    return found;
}

static std::wstring quote(const std::wstring& a) {
    std::wstring o = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { slashes++; continue; }
        o.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        o += c;
    }
    o.append(slashes * 2, L'\\');
    return o + L"\"";
}

int runProcess(const std::vector<std::string>& argv, const std::function<bool(const uint8_t*, size_t)>& onOutput) {
    // Handles are inheritable only while a child is being created: one creation at a time.
    static std::mutex m;
    HANDLE r = nullptr, w = nullptr;
    PROCESS_INFORMATION pi{};
    {
        std::lock_guard<std::mutex> lock(m);
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        if (!CreatePipe(&r, &w, &sa, 1 << 16)) return -1;
        SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
        HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        STARTUPINFOW si{};
        si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = nul; si.hStdOutput = w; si.hStdError = nul;
        std::wstring cmd;
        for (auto& a : argv) { if (!cmd.empty()) cmd += L' '; cmd += quote(wide(a)); }
        BOOL ok = CreateProcessW(wide(argv[0]).c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        CloseHandle(w); CloseHandle(nul);
        if (!ok) { CloseHandle(r); return -1; }
    }
    std::vector<uint8_t> buf(1 << 16);
    DWORD n = 0;
    bool stopped = false;
    while (ReadFile(r, buf.data(), (DWORD)buf.size(), &n, nullptr) && n)
        if (onOutput && !onOutput(buf.data(), n)) { stopped = true; break; }
    CloseHandle(r);
    if (stopped) TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return stopped ? 0 : (int)code;
}

}  // namespace tt
