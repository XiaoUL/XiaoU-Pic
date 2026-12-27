// XiaoU Pic — 文件关联（全部写在 HKCU，不需要管理员）
#include "pic.hpp"

#include <shlobj.h>
#include <algorithm>
#include <cstdio>
#include <ctime>

namespace pic {

static const wchar_t* kProgId = L"XiaoUPic.Image";
static const wchar_t* kExtList[] = {L".png",  L".apng", L".jpg",  L".jpeg", L".jpe", L".jfif",
                                    L".gif",  L".bmp",  L".dib",  L".ico",  L".cur", L".tif",
                                    L".tiff", L".webp", L".heic", L".heif", L".avif", L".jxl",
                                    L".psd",  L".svg",  L".wmf",  L".emf",  L".tga", L".dds",
                                    nullptr};

static std::wstring self_exe() {
    wchar_t buf[4096]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, 4096);
    return std::wstring(buf, n);
}

static std::wstring self_exe_name() {
    std::wstring p = self_exe();
    size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? p : p.substr(slash + 1);
}

static std::wstring app_data_dir() {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p)) && p) {
        out = p;
        CoTaskMemFree(p);
        out += L"\\XiaoU Pic";
        CreateDirectoryW(out.c_str(), nullptr);
    }
    return out;
}

static std::string to_utf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

static bool set_str(HKEY root, const std::wstring& sub, const wchar_t* name,
                    const wchar_t* value) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) !=
        ERROR_SUCCESS)
        return false;
    LONG r = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)value,
                            (DWORD)((wcslen(value) + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

static bool get_str(HKEY root, const std::wstring& sub, const wchar_t* name,
                    std::wstring* out) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    wchar_t buf[2048]{};
    DWORD type = 0, size = sizeof(buf);
    LONG r = RegQueryValueExW(k, name, nullptr, &type, (BYTE*)buf, &size);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return false;
    buf[(sizeof(buf) / sizeof(wchar_t)) - 1] = 0;
    if (out) *out = buf;
    return true;
}

static bool del_tree(HKEY root, const std::wstring& sub) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ | KEY_WRITE, &k) != ERROR_SUCCESS)
        return false;
    for (;;) {
        wchar_t name[512]{};
        DWORD len = 512;
        if (RegEnumKeyExW(k, 0, name, &len, nullptr, nullptr, nullptr, nullptr) !=
            ERROR_SUCCESS)
            break;
        RegDeleteTreeW(k, name);
    }
    RegCloseKey(k);
    return RegDeleteKeyW(root, sub.c_str()) == ERROR_SUCCESS;
}

// HKCU\...\Explorer\FileExts\.png\UserChoice 才是真正生效的默认程序记录。
// 它指向的程序被卸载后，资源管理器双击就是「什么都不发生」。
static std::wstring userchoice_key(const std::wstring& ext) {
    return L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" + ext +
           L"\\UserChoice";
}

static bool progid_is_broken(const std::wstring& progid) {
    std::wstring cmd;
    bool found = false;
    std::wstring rel = progid + L"\\shell\\open\\command";
    if (get_str(HKEY_CURRENT_USER, L"Software\\Classes\\" + rel, nullptr, &cmd)) found = true;
    else if (get_str(HKEY_CLASSES_ROOT, rel, nullptr, &cmd)) found = true;
    if (!found || cmd.empty()) return true;

    std::wstring exe;
    if (!cmd.empty() && cmd[0] == L'"') {
        size_t end = cmd.find(L'"', 1);
        exe = cmd.substr(1, end == std::wstring::npos ? std::wstring::npos : end - 1);
    } else {
        exe = cmd.substr(0, cmd.find(L' '));
    }
    if (exe.empty()) return true;
    if (exe.find(L'%') != std::wstring::npos) return false;  // env path, assume fine
    return GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES;
}

bool assoc_is_installed() {
    std::wstring cmd;
    if (!get_str(HKEY_CURRENT_USER,
                 L"Software\\Classes\\" + std::wstring(kProgId) + L"\\shell\\open\\command",
                 nullptr, &cmd))
        return false;
    std::wstring exe = self_exe();
    for (auto& c : exe) c = (wchar_t)towlower(c);
    for (auto& c : cmd) c = (wchar_t)towlower(c);
    return cmd.find(exe) != std::wstring::npos;
}

bool remove_assoc(std::wstring* report) {
    del_tree(HKEY_CURRENT_USER, std::wstring(L"Software\\Classes\\") + kProgId);
    del_tree(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\" + self_exe_name());
    del_tree(HKEY_CURRENT_USER,
             L"Software\\Classes\\SystemFileAssociations\\image\\shell\\XiaoUPic");
    int cleared = 0;
    for (int i = 0; kExtList[i]; ++i) {
        std::wstring ext = kExtList[i];
        std::wstring sub = L"Software\\Classes\\" + ext;
        std::wstring cur;
        if (get_str(HKEY_CURRENT_USER, sub, nullptr, &cur) && cur == kProgId) {
            HKEY kd = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, sub.c_str(), 0, KEY_WRITE, &kd) ==
                ERROR_SUCCESS) {
                RegDeleteValueW(kd, nullptr);
                RegCloseKey(kd);
            }
            ++cleared;
        }
        HKEY k = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, (sub + L"\\OpenWithProgids").c_str(), 0, KEY_WRITE,
                          &k) == ERROR_SUCCESS) {
            RegDeleteValueW(k, kProgId);
            RegCloseKey(k);
        }
        std::wstring uc;
        if (get_str(HKEY_CURRENT_USER, userchoice_key(ext), L"ProgId", &uc) && uc == kProgId)
            del_tree(HKEY_CURRENT_USER, userchoice_key(ext));
    }
    if (report) {
        wchar_t buf[256];
        swprintf(buf, 256, L"已取消关联：删除 ProgId 与 %d 个扩展名默认项。", cleared);
        *report = buf;
    }
    return true;
}

