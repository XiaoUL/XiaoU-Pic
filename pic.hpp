#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <string>
#include <vector>

namespace pic {

// windows.h 在没定义 NOMINMAX 时会把 min/max 变成宏，这里用不受影响的版本。
template <class T>
inline T cmin(T a, T b) { return a < b ? a : b; }
template <class T>
inline T cmax(T a, T b) { return a > b ? a : b; }

// ---- paths / naming ----
bool is_image_ext(const std::wstring& path);
bool is_image_file(const std::wstring& path);
std::wstring folder_of(const std::wstring& path);
std::wstring file_name_of(const std::wstring& path);
std::wstring ext_of(const std::wstring& path);
std::wstring stem_of(const std::wstring& path);
std::wstring format_size(unsigned long long bytes);
std::vector<std::wstring> list_folder_images(const std::wstring& folder);

// ---- decoding / encoding ----
Gdiplus::Bitmap* decode(const std::wstring& path);           // GDI+ -> WIC fallback
Gdiplus::Bitmap* make_thumb(Gdiplus::Bitmap* src, int size); // square, aspect-preserved
Gdiplus::Bitmap* scale_to(Gdiplus::Bitmap* src, int w, int h);
bool save_bitmap(Gdiplus::Bitmap* bmp, const std::wstring& path, int jpeg_quality,
                 std::wstring* err);

// ---- file associations ----
// 写入 HKCU\Software\Classes 下的 ProgId / OpenWithProgids，并把失效的旧关联
// （指向已卸载程序的 UserChoice）清理掉，让双击直接用本程序打开。
bool install_assoc(std::wstring* report, bool cleanup_broken);
bool remove_assoc(std::wstring* report);
bool assoc_is_installed();

}  // namespace pic
