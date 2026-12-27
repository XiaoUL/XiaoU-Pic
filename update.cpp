// 小U 系列自更新实现：查 GitHub 最新 Release → 下载 exe → 自替换 → 重启。
#include "update.hpp"

#include <winhttp.h>

#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace upd {

const wchar_t* kVersion = L"1.1.0";

// ------------------------------------------------------------------ 小工具

static std::wstring json_str(const std::string& js, const char* key, size_t from = 0) {
    std::string pat = std::string("\"") + key + "\"";
    size_t p = js.find(pat, from);
    if (p == std::string::npos) return L"";
    p = js.find(':', p + pat.size());
    if (p == std::string::npos) return L"";
    p = js.find('"', p);
    if (p == std::string::npos) return L"";
    size_t q = p + 1;
    std::string out;
    while (q < js.size() && js[q] != '"') {
        if (js[q] == '\\' && q + 1 < js.size()) {
            char c = js[q + 1];
            if (c == 'n' || c == 'r' || c == 't') { out.push_back(' '); q += 2; continue; }
            if (c == 'u') {
                // \uXXXX：只处理 BMP，够用（版本号与 URL 都是 ASCII）
                if (q + 5 < js.size()) {
                    unsigned cp = (unsigned)strtoul(js.substr(q + 2, 4).c_str(), nullptr, 16);
                    if (cp < 0x80) out.push_back((char)cp);
                    else out += "?";
                    q += 6;
                    continue;
                }
            }
            out.push_back(c);
            q += 2;
            continue;
        }
        out.push_back(js[q++]);
    }
    int need = MultiByteToWideChar(CP_UTF8, 0, out.c_str(), (int)out.size(), nullptr, 0);
    std::wstring w(need, L'\0');
    if (need) MultiByteToWideChar(CP_UTF8, 0, out.c_str(), (int)out.size(), &w[0], need);
    return w;
}

static bool http_get(const std::wstring& url, std::string* body, HANDLE file,
                     std::wstring* err) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{}, path[2048]{};
    uc.lpszHostName = host; uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2047;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) {
        *err = L"更新地址无效";
        return false;
    }
    HINTERNET s = WinHttpOpen(L"XiaoU-Updater/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) {
        *err = L"无法初始化网络";
        return false;
    }
    WinHttpSetTimeouts(s, 8000, 8000, 12000, 30000);
    DWORD pol = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(s, WINHTTP_OPTION_REDIRECT_POLICY, &pol, sizeof(pol));
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    HINTERNET r = nullptr;
    bool ok = false;
    std::wstring pathOnly = path;
    if (c) {
        std::wstring p = pathOnly;
        if (p.empty()) p = L"/";
        r = WinHttpOpenRequest(c, L"GET", p.c_str(), nullptr, WINHTTP_NO_REFERER,
                               WINHTTP_DEFAULT_ACCEPT_TYPES,
                               (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0);
    }
    if (r) {
        WinHttpAddRequestHeaders(r, L"User-Agent: XiaoU-Updater\r\nAccept: application/json\r\n",
                                 (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD);
        if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0,
                               0, 0) &&
            WinHttpReceiveResponse(r, nullptr)) {
            DWORD code = 0, len = sizeof(code);
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
            if (code == 200) {
                DWORD avail = 0, got = 0;
                std::vector<char> buf(65536);
                bool wrote = true;
                while (WinHttpQueryDataAvailable(r, &avail) && avail > 0) {
                    DWORD want = avail > (DWORD)buf.size() ? (DWORD)buf.size() : avail;
                    if (!WinHttpReadData(r, buf.data(), want, &got) || got == 0) break;
                    if (file) {
                        DWORD w = 0;
                        if (!WriteFile(file, buf.data(), got, &w, nullptr) || w != got) {
                            wrote = false;
                            break;
                        }
                    } else if (body->size() < 512 * 1024) {
                        body->append(buf.data(), got);
                    } else {
                        break;
                    }
                }
                ok = wrote;
                if (!ok) *err = L"写入文件失败（磁盘满了？）";
            } else if (code == 404) {
                *err = L"仓库还没有发布版本";
            } else {
                wchar_t b[80];
                swprintf(b, 80, L"服务器返回 HTTP %lu", code);
                *err = b;
            }
        } else {
            DWORD e = GetLastError();
            wchar_t b[128];
            swprintf(b, 128, L"连不上 GitHub（错误 %lu），请检查网络或代理", e);
            *err = b;
        }
    } else {
        *err = L"无法建立连接";
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}

// ------------------------------------------------------------------ 版本

static int parse_part(const std::wstring& s, size_t* i) {
    int v = 0;
    while (*i < s.size() && s[*i] >= L'0' && s[*i] <= L'9') v = v * 10 + (s[(*i)++] - L'0');
    return v;
}

int compare_version(const std::wstring& a0, const std::wstring& b0) {
    std::wstring a = a0, b = b0;
    if (!a.empty() && (a[0] == L'v' || a[0] == L'V')) a.erase(a.begin());
    if (!b.empty() && (b[0] == L'v' || b[0] == L'V')) b.erase(b.begin());
    size_t ia = 0, ib = 0;
    for (int k = 0; k < 4; ++k) {
        int x = parse_part(a, &ia), y = parse_part(b, &ib);
        if (x != y) return x > y ? 1 : -1;
        while (ia < a.size() && a[ia] != L'.') ++ia;
        while (ib < b.size() && b[ib] != L'.') ++ib;
        if (ia < a.size()) ++ia;
        if (ib < b.size()) ++ib;
    }
    return 0;
}

