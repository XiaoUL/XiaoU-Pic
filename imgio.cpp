// XiaoU Pic — 解码 / 编码 / 缩略图
#include "pic.hpp"

#include <shlwapi.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>

#pragma comment(lib, "windowscodecs.lib")

namespace pic {

static const wchar_t* kExts[] = {
    L".png",  L".apng", L".jpg", L".jpeg", L".jpe",  L".jfif", L".gif",
    L".bmp",  L".dib",  L".ico", L".cur",  L".tif",  L".tiff", L".webp",
    L".heic", L".heif", L".avif", L".jxl", L".psd",  L".svg",  L".wmf",
    L".emf",  L".tga",  L".dds", L".exif", nullptr};

bool is_image_ext(const std::wstring& path) {
    std::wstring e = ext_of(path);
    if (e.empty()) return false;
    for (int i = 0; kExts[i]; ++i)
        if (_wcsicmp(e.c_str(), kExts[i]) == 0) return true;
    return false;
}

bool is_image_file(const std::wstring& path) {
    if (!is_image_ext(path)) return false;
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring ext_of(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return L"";
    if (slash != std::wstring::npos && dot < slash) return L"";
    std::wstring e = path.substr(dot);
    std::transform(e.begin(), e.end(), e.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return e;
}

std::wstring file_name_of(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring stem_of(const std::wstring& path) {
    std::wstring n = file_name_of(path);
    size_t dot = n.find_last_of(L'.');
    return dot == std::wstring::npos ? n : n.substr(0, dot);
}

std::wstring folder_of(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return L".";
    std::wstring d = path.substr(0, slash);
    return d.empty() ? std::wstring(L"\\") : d;
}

std::wstring format_size(unsigned long long bytes) {
    wchar_t buf[64];
    if (bytes < 1024) swprintf(buf, 64, L"%llu B", bytes);
    else if (bytes < 1024ull * 1024) swprintf(buf, 64, L"%.1f KB", bytes / 1024.0);
    else if (bytes < 1024ull * 1024 * 1024) swprintf(buf, 64, L"%.2f MB", bytes / (1024.0 * 1024.0));
    else swprintf(buf, 64, L"%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
    return buf;
}

// Natural-ish sort: compare digit runs numerically so 2.png < 10.png.
static bool name_less(const std::wstring& a, const std::wstring& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (iswdigit(a[i]) && iswdigit(b[j])) {
            size_t si = i, sj = j;
            while (i < a.size() && iswdigit(a[i])) ++i;
            while (j < b.size() && iswdigit(b[j])) ++j;
            std::wstring na = a.substr(si, i - si), nb = b.substr(sj, j - sj);
            size_t za = na.find_first_not_of(L'0'), zb = nb.find_first_not_of(L'0');
            na = za == std::wstring::npos ? L"0" : na.substr(za);
            nb = zb == std::wstring::npos ? L"0" : nb.substr(zb);
            if (na.size() != nb.size()) return na.size() < nb.size();
            int c = na.compare(nb);
            if (c != 0) return c < 0;
        } else {
            wchar_t ca = (wchar_t)towlower(a[i]), cb = (wchar_t)towlower(b[j]);
            if (ca != cb) return ca < cb;
            ++i; ++j;
        }
    }
    return a.size() < b.size();
}

std::vector<std::wstring> list_folder_images(const std::wstring& folder) {
    std::vector<std::wstring> out;
    std::wstring pattern = folder + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch,
                              nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = fd.cFileName;
        if (!is_image_ext(name)) continue;
        out.push_back(folder + L"\\" + name);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](const std::wstring& a, const std::wstring& b) {
        return name_less(file_name_of(a), file_name_of(b));
    });
    return out;
}

// ---------------------------------------------------------------- decode

static Gdiplus::Bitmap* decode_wic(const std::wstring& path) {
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))))
        return nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    Gdiplus::Bitmap* out = nullptr;
    if (SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                    WICDecodeMetadataCacheOnDemand, &dec)) &&
        dec && SUCCEEDED(dec->GetFrame(0, &frame)) && frame) {
        UINT w = 0, h = 0;
        if (SUCCEEDED(frame->GetSize(&w, &h)) && w && h &&
            SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
            SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                                       WICBitmapDitherTypeNone, nullptr, 0.0,
                                       WICBitmapPaletteTypeCustom))) {
            const UINT stride = w * 4;
            std::vector<BYTE> buf((size_t)stride * h);
            if (SUCCEEDED(conv->CopyPixels(nullptr, stride, (UINT)buf.size(), buf.data()))) {
                Gdiplus::Bitmap* tmp =
                    new Gdiplus::Bitmap((INT)w, (INT)h, PixelFormat32bppPARGB);
                Gdiplus::BitmapData bd{};
                Gdiplus::Rect r(0, 0, (INT)w, (INT)h);
                if (tmp->LockBits(&r, Gdiplus::ImageLockModeWrite,
                                  PixelFormat32bppPARGB, &bd) == Gdiplus::Ok) {
                    for (UINT y = 0; y < h; ++y)
                        memcpy((BYTE*)bd.Scan0 + (size_t)y * bd.Stride,
                               buf.data() + (size_t)y * stride, stride);
                    tmp->UnlockBits(&bd);
                    if (tmp->GetLastStatus() == Gdiplus::Ok) out = tmp;
                }
                if (!out) delete tmp;
            }
        }
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    factory->Release();
    return out;
}