bool install_assoc(std::wstring* report, bool cleanup_broken) {
    const std::wstring exe = self_exe();
    const std::wstring cmdline = L"\"" + exe + L"\" \"%1\"";
    int ok = 0, cleaned = 0;
    std::wstring cleanedList;

    wchar_t stamp[64];
    time_t t = time(nullptr);
    struct tm tmv;
    localtime_s(&tmv, &t);
    swprintf(stamp, 64, L"assoc-backup-%04d%02d%02d-%02d%02d%02d.txt", tmv.tm_year + 1900,
             tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    std::wstring backupFile = app_data_dir() + L"\\" + stamp;
    FILE* bf = _wfopen(backupFile.c_str(), L"wb");
    if (bf) {
        std::string head = to_utf8(L"# 小U看图 关联修改前的备份 " + exe + L"\n");
        fwrite(head.data(), 1, head.size(), bf);
    }

    // 1. ProgId
    set_str(HKEY_CURRENT_USER, std::wstring(L"Software\\Classes\\") + kProgId, nullptr,
            L"图片文件（小U看图）");
    set_str(HKEY_CURRENT_USER, std::wstring(L"Software\\Classes\\") + kProgId,
            L"AppUserModelID", L"XiaoU.Pic");
    set_str(HKEY_CURRENT_USER,
            std::wstring(L"Software\\Classes\\") + kProgId + L"\\DefaultIcon", nullptr,
            (exe + L",0").c_str());
    if (set_str(HKEY_CURRENT_USER,
                std::wstring(L"Software\\Classes\\") + kProgId + L"\\shell\\open\\command",
                nullptr, cmdline.c_str()))
        ++ok;

    // 2. Applications\<exe>：让本程序出现在「打开方式」列表里
    const std::wstring appKey = L"Software\\Classes\\Applications\\" + self_exe_name();
    set_str(HKEY_CURRENT_USER, appKey, L"FriendlyAppName", L"小U看图");
    set_str(HKEY_CURRENT_USER, appKey, L"ApplicationName", L"小U看图");
    set_str(HKEY_CURRENT_USER, appKey + L"\\shell\\open\\command", nullptr, cmdline.c_str());
    set_str(HKEY_CURRENT_USER, appKey + L"\\shell\\edit\\command", nullptr,
            (L"\"" + exe + L"\" /edit \"%1\"").c_str());

    // 3. 图片文件右键菜单里加一项
    const std::wstring sfa =
        L"Software\\Classes\\SystemFileAssociations\\image\\shell\\XiaoUPic";
    set_str(HKEY_CURRENT_USER, sfa, nullptr, L"用 小U看图 打开");
    set_str(HKEY_CURRENT_USER, sfa, L"Icon", (exe + L",0").c_str());
    set_str(HKEY_CURRENT_USER, sfa + L"\\command", nullptr, cmdline.c_str());

    // 4. 每个扩展名
    for (int i = 0; kExtList[i]; ++i) {
        std::wstring ext = kExtList[i];
        std::wstring sub = L"Software\\Classes\\" + ext;
        std::wstring oldDefault, choice;
        bool had = get_str(HKEY_CURRENT_USER, sub, nullptr, &oldDefault);
        bool hadChoice = get_str(HKEY_CURRENT_USER, userchoice_key(ext), L"ProgId", &choice);

        set_str(HKEY_CURRENT_USER,
                L"Software\\Classes\\Applications\\" + self_exe_name() + L"\\SupportedTypes",
                ext.c_str(), L"");
        set_str(HKEY_CURRENT_USER, sub + L"\\OpenWithProgids", kProgId, L"");
        set_str(HKEY_CURRENT_USER, sub + L"\\OpenWithList\\a", nullptr, self_exe_name().c_str());
        set_str(HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" + ext +
                    L"\\OpenWithList\\a",
                nullptr, self_exe_name().c_str());
        set_str(HKEY_CURRENT_USER, sub, nullptr, kProgId);
        set_str(HKEY_CURRENT_USER, sub, L"PerceivedType", L"image");
        ++ok;

        if (cleanup_broken && hadChoice && !choice.empty() &&
            _wcsicmp(choice.c_str(), kProgId) != 0 && progid_is_broken(choice)) {
            if (bf) {
                std::string line = to_utf8(ext + L"\tUserChoice=" + choice + L"\t(失效)\n");
                fwrite(line.data(), 1, line.size(), bf);
            }
            if (RegDeleteKeyW(HKEY_CURRENT_USER, userchoice_key(ext).c_str()) ==
                ERROR_SUCCESS) {
                ++cleaned;
                cleanedList += ext + L" ";
            }
        }
        if (bf && had) {
            std::string line = to_utf8(ext + L"\t默认值=" + oldDefault + L"\n");
            fwrite(line.data(), 1, line.size(), bf);
        }
    }
    if (bf) fclose(bf);

    if (report) {
        wchar_t buf[512];
        swprintf(buf, 512, L"已登记 %d 个图片扩展名。", ok);
        *report = buf;
        if (cleaned) {
            *report += L"\n清理了 " + std::to_wstring(cleaned) + L" 个失效关联：" + cleanedList;
        }
        *report += L"\n备份文件：" + backupFile;
    }
    return ok > 0;
}

}  // namespace pic
