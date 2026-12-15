// CLFCuaTempStorage.cpp — CUA 临时目录/私有文件落盘（真实 Windows 文件 API）

#include "CLFCuaHelper/CLFCuaTempStorage.hpp"

#ifdef _WIN32
#include <bcrypt.h>
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <random>
#include <system_error>

namespace CLF::CLFCua {

namespace {
void setError(DWORD* out, DWORD value) { if (out) *out = value; }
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
    std::error_code ec;
    std::filesystem::create_directories(baseRoot, ec);
    if (ec) { setError(lastError, static_cast<DWORD>(ec.value())); return false; }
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
    const DWORD dirAttrs = GetFileAttributesW(privateDir.c_str());
    if (dirAttrs == INVALID_FILE_ATTRIBUTES || !(dirAttrs & FILE_ATTRIBUTE_DIRECTORY) ||
        (dirAttrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        setError(lastError, dirAttrs == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_CANT_ACCESS_FILE);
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
    const DWORD attrs = GetFileAttributesW(privateDir.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
        (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        setError(lastError, attrs == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_CANT_ACCESS_FILE);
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

} // namespace CLF::CLFCua
#endif