std::wstring self_path() {
    wchar_t buf[32768]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, 32767);
    return std::wstring(buf, n);
}

std::wstring temp_file(const std::wstring& name) {
    wchar_t dir[32768]{};
    DWORD n = GetTempPathW(32767, dir);
    std::wstring out(dir, n);
    if (!out.empty() && out.back() != L'\\') out += L'\\';
    return out + name;
}

void cleanup_old() {
    std::wstring old = self_path() + L".old";
    if (GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES) DeleteFileW(old.c_str());
}

bool looks_like_exe(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    char mz[2]{};
    DWORD got = 0;
    bool ok = ReadFile(h, mz, 2, &got, nullptr) && got == 2 && mz[0] == 'M' && mz[1] == 'Z';
    CloseHandle(h);
    LARGE_INTEGER sz{};
    h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        GetFileSizeEx(h, &sz);
        CloseHandle(h);
        if (sz.QuadPart < 200 * 1024) ok = false;  // 正常成品远大于这个体积
    }
    return ok;
}

// ------------------------------------------------------------------ 查询

bool query_latest(const std::wstring& owner, const std::wstring& repo,
                  const std::wstring& asset, Latest* out, std::wstring* err) {
    out->tag.clear();
    out->url.clear();
    std::string body;
    std::wstring url = L"https://api.github.com/repos/" + owner + L"/" + repo + L"/releases/latest";
    if (!http_get(url, &body, nullptr, err)) return false;
    std::wstring tag = json_str(body, "tag_name");
    if (tag.empty()) {
        *err = L"没解析到版本号（接口返回异常）";
        return false;
    }
    // 在 assets 里找名字以 asset 结尾的下载直链
    std::wstring found;
    size_t pos = 0;
    while (true) {
        size_t q = body.find("\"browser_download_url\"", pos);
        if (q == std::string::npos) break;
        pos = q + 1;
        std::wstring u = json_str(body, "browser_download_url", q);
        if (u.empty()) continue;
        std::wstring lower = u;
        for (auto& ch : lower) ch = towlower(ch);
        std::wstring want = asset;
        for (auto& ch : want) ch = towlower(ch);
        if (lower.size() >= want.size() &&
            lower.compare(lower.size() - want.size(), want.size(), want) == 0) {
            found = u;
            break;
        }
    }
    if (found.empty()) {
        *err = L"最新版本里没有 " + asset + L" 这个资产";
        return false;
    }
    out->tag = tag;
    out->url = found;
    return true;
}

bool download_to(const std::wstring& url, const std::wstring& dest, std::wstring* err) {
    DeleteFileW(dest.c_str());
    HANDLE h = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        *err = L"无法创建临时文件：" + dest;
        return false;
    }
    std::string dummy;
    bool ok = http_get(url, &dummy, h, err);
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(dest.c_str());
        return false;
    }
    if (!looks_like_exe(dest)) {
        DeleteFileW(dest.c_str());
        *err = L"下载到的文件不是有效的程序（可能被网络拦截）";
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ 自替换

static bool spawn_after_exit(DWORD pid, const std::wstring& target) {
    wchar_t sys[512]{};
    GetSystemDirectoryW(sys, 511);
    std::wstring ps = std::wstring(sys) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    if (GetFileAttributesW(ps.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    std::wstring p = target;
    std::wstring quoted;
    for (auto c : p) {
        if (c == L'\'') quoted += L"''";
        else quoted += c;
    }
    wchar_t cmd[4096];
    swprintf(cmd, 4096,
             L"\"%ls\" -NoProfile -NonInteractive -WindowStyle Hidden -Command "
             L"\"Wait-Process -Id %lu -ErrorAction SilentlyContinue; "
             L"Start-Sleep -Milliseconds 900; [System.Diagnostics.Process]::Start('%ls')\"",
             ps.c_str(), (unsigned long)pid, quoted.c_str());
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(ps.c_str(), cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                             nullptr, &si, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return ok != FALSE;
}

bool replace_self_and_restart(const std::wstring& new_file, std::wstring* err) {
    std::wstring target = self_path();
    std::wstring old = target + L".old";
    DeleteFileW(old.c_str());
    // 正在运行的 exe 是以 FILE_SHARE_DELETE 打开的：可以改名，不能直接覆盖。
    if (!MoveFileExW(target.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        wchar_t b[512];
        swprintf(b, 512, L"无法替换正在运行的程序（错误 %lu）：\n%ls", GetLastError(), target.c_str());
        *err = b;
        return false;
    }
    if (!MoveFileExW(new_file.c_str(), target.c_str(), 0)) {
        wchar_t b[512];
        swprintf(b, 512, L"写入新版本失败（错误 %lu）：\n%ls", GetLastError(), target.c_str());
        *err = b;
        MoveFileExW(old.c_str(), target.c_str(), 0);  // 回滚，原程序还在
        return false;
    }
    spawn_after_exit(GetCurrentProcessId(), target);
    return true;
}

}  // namespace upd
