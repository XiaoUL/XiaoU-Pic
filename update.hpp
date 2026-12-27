#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>

// 小U 系列共用的一套自更新实现（WinHTTP + 自替换 + 重启），无第三方依赖。
namespace upd {

// 当前程序版本，形如 L"1.1.0"
extern const wchar_t* kVersion;

struct Latest {
    std::wstring tag;  // 例如 v1.1.0（不带 v 也兼容）
    std::wstring url;  // exe 资产直链
};

// 同步查询 GitHub 最新 Release 的 tag 与指定资产的下载直链。
bool query_latest(const std::wstring& owner, const std::wstring& repo,
                  const std::wstring& asset, Latest* out, std::wstring* err);

// a 比 b 新返回 1，相同 0，更旧 -1。支持 v 前缀与 1~4 段数字。
int compare_version(const std::wstring& a, const std::wstring& b);

// 下载到 dest（覆盖），用于替换前的临时文件。
bool download_to(const std::wstring& url, const std::wstring& dest, std::wstring* err);

// 只做基本校验，避免把错误页 / 空文件当成新版本写进去。
bool looks_like_exe(const std::wstring& path);

// 把 new_file 替换为当前 exe，并安排退出后自动重启。
// 返回 true 表示替换已完成，调用方应立即退出（PostQuitMessage / WM_CLOSE）。
bool replace_self_and_restart(const std::wstring& new_file, std::wstring* err);

// 启动时调用：删掉上一次更新留下的 <exe>.old
void cleanup_old();

std::wstring self_path();
std::wstring temp_file(const std::wstring& name);

}  // namespace upd
