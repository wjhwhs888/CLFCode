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
};

int main() {}