Gdiplus::Bitmap* decode(const std::wstring& path) {
    if (path.empty()) return nullptr;
    // GDI+ 的 Bitmap::FromFile 会把源文件一直锁住（内存映射），导致「保存」时无法覆盖
    // 原图。这里先把字节读进内存流，再 Clone 出一份自有像素数据，文件立刻可写。
    Gdiplus::Bitmap* out = nullptr;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER size{};
        if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < (256ll << 20)) {
            std::vector<BYTE> data((size_t)size.QuadPart);
            DWORD read = 0;
            if (ReadFile(f, data.data(), (DWORD)data.size(), &read, nullptr) && read == data.size()) {
                IStream* st = SHCreateMemStream(data.data(), (UINT)data.size());
                if (st) {
                    Gdiplus::Bitmap* raw = Gdiplus::Bitmap::FromStream(st);
                    if (raw) {
                        if (raw->GetLastStatus() == Gdiplus::Ok && raw->GetWidth() > 0 &&
                            raw->GetHeight() > 0) {
                            out = raw->Clone(0, 0, (INT)raw->GetWidth(), (INT)raw->GetHeight(),
                                             PixelFormat32bppPARGB);
                        }
                        delete raw;
                    }
                    st->Release();
                }
            }
        }
        CloseHandle(f);
    }
    if (!out) out = decode_wic(path);
    return out;
}

Gdiplus::Bitmap* scale_to(Gdiplus::Bitmap* src, int w, int h) {
    if (!src || w <= 0 || h <= 0) return nullptr;
    Gdiplus::Bitmap* dst = new Gdiplus::Bitmap(w, h, PixelFormat32bppPARGB);
    if (!dst) return nullptr;
    {
        Gdiplus::Graphics g(dst);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.DrawImage(src, Gdiplus::Rect(0, 0, w, h), 0, 0, src->GetWidth(), src->GetHeight(),
                    Gdiplus::UnitPixel);
    }
    if (dst->GetLastStatus() != Gdiplus::Ok) {
        delete dst;
        return nullptr;
    }
    return dst;
}

