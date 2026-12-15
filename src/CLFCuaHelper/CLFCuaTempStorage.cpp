// CLFCuaTempStorage.cpp — CUA 临时目录/私有文件落盘（真实 Windows 文件 API）

#include "CLFCuaHelper/CLFCuaTempStorage.hpp"

#ifdef _WIN32
#include <bcrypt.h>
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <random>
#include <system_error>

namespace CLF::CLFCua {

namespace {
void setError(DWORD* out, DWORD value) { if (out) *out = value; }
std::string narrowAscii(const std::wstring& value) {
    std::string out;
    out.reserve(value.size());
    for (wchar_t c : value) out.push_back(static_cast<char>(c));
    return out;
}

// 逐级验证绝对盘符路径：每一级都必须是真实目录且非重解析点（不跟随 junction/symlink）。
// requireExisting=false 用于创建前：遇到第一个不存在的尾部组件即停（更深的必然不存在）。
bool pathIsSafeDirectory(const std::wstring& path, bool requireExisting) {
    if (path.empty()) return false;
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetFullPathNameW(path.c_str(), static_cast<DWORD>(buffer.size()),
                                          buffer.data(), nullptr);
    if (length == 0 || length >= buffer.size()) return false;
    std::wstring full(buffer.data(), length);
    while (full.size() > 3 && (full.back() == L'\\' || full.back() == L'/')) full.pop_back();
    if (full.size() < 3 || full[1] != L':' || full[2] != L'\\') return false;
    std::size_t start = 3;
    for (;;) {
        const std::size_t next = full.find(L'\\', start);
        const std::wstring prefix = next == std::wstring::npos ? full : full.substr(0, next);
        const DWORD attrs = GetFileAttributesW(prefix.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) return !requireExisting;
        if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        if (next == std::wstring::npos) break;
        start = next + 1;
        if (start >= full.size()) break;
    }
    return true;
}
}

bool CLFCuaTempStorage::isSafeLeafName(std::wstring_view name) {
    if (name.empty() || name.size() > 128 || name == L"." || name == L"..") return false;
    for (wchar_t ch : name) {
        if (ch < 0x20 || ch == L'/' || ch == L'\\' || ch == L':' || ch == L'*' ||
            ch == L'?' || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|') return false;
    }
    return true;
}

std::wstring CLFCuaTempStorage::generateNonce() {
    unsigned char bytes[16]{};
    if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        // 极少数系统 RNG 失败：调用方仍应把无法生成的 nonce 视为失败；这里用高熵备用。
        std::random_device rd;
        for (auto& b : bytes) b = static_cast<unsigned char>(rd());
    }
    static const wchar_t* hex = L"0123456789abcdef";
    std::wstring out;
    out.reserve(32);
    for (auto b : bytes) { out.push_back(hex[b >> 4]); out.push_back(hex[b & 0x0F]); }
    return out;
}

std::wstring CLFCuaTempStorage::defaultRoot() {
    wchar_t buffer[MAX_PATH]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return std::wstring(buffer) + L"\\CLFCode\\cua";
}

bool CLFCuaTempStorage::createPrivateDir(const std::wstring& baseRoot, std::uint32_t pid,
                                         const std::wstring& nonce, std::wstring& outDir,
                                         DWORD* lastError) {
    if (baseRoot.empty() || pid == 0 || !isSafeLeafName(nonce)) {
        setError(lastError, ERROR_INVALID_PARAMETER);
        return false;
    }
    if (!pathIsSafeDirectory(baseRoot, false)) {
        setError(lastError, ERROR_CANT_ACCESS_FILE);
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(baseRoot, ec);
    if (ec) { setError(lastError, static_cast<DWORD>(ec.value())); return false; }
    if (!pathIsSafeDirectory(baseRoot, true)) {
        setError(lastError, ERROR_CANT_ACCESS_FILE);
        return false;
    }
    const std::wstring dir = baseRoot + L"\\" + std::to_wstring(pid) + L"-" + nonce;
    if (!CreateDirectoryW(dir.c_str(), nullptr)) {
        setError(lastError, GetLastError());
        return false;
    }
    const DWORD attrs = GetFileAttributesW(dir.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
        (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        setError(lastError, attrs == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_CANT_ACCESS_FILE);
        RemoveDirectoryW(dir.c_str());
        return false;
    }
    const std::string markerText = "CLFCode-CUA-1\n" + std::to_string(pid) + "\n" +
                                   narrowAscii(nonce) + "\n";
    std::vector<std::uint8_t> marker(markerText.begin(), markerText.end());
    std::wstring markerPath;
    DWORD markerError = 0;
    if (!writeNewFile(dir, L".clf-cua-owner", marker, markerPath, &markerError)) {
        RemoveDirectoryW(dir.c_str());
        setError(lastError, markerError);
        return false;
    }
    outDir = dir;
    setError(lastError, 0);
    return true;
}

bool CLFCuaTempStorage::writeNewFile(const std::wstring& privateDir, const std::wstring& leafName,
                                     const std::vector<std::uint8_t>& bytes, std::wstring& outPath,
                                     DWORD* lastError) {
    if (privateDir.empty() || !isSafeLeafName(leafName) ||
        !std::filesystem::path(privateDir).is_absolute()) {
        setError(lastError, ERROR_INVALID_PARAMETER);
        return false;
    }
    if (!pathIsSafeDirectory(privateDir, true)) {
        setError(lastError, ERROR_CANT_ACCESS_FILE);
        return false;
    }
    const std::wstring finalPath = privateDir + L"\\" + leafName;
    HANDLE file = CreateFileW(finalPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        setError(lastError, GetLastError());
        return false;
    }
    const DWORD fileAttrs = GetFileAttributesW(finalPath.c_str());
    if (fileAttrs == INVALID_FILE_ATTRIBUTES || (fileAttrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        setError(lastError, ERROR_CANT_ACCESS_FILE);
        CloseHandle(file); DeleteFileW(finalPath.c_str());
        return false;
    }
    bool ok = true;
    DWORD savedError = 0;
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const DWORD chunk = static_cast<DWORD>((std::min)(static_cast<std::size_t>(1u << 20),
                                                          bytes.size() - offset));
        DWORD written = 0;
        if (!WriteFile(file, bytes.data() + offset, chunk, &written, nullptr) ||
            written == 0 || written > chunk) {
            savedError = GetLastError();
            ok = false;
            break;
        }
        offset += written;
    }
    if (ok && !FlushFileBuffers(file)) { savedError = GetLastError(); ok = false; }
    CloseHandle(file);
    if (!ok) { DeleteFileW(finalPath.c_str()); setError(lastError, savedError); return false; }
    outPath = finalPath;
    setError(lastError, 0);
    return true;
}

bool CLFCuaTempStorage::cleanupDirectory(const std::wstring& privateDir, DWORD* lastError) {
    if (privateDir.empty() || !std::filesystem::path(privateDir).is_absolute()) {
        setError(lastError, ERROR_INVALID_PARAMETER);
        return false;
    }
    if (!pathIsSafeDirectory(privateDir, true)) {
        setError(lastError, ERROR_CANT_ACCESS_FILE);
        return false;
    }
    WIN32_FIND_DATAW data{};
    const std::wstring pattern = privateDir + L"\\*";
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) {
        setError(lastError, GetLastError());
        return false;
    }
    bool ok = true;
    DWORD savedError = 0;
    do {
        if (std::wcscmp(data.cFileName, L".") == 0 || std::wcscmp(data.cFileName, L"..") == 0)
            continue;
        if (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            continue;   // 不递归/不跟随重解析点
        const std::wstring leaf = privateDir + L"\\" + data.cFileName;
        if (!DeleteFileW(leaf.c_str())) { savedError = GetLastError(); ok = false; break; }
    } while (FindNextFileW(find, &data));
    const DWORD findError = GetLastError();
    FindClose(find);
    if (ok && findError != ERROR_NO_MORE_FILES) { savedError = findError; ok = false; }
    if (ok && !RemoveDirectoryW(privateDir.c_str())) { savedError = GetLastError(); ok = false; }
    setError(lastError, ok ? 0 : savedError);
    return ok;
}

bool CLFCuaTempStorage::cleanupOrphans(const std::wstring& baseRoot, std::uint32_t currentPid,
                                       std::size_t& removedCount, DWORD* lastError) {
    removedCount = 0;
    if (baseRoot.empty() || !std::filesystem::path(baseRoot).is_absolute()) {
        setError(lastError, ERROR_INVALID_PARAMETER);
        return false;
    }
    if (!pathIsSafeDirectory(baseRoot, true)) {
        setError(lastError, ERROR_CANT_ACCESS_FILE);
        return false;
    }
    WIN32_FIND_DATAW data{};
    const std::wstring pattern = baseRoot + L"\\*";
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) { setError(lastError, GetLastError()); return false; }
    bool ok = true;
    DWORD savedError = 0;
    do {
        if (std::wcscmp(data.cFileName, L".") == 0 || std::wcscmp(data.cFileName, L"..") == 0)
            continue;
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const std::wstring name = data.cFileName;
        const auto dash = name.find(L'-');
        if (dash == std::wstring::npos || dash == 0 || dash + 1 >= name.size()) continue;
        const std::wstring pidText = name.substr(0, dash);
        const std::wstring nonce = name.substr(dash + 1);
        bool digits = true;
        for (wchar_t c : pidText) if (c < L'0' || c > L'9') { digits = false; break; }
        if (!digits || !isSafeLeafName(nonce)) continue;
        wchar_t* end = nullptr;
        const unsigned long parsed = std::wcstoul(pidText.c_str(), &end, 10);
        if (end == nullptr || *end != L'\0' || parsed == 0 || parsed > 0xFFFFFFFFul) continue;
        const auto pid = static_cast<std::uint32_t>(parsed);
        if (pid == currentPid) continue;   // 当前进程的私有目录绝不清
        HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        bool definitelyGone = false;
        if (process != nullptr) {
            const DWORD wait = WaitForSingleObject(process, 0);
            CloseHandle(process);
            if (wait != WAIT_OBJECT_0) continue;   // 仍活跃/不可确认退出 → 保留
            definitelyGone = true;
        } else {
            const DWORD pe = GetLastError();
            if (pe == ERROR_INVALID_PARAMETER) definitelyGone = true;
            else continue;                          // ACCESS_DENIED 等不可判定 → 保守保留
        }
        if (!definitelyGone) continue;
        const std::wstring dir = baseRoot + L"\\" + name;
        const std::wstring markerPath = dir + L"\\.clf-cua-owner";
        HANDLE marker = CreateFileW(markerPath.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (marker == INVALID_HANDLE_VALUE) continue;   // 无 owner marker → 非自己的目录，不碰
        const DWORD markerAttrs = GetFileAttributesW(markerPath.c_str());
        if (markerAttrs == INVALID_FILE_ATTRIBUTES || (markerAttrs & FILE_ATTRIBUTE_DIRECTORY) ||
            (markerAttrs & FILE_ATTRIBUTE_REPARSE_POINT)) { CloseHandle(marker); continue; }
        char buffer[256]{};
        DWORD got = 0;
        const BOOL read = ReadFile(marker, buffer, sizeof(buffer) - 1, &got, nullptr);
        CloseHandle(marker);
        if (!read || got >= 250) continue;
        const std::string expected = "CLFCode-CUA-1\n" + std::to_string(pid) + "\n" +
                                     narrowAscii(nonce) + "\n";
        if (std::string(buffer, got) != expected) continue;   // marker 不精确匹配 → 不碰
        DWORD cleanError = 0;
        if (cleanupDirectory(dir, &cleanError)) ++removedCount;
        else { ok = false; savedError = cleanError; }
    } while (FindNextFileW(find, &data));
    const DWORD findError = GetLastError();
    FindClose(find);
    if (ok && findError != ERROR_NO_MORE_FILES) { savedError = findError; ok = false; }
    setError(lastError, ok ? 0 : savedError);
    return ok;
}

} // namespace CLF::CLFCua
#endif
