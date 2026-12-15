// CLFCuaTempStorage.hpp — CUA helper 截图私有临时目录/安全落盘/清理（设计 §6.3；C-low）
// Windows-only 新切片。默认根 %LOCALAPPDATA%\CLFCode\cua，测试可注入独立根。
// 已实现最小启动 GC：仅删除 owner marker 与目录名 pid-nonce 精确匹配、PID 确认不存在
// 的直属目录；当前/存活或不可判定 PID 保留。尚未实现活跃文件锁、全路径规范化前缀完整矩阵、helper.exe 接线。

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

    // 启动 GC：只扫描 baseRoot 直属的 pid-nonce 目录（非 reparse），要求 owner marker
    // 内容严格匹配 "CLFCode-CUA-1\n<pid>\n<nonce>\n"；pid==currentPid 或进程仍可打开→保留；
    // 仅 OpenProcess 明确 ERROR_INVALID_PARAMETER（不存在）才尝试 cleanupDirectory。
    // 不跟随重解析点、不递归、不删除非匹配/不可判定目录；removedCount 为成功清理数。
    static bool cleanupOrphans(const std::wstring& baseRoot, std::uint32_t currentPid,
                               std::size_t& removedCount, DWORD* lastError = nullptr);
};

} // namespace CLF::CLFCua
#endif
