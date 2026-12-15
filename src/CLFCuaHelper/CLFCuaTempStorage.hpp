// CLFCuaTempStorage.hpp — CUA helper 截图私有临时目录/安全落盘/清理（设计 §6.3；C-low）
// Windows-only 新切片。默认根 %LOCALAPPDATA%\CLFCode\cua，测试可注入独立根。
// 尚未实现：启动 GC 旧进程目录、owner marker、全路径规范化前缀完整矩阵、helper.exe 接线。

#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace CLF::CLFCua {

class CLFCuaTempStorage {
public:
    // 仅单个安全文件名叶子：非空≤128，拒绝 . ..、路径分隔符、冒号/通配/控制字符。
    static bool isSafeLeafName(std::wstring_view name);
    static std::wstring generateNonce();          // 系统 CSPRNG 16字节→32 hex
    static std::wstring defaultRoot();             // %LOCALAPPDATA%\CLFCode\cua

    // 创建 baseRoot\<pid>-<nonce>（必须不存在）；最终目录校验非 reparse point。
    static bool createPrivateDir(const std::wstring& baseRoot, std::uint32_t pid,
                                 const std::wstring& nonce, std::wstring& outDir,
                                 DWORD* lastError = nullptr);

    // 仅向已存在、绝对、非 reparse 的私有目录写入一个安全叶子；CREATE_NEW 不覆盖。
    // 使用 OPEN_REPARSE_POINT 打开最终文件，失败/短写时删除半成品。
    static bool writeNewFile(const std::wstring& privateDir, const std::wstring& leafName,
                             const std::vector<std::uint8_t>& bytes, std::wstring& outPath,
                             DWORD* lastError = nullptr);

    // 仅清理该目录下直接普通文件（跳过子目录/重解析点），不递归；空目录后 RemoveDirectory。
    // 失败返回 false（lastError），不越界删除其他路径。
    static bool cleanupDirectory(const std::wstring& privateDir, DWORD* lastError = nullptr);
};

} // namespace CLF::CLFCua
#endif