Gdiplus::Bitmap* make_thumb(Gdiplus::Bitmap* src, int size) {
    if (!src || size <= 0) return nullptr;
    int sw = src->GetWidth(), sh = src->GetHeight();
    if (sw <= 0 || sh <= 0) return nullptr;
    float k = (float)size / (float)cmax(sw, sh);
    int tw = cmax(1, (int)std::lround(sw * k));
    int th = cmax(1, (int)std::lround(sh * k));
    Gdiplus::Bitmap* dst = new Gdiplus::Bitmap(size, size, PixelFormat32bppPARGB);
    {
        Gdiplus::Graphics g(dst);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        Gdiplus::SolidBrush bg(Gdiplus::Color(255, 24, 24, 27));
        g.FillRectangle(&bg, 0, 0, size, size);
        g.DrawImage(src, Gdiplus::Rect((size - tw) / 2, (size - th) / 2, tw, th), 0, 0, sw, sh,
                    Gdiplus::UnitPixel);
    }
    if (dst->GetLastStatus() != Gdiplus::Ok) {
        delete dst;
        return nullptr;
    }
    return dst;
}

// ---------------------------------------------------------------- encode

static bool encoder_clsid_for_ext(const std::wstring& ext, CLSID* out) {
    struct Entry { const wchar_t* ext; const wchar_t* mime; };
    static const Entry table[] = {{L".png", L"image/png"},   {L".bmp", L"image/bmp"},
                                  {L".gif", L"image/gif"},   {L".jpg", L"image/jpeg"},
                                  {L".jpeg", L"image/jpeg"}, {L".jpe", L"image/jpeg"},
                                  {L".tif", L"image/tiff"},  {L".tiff", L"image/tiff"},
                                  {nullptr, nullptr}};
    const wchar_t* mime = L"image/png";
    for (int i = 0; table[i].ext; ++i)
        if (_wcsicmp(ext.c_str(), table[i].ext) == 0) { mime = table[i].mime; break; }

    UINT num = 0, size = 0;
    if (Gdiplus::GetImageEncodersSize(&num, &size) != Gdiplus::Ok || size == 0) return false;
    std::vector<BYTE> buf(size);
    Gdiplus::ImageCodecInfo* codecs = (Gdiplus::ImageCodecInfo*)buf.data();
    if (Gdiplus::GetImageEncoders(num, size, codecs) != Gdiplus::Ok) return false;
    for (UINT i = 0; i < num; ++i) {
        if (_wcsicmp(codecs[i].MimeType, mime) == 0) {
            *out = codecs[i].Clsid;
            return true;
        }
    }
    return false;
}

bool save_bitmap(Gdiplus::Bitmap* bmp, const std::wstring& path, int jpeg_quality,
                 std::wstring* err) {
    if (!bmp) return false;
    std::wstring ext = ext_of(path);
    CLSID clsid{};
    if (!encoder_clsid_for_ext(ext, &clsid)) {
        if (err) *err = L"这种格式暂时不能保存（支持 PNG / JPG / BMP / GIF / TIF）。";
        return false;
    }
    // Try the original path first, then a temp file so a locked/read-only target does not
    // silently lose the edit.
    Gdiplus::Status st;
    if (_wcsicmp(ext.c_str(), L".jpg") == 0 || _wcsicmp(ext.c_str(), L".jpeg") == 0 ||
        _wcsicmp(ext.c_str(), L".jpe") == 0) {
        ULONG q = (ULONG)cmax(30, cmin(100, jpeg_quality));
        Gdiplus::EncoderParameters params;
        params.Count = 1;
        params.Parameter[0].Guid = Gdiplus::EncoderQuality;
        params.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
        params.Parameter[0].NumberOfValues = 1;
        params.Parameter[0].Value = &q;
        st = bmp->Save(path.c_str(), &clsid, &params);
    } else {
        st = bmp->Save(path.c_str(), &clsid, nullptr);
    }
    if (st != Gdiplus::Ok) {
        if (err) {
            wchar_t buf[128];
            swprintf(buf, 128, L"写入失败（GDI+ 状态 %d）。文件可能被占用或只读。", (int)st);
            *err = buf;
        }
        return false;
    }
    return true;
}

}  // namespace pic
