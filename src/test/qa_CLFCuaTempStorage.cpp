// qa_CLFCuaTempStorage.cpp — CUA 私有临时目录/安全落盘/有限清理（真实 Window 文件 API）

#include <boost/ut.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "CLFCuaHelper/CLFCuaTempStorage.hpp"

using namespace boost::ut;
using namespace CLF::CLFCua;

namespace {
bool createJunction(const std::filesystem::path& link, const std::filesystem::path& target) {
    std::wstring command = L"cmd.exe /c mklink /J \"" + link.wstring() + L"\" \"" +
                           target.wstring() + L"\" >NUL 2>&1";
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi))
        return false;
    const DWORD wait = WaitForSingleObject(pi.hProcess, 5000);
    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (wait != WAIT_OBJECT_0 || exitCode != 0) return false;
    const DWORD attrs = GetFileAttributesW(link.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) &&
           (attrs & FILE_ATTRIBUTE_REPARSE_POINT);
}
}

suite qa_CLFCuaTempStorage = [] {
    "安全叶子/生成 nonce/默认根：拒绝路径分隔.. 冒号通配控制字符与超长"_test = [] {
        expect(CLFCuaTempStorage::isSafeLeafName(L"shot.png"));
        expect(CLFCuaTempStorage::isSafeLeafName(L"a_b-1.2.png"));
        expect(!CLFCuaTempStorage::isSafeLeafName(L""));
        expect(!CLFCuaTempStorage::isSafeLeafName(L"."));
        expect(!CLFCuaTempStorage::isSafeLeafName(L".."));
        for (const wchar_t* bad : {L"../x.png", L"a\\b.png", L"a/b.png", L"C:foo.png",
                                   L"a*b.png", L"a?b.png", L"a|b.png", L"a\nb.png"}) {
            expect(!CLFCuaTempStorage::isSafeLeafName(bad));
        }
        expect(!CLFCuaTempStorage::isSafeLeafName(std::wstring(129, L'a')));
        expect(CLFCuaTempStorage::isSafeLeafName(std::wstring(128, L'a')));
        const std::wstring n1 = CLFCuaTempStorage::generateNonce();
        const std::wstring n2 = CLFCuaTempStorage::generateNonce();
        expect(n1.size() == 32u && n2.size() == 32u && n1 != n2);
        for (wchar_t c : n1) expect((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'));
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0) > 0) {
            const auto root = CLFCuaTempStorage::defaultRoot();
            expect(root.size() > 12u);
            expect(root.substr(root.size() - 12) == L"\\CLFCode\\cua");
        }
    };

    "createPrivateDir/writeNewFile：真实目录 pid-nonce；CREATE_NEW 不覆盖；内容读回；清理"_test = [] {
        namespace fs = std::filesystem;
        const fs::path testRoot = fs::temp_directory_path() /
            (L"clf_cua_storage_qa_" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(testRoot, ec);
        const fs::path base = testRoot / L"cua";
        std::wstring dir;
        DWORD err = 0;
        const auto nonce = CLFCuaTempStorage::generateNonce();
        expect(CLFCuaTempStorage::createPrivateDir(base.wstring(), GetCurrentProcessId(), nonce, dir, &err));
        expect(dir == (base / (std::to_wstring(GetCurrentProcessId()) + L"-" + nonce)).wstring());
        expect(fs::is_directory(dir));
        std::wstring again;
        expect(!CLFCuaTempStorage::createPrivateDir(base.wstring(), GetCurrentProcessId(), nonce, again, &err));
        expect(err == ERROR_ALREADY_EXISTS);
        expect(!CLFCuaTempStorage::createPrivateDir(base.wstring(), 0, nonce, again, &err));
        expect(!CLFCuaTempStorage::createPrivateDir(base.wstring(), 12, L"../bad", again, &err));

        std::wstring path;
        const std::vector<std::uint8_t> png{0x89, 'P', 'N', 'G', 0, 1, 2, 3};
        expect(CLFCuaTempStorage::writeNewFile(dir, L"shot-1.png", png, path, &err));
        expect(fs::exists(path) && fs::file_size(path) == png.size());
        std::vector<unsigned char> got;
        {
            std::ifstream in(fs::path(path), std::ios::binary);
            got.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }   // close before cleanup deletes the file
        expect(got.size() == png.size());
        expect(got == png);
        std::wstring overwritePath;
        expect(!CLFCuaTempStorage::writeNewFile(dir, L"shot-1.png", {9, 9, 9}, overwritePath, &err));
        expect(err == ERROR_FILE_EXISTS);
        expect(fs::file_size(path) == png.size());
        expect(!CLFCuaTempStorage::writeNewFile(dir, L"../escape.png", png, overwritePath, &err));
        expect(err == ERROR_INVALID_PARAMETER);
        expect(!CLFCuaTempStorage::writeNewFile(L"relative-dir", L"x.png", png, overwritePath, &err));
        expect(err == ERROR_INVALID_PARAMETER);

        // cleanup 不递归：存在子目录时删普通文件后 RemoveDirectory 失败并保留子目录。
        const fs::path child = fs::path(dir) / L"keep-subdir";
        fs::create_directory(child);
        expect(!CLFCuaTempStorage::cleanupDirectory(dir, &err));
        expect(err == ERROR_DIR_NOT_EMPTY);
        expect(!fs::exists(path));
        expect(fs::is_directory(child));
        fs::remove(child);
        expect(CLFCuaTempStorage::cleanupDirectory(dir, &err));
        expect(!fs::exists(dir));
        expect(!CLFCuaTempStorage::cleanupDirectory(L"relative-dir", &err));
        fs::remove_all(testRoot, ec);
    };

    "cleanupOrphans：只清 marker 精确匹配且 PID 已不存在的直属目录；当前PID/无marker/错marker保留"_test = [] {
        namespace fs = std::filesystem;
        const fs::path testRoot = fs::temp_directory_path() /
            (L"clf_cua_gc_qa_" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(testRoot, ec);
        const fs::path base = testRoot / L"cua";
        fs::create_directories(base);
        const std::wstring nonce = L"abcdef0123456789abcdef0123456789";
        const std::uint32_t orphanPid = 0x7FFFFF00u;
        std::wstring orphanDir;
        DWORD err = 0;
        expect(CLFCuaTempStorage::createPrivateDir(base.wstring(), orphanPid, nonce, orphanDir, &err));
        std::wstring orphanPng;
        expect(CLFCuaTempStorage::writeNewFile(orphanDir, L"orphan.png", {1, 2, 3}, orphanPng, &err));
        expect(fs::exists(orphanDir + L"\\.clf-cua-owner"));

        std::wstring aliveDir;
        expect(CLFCuaTempStorage::createPrivateDir(base.wstring(), GetCurrentProcessId(), nonce, aliveDir, &err));
        // 没有 owner marker 的同形目录：不是自己的目录，必须保留。
        const fs::path unmarked = base / L"424242-deadbeef";
        fs::create_directories(unmarked);
        {
            std::ofstream f(unmarked / L"precious.txt");
            f << "not ours";
        }
        // 有 marker 但内容与目录名不精确匹配：保留。
        const fs::path tampered = base / L"424243-badc0ffee";
        fs::create_directories(tampered);
        {
            std::ofstream f(tampered / L".clf-cua-owner");
            f << "CLFCode-CUA-1\n424242\nbadc0ffee\n";
            std::ofstream g(tampered / L"precious.txt");
            g << "not ours either";
        }
        std::size_t removed = 0;
        expect(CLFCuaTempStorage::cleanupOrphans(base.wstring(), GetCurrentProcessId(), removed, &err));
        expect(removed == 1u);
        expect(!fs::exists(orphanDir));
        expect(fs::is_directory(aliveDir) && fs::exists(aliveDir + L"\\.clf-cua-owner"));
        expect(fs::exists(unmarked / L"precious.txt"));
        expect(fs::exists(tampered / L"precious.txt"));
        expect(CLFCuaTempStorage::cleanupDirectory(aliveDir, &err));
        fs::remove_all(testRoot, ec);
    };

    "HT-05 reparse：直接junction/中间junction的baseRoot被逐级拒绝，不越界创建/写入"_test = [] {
        namespace fs = std::filesystem;
        const fs::path testRoot = fs::temp_directory_path() /
            (L"clf_cua_reparse_qa_" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(testRoot, ec);
        const fs::path target = testRoot / L"target";
        fs::create_directories(target);
        const fs::path link = testRoot / L"link";
        const fs::path alias = testRoot / L"alias";
        expect(createJunction(link, target));
        expect(createJunction(alias, target));

        const std::wstring nonce = L"abcdef0123456789abcdef0123456789";
        std::wstring dir;
        DWORD err = 0;
        // baseRoot 自身是 junction。
        expect(!CLFCuaTempStorage::createPrivateDir(link.wstring(), GetCurrentProcessId(), nonce, dir, &err));
        expect(err == ERROR_CANT_ACCESS_FILE);
        expect(!fs::exists(target / (std::to_wstring(GetCurrentProcessId()) + L"-" + nonce)));
        std::wstring path;
        const std::vector<std::uint8_t> data{1, 2, 3, 4};
        expect(!CLFCuaTempStorage::writeNewFile(link.wstring(), L"escape.png", data, path, &err));
        expect(!fs::exists(target / L"escape.png"));
        expect(!CLFCuaTempStorage::cleanupDirectory(link.wstring(), &err));
        std::size_t removed = 99;
        expect(!CLFCuaTempStorage::cleanupOrphans(link.wstring(), GetCurrentProcessId(), removed, &err));
        expect(removed == 0u);

        // baseRoot 的中间组件是 junction：alias\cua 看起来不存在，但创建前逐级检查必须拒绝。
        const fs::path aliasedBase = alias / L"cua";
        expect(!CLFCuaTempStorage::createPrivateDir(aliasedBase.wstring(), GetCurrentProcessId(), nonce, dir, &err));
        expect(err == ERROR_CANT_ACCESS_FILE);
        expect(!fs::exists(target / L"cua"));
        expect(!CLFCuaTempStorage::writeNewFile(aliasedBase.wstring(), L"escape2.png", data, path, &err));
        expect(!fs::exists(target / L"cua"));
        expect(!CLFCuaTempStorage::cleanupOrphans(aliasedBase.wstring(), GetCurrentProcessId(), removed, &err));
        expect(removed == 0u);

        // 同目录树下正常非重解析路径仍可创建并清理（不误拒）。
        const fs::path normalBase = testRoot / L"normal" / L"cua";
        expect(CLFCuaTempStorage::createPrivateDir(normalBase.wstring(), GetCurrentProcessId(),
                                                   nonce, dir, &err));
        expect(CLFCuaTempStorage::writeNewFile(dir, L"ok.png", data, path, &err));
        expect(CLFCuaTempStorage::cleanupDirectory(dir, &err));
        expect(!fs::exists(dir));

        // 只移除 junction 链接本身；target 仍在、未被越界写入。
        expect(RemoveDirectoryW(link.c_str()) != 0);
        expect(RemoveDirectoryW(alias.c_str()) != 0);
        expect(fs::is_directory(target));
        expect(fs::is_empty(target));
        fs::remove_all(testRoot, ec);
    };
};

int main() {}
