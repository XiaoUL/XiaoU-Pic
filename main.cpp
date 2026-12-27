// XiaoU Pic · 小U看图 — 独立看图 / 选片 / 轻编辑
// Win32 + GDI+ (C++17)：无第三方依赖，单文件 exe。
#include "pic.hpp"
#include "update.hpp"

#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#pragma comment(lib, "dwmapi.lib")

using Gdiplus::Bitmap;
using namespace pic;

// ------------------------------------------------------------------ state

struct Photo {
    std::wstring path;
    std::wstring name;
    int w = 0, h = 0;
    unsigned long long bytes = 0;
    FILETIME mt{};
    int rating = 0;   // 0..5
    int flag = 0;     // 1 pick, -1 reject
    Bitmap* thumb = nullptr;
    bool tried = false;
};

enum Btn {
    B_OPEN, B_FOLDER, B_PREV, B_NEXT, B_PICK, B_REJECT, B_UNFLAG,
    B_FILTER, B_EDIT, B_INFO, B_FILM, B_FULL, B_UPDATE, B_DEFAULT,
    B_ROTL, B_ROTR, B_FLIPH, B_FLIPV, B_CROP, B_UNDO, B_SAVE, B_SAVEAS,
    B_STAR0, B_STAR1, B_STAR2, B_STAR3, B_STAR4,
    B_COUNT
};

static HINSTANCE gInst = nullptr;
static HWND gHwnd = nullptr;
static ULONG_PTR gToken = 0;
static int gDpi = 96;
static HFONT gFUi = nullptr, gFSm = nullptr, gFStar = nullptr, gFTitle = nullptr;

static std::vector<Photo> gPhotos;
static int gSel = -1;
static std::vector<int> gView;
static int gViewPos = -1;

static Bitmap* gOrig = nullptr;
static Bitmap* gGeo = nullptr;
static int gRot = 0;
static bool gFlipH = false, gFlipV = false;
static bool gCropped = false;
static Gdiplus::Rect gCropRect{};
static int gBright = 0, gContrast = 0, gSat = 0;
static float gZoom = 1.f;
static bool gFit = true;
static int gPanX = 0, gPanY = 0;
static bool gEdit = false, gFilm = true, gInfo = false, gFull = false;
static bool gCropMode = false;
static int gFilter = 0;
static int gHover = -1;
static int gDragSlider = -1;
static bool gDraggingSlider = false;
static bool gPanning = false;
static POINT gPanStart{};
static bool gCropDragging = false;
static POINT gCropStart{};
static int gFilmScroll = 0;
static std::wstring gStatus;
static DWORD gStatusTick = 0;
static bool gAutoAdvance = true;

// ---- 自更新 ----
#define WM_UPD_CHECK (WM_APP + 11)
#define WM_UPD_APPLY (WM_APP + 12)
static bool gUpdBusy = false;      // 正在查 / 正在下
static bool gUpdOk = false;        // 上一次查询是否成功
static upd::Latest gUpdLatest;     // 查到的 tag / 直链
static std::wstring gUpdErr;       // 查询或下载的错误信息
static std::wstring gUpdTag;       // 有新版本时非空

struct Layout {
    RECT bar{}, canvas{}, film{}, panel{};
    RECT btn[B_COUNT]{};
    RECT stars[5]{};
    RECT sliders[3]{};
    bool hasFilm = false, hasPanel = false;
} gL;

static int S(int v) { return MulDiv(v, gDpi, 96); }

// ------------------------------------------------------------------ helpers

static std::wstring store_path() {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p)) && p) {
        out = p;
        CoTaskMemFree(p);
        out += L"\\XiaoU Pic";
        CreateDirectoryW(out.c_str(), nullptr);
        out += L"\\ratings.txt";
    }
    return out;
}

static std::string to_utf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

static std::wstring from_utf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n);
    return out;
}

static void load_store() {
    FILE* f = _wfopen(store_path().c_str(), L"rb");
    if (!f) return;
    std::map<std::wstring, std::pair<int, int>> m;
    char line[4096];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        if (s.empty() || s[0] == '#') continue;
        size_t t1 = s.find('\t'), t2 = s.find('\t', t1 == std::string::npos ? t1 : t1 + 1);
        if (t1 == std::string::npos || t2 == std::string::npos) continue;
        int fl = atoi(s.substr(0, t1).c_str());
        int rt = atoi(s.substr(t1 + 1, t2 - t1 - 1).c_str());
        m[from_utf8(s.substr(t2 + 1))] = {rt, fl};
    }
    fclose(f);
    for (auto& p : gPhotos) {
        auto it = m.find(p.path);
        if (it != m.end()) { p.rating = it->second.first; p.flag = it->second.second; }
    }
}

static void save_store() {
    FILE* f = _wfopen(store_path().c_str(), L"wb");
    if (!f) return;
    fputs("# XiaoU Pic ratings: flag<TAB>rating<TAB>path\n", f);
    for (auto& p : gPhotos) {
        if (p.rating == 0 && p.flag == 0) continue;
        char head[32];
        sprintf(head, "%d\t%d\t", p.flag, p.rating);
        fputs(head, f);
        std::string path = to_utf8(p.path);
        fwrite(path.data(), 1, path.size(), f);
        fputc('\n', f);
    }
    fclose(f);
}

static void set_status(const std::wstring& s) {
    gStatus = s;
    gStatusTick = GetTickCount();
    InvalidateRect(gHwnd, nullptr, FALSE);
}

static std::wstring date_of(const FILETIME& ft) {
    if (ft.dwLowDateTime == 0 && ft.dwHighDateTime == 0) return L"";
    SYSTEMTIME ut{}, lt{};
    FileTimeToSystemTime(&ft, &ut);
    SystemTimeToTzSpecificLocalTime(nullptr, &ut, &lt);
    wchar_t buf[64];
    swprintf(buf, 64, L"%04d-%02d-%02d %02d:%02d", lt.wYear, lt.wMonth, lt.wDay, lt.wHour,
             lt.wMinute);
    return buf;
}

// ------------------------------------------------------------------ drawing primitives

static void fill_rect(HDC dc, const RECT& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void fill_round(HDC dc, const RECT& r, COLORREF c, int rad) {
    HBRUSH b = CreateSolidBrush(c);
    HPEN p = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

static void stroke_round(HDC dc, const RECT& r, COLORREF c, int rad) {
    HBRUSH b = (HBRUSH)GetStockObject(NULL_BRUSH);
    HPEN p = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(p);
}

static void draw_text(HDC dc, const std::wstring& s, const RECT& r, COLORREF c, HFONT f,
                      UINT flags) {
    HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    RECT rc = r;
    DrawTextW(dc, s.c_str(), (int)s.size(), &rc, flags | DT_NOPREFIX);
    SelectObject(dc, of);
}

static COLORREF C_BG = RGB(22, 22, 26);
static COLORREF C_BAR = RGB(32, 32, 38);
static COLORREF C_PANEL = RGB(28, 28, 33);
static COLORREF C_LINE = RGB(56, 56, 64);
static COLORREF C_TXT = RGB(234, 234, 240);
static COLORREF C_DIM = RGB(150, 150, 160);
static COLORREF C_ACC = RGB(84, 146, 255);
static COLORREF C_HOT = RGB(52, 52, 60);
static COLORREF C_PICK = RGB(72, 190, 120);
static COLORREF C_REJ = RGB(226, 92, 92);

// ------------------------------------------------------------------ photo list

static void rebuild_view(bool keepSel) {
    std::wstring cur = (keepSel && gSel >= 0 && gSel < (int)gPhotos.size())
                           ? gPhotos[gSel].path
                           : L"";
    std::vector<int> v;
    for (size_t i = 0; i < gPhotos.size(); ++i) {
        const Photo& p = gPhotos[i];
        bool ok = true;
        switch (gFilter) {
            case 1: ok = p.flag == 1; break;
            case 2: ok = p.flag == -1; break;
            case 3: ok = p.rating > 0; break;
            case 4: ok = p.rating == 0 && p.flag == 0; break;
            case 5: ok = p.rating >= 5; break;
            default: ok = true;
        }
        if (ok) v.push_back((int)i);
    }
    gView = std::move(v);
    gViewPos = -1;
    for (size_t i = 0; i < gView.size(); ++i)
        if (!cur.empty() && gPhotos[gView[i]].path == cur) { gViewPos = (int)i; break; }
    if (gViewPos < 0 && !gView.empty()) gViewPos = 0;
    if (!gView.empty()) gSel = gView[gViewPos];
}

static void clear_image() {
    if (gOrig) { delete gOrig; gOrig = nullptr; }
    if (gGeo) { delete gGeo; gGeo = nullptr; }
    gRot = 0;
    gFlipH = gFlipV = false;
    gCropped = false;
    gCropMode = false;
    gBright = gContrast = gSat = 0;
    gZoom = 1.f;
    gFit = true;
    gPanX = gPanY = 0;
}

static void rebuild_geometry() {
    if (gGeo) { delete gGeo; gGeo = nullptr; }
    if (!gOrig) return;
    Bitmap* b = gOrig->Clone(0, 0, gOrig->GetWidth(), gOrig->GetHeight(),
                             PixelFormat32bppPARGB);
    if (!b) { gGeo = nullptr; return; }
    if (gRot % 360 != 0) {
        Gdiplus::RotateFlipType t = Gdiplus::RotateNoneFlipNone;
        switch ((gRot % 360 + 360) % 360) {
            case 90: t = Gdiplus::Rotate90FlipNone; break;
            case 180: t = Gdiplus::Rotate180FlipNone; break;
            case 270: t = Gdiplus::Rotate270FlipNone; break;
            default: break;
        }
        if (t != Gdiplus::RotateNoneFlipNone) b->RotateFlip(t);
    }
    if (gFlipH) b->RotateFlip(Gdiplus::RotateNoneFlipX);
    if (gFlipV) b->RotateFlip(Gdiplus::RotateNoneFlipY);
    if (gCropped) {
        Gdiplus::Rect r = gCropRect;
        int bw = (int)b->GetWidth(), bh = (int)b->GetHeight();
        r.X = cmax(0, cmin(r.X, bw - 1));
        r.Y = cmax(0, cmin(r.Y, bh - 1));
        if (r.X + r.Width > bw) r.Width = bw - r.X;
        if (r.Y + r.Height > bh) r.Height = bh - r.Y;
        if (r.Width > 1 && r.Height > 1) {
            Bitmap* c = b->Clone(r, PixelFormat32bppPARGB);
            if (c) { delete b; b = c; }
        }
    }
    gGeo = b;
}

static void load_current() {
    clear_image();
    if (gSel < 0 || gSel >= (int)gPhotos.size()) { InvalidateRect(gHwnd, nullptr, FALSE); return; }
    Photo& p = gPhotos[gSel];
    Bitmap* b = pic::decode(p.path);
    if (b) {
        p.w = b->GetWidth();
        p.h = b->GetHeight();
        gOrig = b->Clone(0, 0, p.w, p.h, PixelFormat32bppPARGB);
        delete b;
        rebuild_geometry();
        if (!gOrig) set_status(L"这张图解码失败，换一张试试");
    } else {
        set_status(L"打不开这个文件：可能格式缺少解码器（psd / 部分 webp 需要系统扩展）");
    }
    InvalidateRect(gHwnd, nullptr, FALSE);
}

static void open_paths(const std::vector<std::wstring>& paths, int startIndex) {
    std::wstring folder;
    std::wstring want;
    if (!paths.empty()) {
        std::wstring first = paths[0];
        DWORD a = GetFileAttributesW(first.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {
            folder = first;
        } else {
            folder = pic::folder_of(first);
            want = paths[startIndex < (int)paths.size() ? startIndex : 0];
        }
    }
    if (folder.empty()) return;
    for (auto& p : gPhotos)
        if (p.thumb) delete p.thumb;
    gPhotos.clear();
    for (auto& path : pic::list_folder_images(folder)) {
        Photo ph;
        ph.path = path;
        ph.name = pic::file_name_of(path);
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
            ph.bytes = ((unsigned long long)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
            ph.mt = fad.ftLastWriteTime;
        }
        gPhotos.push_back(ph);
    }
    load_store();
    gSel = -1;
    gFilmScroll = 0;
    rebuild_view(false);
    if (!want.empty()) {
        for (size_t i = 0; i < gPhotos.size(); ++i)
            if (_wcsicmp(gPhotos[i].path.c_str(), want.c_str()) == 0) {
                for (size_t v = 0; v < gView.size(); ++v)
                    if (gView[v] == (int)i) { gViewPos = (int)v; gSel = (int)i; }
                break;
            }
    }
    load_current();
    SetWindowTextW(gHwnd, (gSel >= 0 ? gPhotos[gSel].name : L"小U看图").c_str());
    InvalidateRect(gHwnd, nullptr, TRUE);
}

// ------------------------------------------------------------------ filters / rating

static const wchar_t* kFilterNames[] = {L"全部", L"已选", L"已排除", L"已评级", L"未评级", L"五星"};

static void set_rating(int v) {
    if (gSel < 0) return;
    gPhotos[gSel].rating = cmax(0, cmin(5, v));
    save_store();
    InvalidateRect(gHwnd, nullptr, FALSE);
}

static void set_flag(int v) {
    if (gSel < 0) return;
    gPhotos[gSel].flag = (gPhotos[gSel].flag == v) ? 0 : v;
    save_store();
    InvalidateRect(gHwnd, nullptr, FALSE);
}

// LRC 式选片：打分 / 打旗标后自动跳到下一张
static void goto_view(int pos);

static void maybe_advance() {
    if (gAutoAdvance && gViewPos >= 0 && gViewPos + 1 < (int)gView.size()) goto_view(gViewPos + 1);
}

static void goto_view(int pos) {    if (gView.empty()) return;
    pos = cmax(0, cmin((int)gView.size() - 1, pos));
    if (pos == gViewPos) return;
    gViewPos = pos;
    gSel = gView[pos];
    load_current();
    SetWindowTextW(gHwnd, gPhotos[gSel].name.c_str());
    // keep the current thumb visible
    int tw = S(104), gap = S(8);
    int w = gL.film.right - gL.film.left;
    int per = cmax(1, w / (tw + gap));
    int first = pos - per / 2;
    first = cmax(0, cmin((int)gView.size() - per, first));
    gFilmScroll = first * (tw + gap);
    InvalidateRect(gHwnd, nullptr, FALSE);
}

// ------------------------------------------------------------------ layout

static void layout(int cw, int ch) {
    int barH = S(54);
    int filmH = gFilm && !gFull ? S(120) : 0;
    int panelW = (gEdit || gInfo) && !gFull ? S(300) : 0;
    gL.bar = RECT{0, 0, cw, barH};
    gL.film = RECT{S(6), ch - filmH, cw - S(6), ch};
    gL.panel = RECT{cw - panelW, barH, cw, ch - filmH};
    gL.canvas = RECT{0, barH, cw - panelW, ch - filmH};
    gL.hasFilm = filmH > 0;
    gL.hasPanel = panelW > 0;

    for (auto& r : gL.btn) r = RECT{0, 0, 0, 0};
    int x = S(10), y = S(9), h = S(36);
    auto put = [&](Btn b, int w, const wchar_t*) {
        gL.btn[b] = RECT{x, y, x + w, y + h};
        x += w + S(6);
    };
    put(B_OPEN, S(84), L"");
    put(B_FOLDER, S(100), L"");
    x += S(6);
    put(B_PREV, S(30), L"");
    put(B_NEXT, S(30), L"");
    // right side cluster (laid out from the right edge)
    int rx = cw - S(10);
    auto putR = [&](Btn b, int w, const wchar_t*) {
        rx -= w;
        gL.btn[b] = RECT{rx, y, rx + w, y + h};
        rx -= S(6);
    };
    putR(B_UPDATE, S(62), L"");
    putR(B_DEFAULT, S(96), L"");
    putR(B_FULL, S(60), L"");
    putR(B_FILM, S(60), L"");
    putR(B_INFO, S(60), L"");
    putR(B_EDIT, S(60), L"");
    putR(B_FILTER, S(96), L"");
    putR(B_UNFLAG, S(28), L"");
    putR(B_REJECT, S(28), L"");
    putR(B_PICK, S(28), L"");
    rx -= S(4);
    for (int i = 4; i >= 0; --i) {
        rx -= S(22);
        gL.stars[i] = RECT{rx, y + S(4), rx + S(22), y + S(32)};
        rx -= S(2);
    }
    // edit buttons sit inside the panel
    if (gL.hasPanel && gEdit) {
        int pw = gL.panel.right - gL.panel.left;
        int bx = gL.panel.left + S(16), by = gL.panel.top + S(64);
        int bw = (pw - S(32) - S(8)) / 2;
        auto row = [&](Btn a, Btn b2, int& yy) {
            gL.btn[a] = RECT{bx, yy, bx + bw, yy + S(34)};
            gL.btn[b2] = RECT{bx + bw + S(8), yy, bx + bw + S(8) + bw, yy + S(34)};
            yy += S(34) + S(8);
        };
        row(B_ROTL, B_ROTR, by);
        row(B_FLIPH, B_FLIPV, by);
        gL.btn[B_CROP] = RECT{bx, by, bx + bw * 2 + S(8), by + S(34)};
        by += S(34) + S(14);
        for (int i = 0; i < 3; ++i) {
            gL.sliders[i] = RECT{bx, by + S(26), bx + pw - S(32), by + S(34)};
            by += S(56);
        }
        by += S(6);
        gL.btn[B_UNDO] = RECT{bx, by, bx + bw * 2 + S(8), by + S(34)};
        by += S(34) + S(8);
        row(B_SAVE, B_SAVEAS, by);
    }
}

// ------------------------------------------------------------------ paint

static void build_attrs(Gdiplus::ImageAttributes& ia) {
    if (gBright == 0 && gContrast == 0 && gSat == 0) return;
    float c = 1.f + gContrast / 100.f;
    float off = 0.5f * (1.f - c) + gBright / 100.f;
    float s = 1.f + gSat / 100.f;
    const float lr = 0.2126f, lg = 0.7152f, lb = 0.0722f;
    float i1 = 1.f - s;
    float sat[5][5] = {{lr * i1 + s, lg * i1, lb * i1, 0, 0},
                       {lr * i1, lg * i1 + s, lb * i1, 0, 0},
                       {lr * i1, lg * i1, lb * i1 + s, 0, 0},
                       {0, 0, 0, 1, 0},
                       {0, 0, 0, 0, 1}};
    float con[5][5] = {{c, 0, 0, 0, 0}, {0, c, 0, 0, 0}, {0, 0, c, 0, 0},
                       {0, 0, 0, 1, 0}, {off, off, off, 0, 1}};
    Gdiplus::ColorMatrix m{};
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j) {
            float sum = 0;
            for (int k = 0; k < 5; ++k) sum += sat[i][k] * con[k][j];
            m.m[i][j] = sum;
        }
    ia.SetColorMatrix(&m, Gdiplus::ColorMatrixFlagsDefault, Gdiplus::ColorAdjustTypeBitmap);
}

static RECT image_rect(float* scaleOut) {
    RECT out{gL.canvas.left, gL.canvas.top, gL.canvas.left, gL.canvas.top};
    if (!gGeo) return out;
    int iw = gGeo->GetWidth(), ih = gGeo->GetHeight();
    int cw = gL.canvas.right - gL.canvas.left, ch = gL.canvas.bottom - gL.canvas.top;
    float fit = cmin((float)(cw - S(24)) / iw, (float)(ch - S(24)) / ih);
    if (fit <= 0) fit = 0.01f;
    float sc = gFit ? fit : gZoom;
    if (sc < 0.02f) sc = 0.02f;
    if (sc > 32.f) sc = 32.f;
    int dw = (int)std::lround(iw * sc), dh = (int)std::lround(ih * sc);
    if (gFit) { gPanX = gPanY = 0; }
    int cx = gL.canvas.left + cw / 2 + gPanX;
    int cy = gL.canvas.top + ch / 2 + gPanY;
    out.left = cx - dw / 2;
    out.top = cy - dh / 2;
    out.right = out.left + dw;
    out.bottom = out.top + dh;
    if (scaleOut) *scaleOut = sc;
    return out;
}

static void paint_toolbar(HDC dc) {
    fill_rect(dc, gL.bar, C_BAR);
    fill_rect(dc, RECT{0, gL.bar.bottom - 1, gL.bar.right, gL.bar.bottom}, C_LINE);

    struct Item { Btn b; const wchar_t* label; };
    static const Item items[] = {{B_OPEN, L"打开文件"}, {B_FOLDER, L"打开文件夹"},
                                 {B_PREV, L"‹"},      {B_NEXT, L"›"},
                                 {B_FILTER, nullptr}, {B_EDIT, L"编辑"},
                                 {B_INFO, L"信息"},   {B_FILM, L"胶片"},
                                 {B_FULL, L"全屏"},   {B_UPDATE, nullptr},
                                 {B_DEFAULT, L"设为默认"}};
    for (auto& it : items) {
        RECT r = gL.btn[it.b];
        if (r.right <= r.left) continue;
        bool hot = gHover == it.b;
        bool active = (it.b == B_EDIT && gEdit) || (it.b == B_INFO && gInfo) ||
                      (it.b == B_FILM && gFilm) || (it.b == B_FULL && gFull) ||
                      (it.b == B_CROP && gCropMode);
        if (hot) fill_round(dc, r, C_HOT, S(8));
        if (active) stroke_round(dc, r, C_ACC, S(8));
        std::wstring label;
        if (it.b == B_FILTER)
            label = std::wstring(L"筛选：") + kFilterNames[gFilter];
        else if (it.b == B_UPDATE)
            label = gUpdBusy ? L"检查中" : (gUpdTag.empty() ? L"更新" : L"更新 ●");
        else
            label = L"";  // string is resolved below
        if (it.label) label = it.label;
        COLORREF col = active ? C_ACC : C_TXT;
        if (it.b == B_UPDATE && !gUpdTag.empty() && !gUpdBusy) col = C_ACC;
        draw_text(dc, label, r, col, gFUi, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // five stars
    for (int i = 0; i < 5; ++i) {
        RECT r = gL.stars[i];
        bool on = gSel >= 0 && gPhotos[gSel].rating > i;
        COLORREF c = on ? RGB(255, 196, 74) : C_DIM;
        draw_text(dc, L"★", r, c, gFStar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    // flag buttons
    auto flag_btn = [&](Btn b, const wchar_t* s, COLORREF on) {
        RECT r = gL.btn[b];
        bool active = gSel >= 0 &&
                      ((b == B_PICK && gPhotos[gSel].flag == 1) ||
                       (b == B_REJECT && gPhotos[gSel].flag == -1));
        if (gHover == b) fill_round(dc, r, C_HOT, S(6));
        draw_text(dc, s, r, active ? on : C_DIM, gFUi,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    };
    flag_btn(B_PICK, L"P", C_PICK);
    flag_btn(B_REJECT, L"X", C_REJ);
    flag_btn(B_UNFLAG, L"U", C_TXT);

    // file name in the middle
    if (gSel >= 0) {
        int lx = gL.btn[B_NEXT].right + S(10);
        int rx = gL.stars[0].left - S(10);
        RECT tr{lx, gL.bar.top, cmax(lx + S(40), rx), gL.bar.bottom};
        wchar_t pos[64];
        swprintf(pos, 64, L"%d/%d", gViewPos + 1, (int)gView.size());
        draw_text(dc, gPhotos[gSel].name, tr, C_TXT, gFUi,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT pr{lx, gL.bar.top, cmax(lx + S(40), rx), gL.bar.bottom};
        draw_text(dc, pos, pr, C_DIM, gFSm, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
}

static void paint_canvas(HDC dc) {
    RECT c = gL.canvas;
    fill_rect(dc, c, C_BG);
    if (!gGeo) {
        std::wstring hint = gPhotos.empty()
                                ? L"把小U看图设为默认，或在窗口里拖入图片 / 打开文件夹"
                                : L"这张图打不开";
        draw_text(dc, hint, c, C_DIM, gFTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    float sc = 1.f;
    RECT d = image_rect(&sc);
    {
        Gdiplus::Graphics g(dc);
        g.SetInterpolationMode(sc >= 1.f ? Gdiplus::InterpolationModeNearestNeighbor
                                         : Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        Gdiplus::ImageAttributes ia;
        build_attrs(ia);
        g.DrawImage(gGeo, Gdiplus::Rect(d.left, d.top, d.right - d.left, d.bottom - d.top), 0,
                    0, gGeo->GetWidth(), gGeo->GetHeight(), Gdiplus::UnitPixel, &ia);
    }
    // crop overlay
    if (gCropMode) {
        RECT cr = d;
        if (gCropRect.Width > 1 && gCropRect.Height > 1) {
            cr.left = d.left + (int)std::lround(gCropRect.X * sc);
            cr.top = d.top + (int)std::lround(gCropRect.Y * sc);
            cr.right = cr.left + (int)std::lround(gCropRect.Width * sc);
            cr.bottom = cr.top + (int)std::lround(gCropRect.Height * sc);
        }
        HBRUSH sh = CreateSolidBrush(RGB(0, 0, 0));
        RECT dim;
        dim = RECT{d.left, d.top, d.right, cr.top};
        FillRect(dc, &dim, sh);
        dim = RECT{d.left, cr.bottom, d.right, d.bottom};
        FillRect(dc, &dim, sh);
        dim = RECT{d.left, cr.top, cr.left, cr.bottom};
        FillRect(dc, &dim, sh);
        dim = RECT{cr.right, cr.top, d.right, cr.bottom};
        FillRect(dc, &dim, sh);
        DeleteObject(sh);
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
        HGDIOBJ op = SelectObject(dc, pen);
        HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, cr.left, cr.top, cr.right, cr.bottom);
        SelectObject(dc, op);
        SelectObject(dc, ob);
        DeleteObject(pen);
        draw_text(dc, L"拖动选择裁剪区域 · 回车应用 · Esc 取消", RECT{c.left + S(14), c.bottom - S(28), c.right, c.bottom - S(6)},
                  C_TXT, gFSm, DT_LEFT | DT_BOTTOM | DT_SINGLELINE);
    }
    // zoom badge
    wchar_t zb[64];
    swprintf(zb, 64, gFit ? L"适应窗口 %d%%" : L"%d%%", (int)std::lround(sc * 100));
    RECT zr{c.left + S(12), c.bottom - S(30), c.left + S(200), c.bottom - S(8)};
    draw_text(dc, zb, zr, C_DIM, gFSm, DT_LEFT | DT_BOTTOM | DT_SINGLELINE);
}

static void paint_film(HDC dc) {
    if (!gL.hasFilm) return;
    RECT f = gL.film;
    fill_rect(dc, f, C_PANEL);
    fill_rect(dc, RECT{f.left, f.top, f.right, f.top + 1}, C_LINE);
    int tw = S(104), gap = S(8);
    int y = f.top + S(8);
    int per = cmax(1, (int)((f.right - f.left) / (tw + gap)));
    int first = gFilmScroll / (tw + gap);
    first = cmax(0, cmin(cmax(0, (int)gView.size() - per), first));
    int x = f.left + S(6);
    for (int i = first; i < (int)gView.size() && x + tw <= f.right; ++i) {
        RECT r{x, y, x + tw, y + tw};
        bool cur = gView[i] == gSel;
        fill_round(dc, r, cur ? RGB(46, 52, 68) : RGB(36, 36, 42), S(6));
        Photo& p = gPhotos[gView[i]];
        if (p.thumb) {
            Gdiplus::Graphics g(dc);
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.DrawImage(p.thumb, Gdiplus::Rect(r.left + 1, r.top + 1, tw - 2, tw - 2));
        } else {
            draw_text(dc, p.name, RECT{r.left + S(4), r.top + tw / 3, r.right - S(4), r.bottom},
                      C_DIM, gFSm, DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
        }
        if (cur) stroke_round(dc, r, C_ACC, S(6));
        // badges
        if (p.rating > 0) {
            wchar_t b[16];
            swprintf(b, 16, L"★%d", p.rating);
            RECT br{r.left + S(4), r.top + S(2), r.right - S(4), r.top + S(20)};
            draw_text(dc, b, br, RGB(255, 196, 74), gFSm, DT_LEFT | DT_TOP | DT_SINGLELINE);
        }
        if (p.flag != 0) {
            RECT br{r.left, r.top, r.right - S(4), r.top + S(18)};
            draw_text(dc, p.flag > 0 ? L"✓" : L"✕", br, p.flag > 0 ? C_PICK : C_REJ, gFSm,
                      DT_RIGHT | DT_TOP | DT_SINGLELINE);
        }
        x += tw + gap;
    }
    if (gView.empty())
        draw_text(dc, L"这个筛选下没有照片", f, C_DIM, gFUi,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void paint_panel(HDC dc) {
    if (!gL.hasPanel) return;
    RECT pn = gL.panel;
    fill_rect(dc, pn, C_PANEL);
    fill_rect(dc, RECT{pn.left, pn.top, pn.left + 1, pn.bottom}, C_LINE);
    int x = pn.left + S(16);
    int w = pn.right - pn.left - S(32);
    int y = pn.top + S(18);
    if (gEdit) {
        draw_text(dc, L"编辑", RECT{x, y - S(2), x + w, y + S(24)}, C_TXT, gFUi,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(36);
        auto btn = [&](Btn b, const wchar_t* label, COLORREF col) {
            RECT r = gL.btn[b];
            bool hot = gHover == b;
            fill_round(dc, r, hot ? C_HOT : RGB(38, 38, 45), S(8));
            draw_text(dc, label, r, col, gFSm, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        };
        btn(B_ROTL, L"左转 90°", C_TXT);
        btn(B_ROTR, L"右转 90°", C_TXT);
        btn(B_FLIPH, L"水平翻转", C_TXT);
        btn(B_FLIPV, L"垂直翻转", C_TXT);
        btn(B_CROP, gCropMode ? L"裁剪中 · 回车应用" : L"裁剪", gCropMode ? C_ACC : C_TXT);
        const wchar_t* names[3] = {L"亮度", L"对比度", L"饱和度"};
        int vals[3] = {gBright, gContrast, gSat};
        for (int i = 0; i < 3; ++i) {
            RECT tr = gL.sliders[i];
            RECT label{tr.left, tr.top - S(24), tr.right, tr.top - S(2)};
            wchar_t buf[64];
            const wchar_t* sign = vals[i] > 0 ? L"+" : L"";
            swprintf(buf, 64, L"%ls %ls%d", names[i], sign, vals[i]);
            draw_text(dc, buf, label, C_DIM, gFSm, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            fill_round(dc, RECT{tr.left, tr.top - S(2), tr.right, tr.top + S(4)}, C_LINE, S(3));
            float t = (vals[i] + 100) / 200.f;
            int kx = tr.left + (int)std::lround(t * (tr.right - tr.left));
            fill_round(dc, RECT{tr.left, tr.top - S(2), kx, tr.top + S(4)}, C_ACC, S(3));
            int kr = S(7);
            HBRUSH b2 = CreateSolidBrush(C_TXT);
            HGDIOBJ ob = SelectObject(dc, b2);
            HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
            Ellipse(dc, kx - kr, tr.top + S(1) - kr, kx + kr, tr.top + S(1) + kr);
            SelectObject(dc, ob);
            SelectObject(dc, op);
            DeleteObject(b2);
        }
        btn(B_UNDO, L"撤销全部调整", C_TXT);
        btn(B_SAVE, L"保存", C_ACC);
        btn(B_SAVEAS, L"另存为", C_TXT);
        y = gL.btn[B_SAVEAS].bottom + S(16);
        draw_text(dc, L"E 退出编辑 · Ctrl+S 保存覆盖 · Ctrl+Z 撤销",
                  RECT{x, y, x + w, y + S(40)}, C_DIM, gFSm, DT_LEFT | DT_TOP | DT_WORDBREAK);
        return;
    }
    // info panel
    draw_text(dc, L"信息", RECT{x, y - S(2), x + w, y + S(24)}, C_TXT, gFUi,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += S(34);
    if (gSel < 0) return;
    Photo& p = gPhotos[gSel];
    auto line = [&](const std::wstring& k, const std::wstring& v) {
        draw_text(dc, k, RECT{x, y, x + S(64), y + S(22)}, C_DIM, gFSm,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        draw_text(dc, v, RECT{x + S(66), y, x + w, y + S(22)}, C_TXT, gFSm,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += S(24);
    };
    line(L"文件", p.name);
    line(L"尺寸", std::to_wstring(p.w) + L" × " + std::to_wstring(p.h));
    line(L"大小", pic::format_size(p.bytes));
    line(L"修改", date_of(p.mt));
    line(L"评分", p.rating ? std::wstring(p.rating, L'★') : L"未评级");
    line(L"旗标", p.flag > 0 ? L"已选（P）" : p.flag < 0 ? L"已排除（X）" : L"—");
    line(L"位置", std::to_wstring(gViewPos + 1) + L" / " + std::to_wstring(gView.size()));
    line(L"格式", pic::ext_of(p.path));
    y += S(10);
    std::wstring path = p.path;
    draw_text(dc, path, RECT{x, y, x + w, y + S(80)}, C_DIM, gFSm,
              DT_LEFT | DT_TOP | DT_WORDBREAK);
}

static void paint(HDC dc, const RECT& rc) {
    fill_rect(dc, rc, C_BG);
    layout(rc.right, rc.bottom);
    paint_canvas(dc);
    paint_panel(dc);
    paint_film(dc);
    paint_toolbar(dc);
    if (!gStatus.empty() && GetTickCount() - gStatusTick < 4000) {
        RECT sr{rc.left + S(16), gL.film.top - S(26), rc.right - S(320), gL.film.top - S(4)};
        draw_text(dc, gStatus, sr, RGB(255, 190, 120), gFSm,
                  DT_LEFT | DT_BOTTOM | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

// ------------------------------------------------------------------ actions

static void do_open_file() {
    wchar_t buf[32768]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = gHwnd;
    ofn.lpstrFilter =
        L"图片 (*.png;*.jpg;*.gif;*.bmp;*.tif;*.webp)\0*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.tif;*.tiff;*.webp;*.ico\0所有文件\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 32768;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (GetOpenFileNameW(&ofn)) open_paths({buf}, 0);
}

static void do_open_folder() {
    BROWSEINFOW bi{};
    bi.hwndOwner = gHwnd;
    bi.lpszTitle = L"选择包含图片的文件夹";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST idl = SHBrowseForFolderW(&bi);
    if (!idl) return;
    wchar_t path[32768]{};
    if (SHGetPathFromIDListW(idl, path)) open_paths({path}, 0);
    CoTaskMemFree(idl);
}

static void do_save(bool save_as) {
    if (!gGeo || gSel < 0) return;
    std::wstring err;
    Bitmap* baked = nullptr;
    {
        int w = gGeo->GetWidth(), h = gGeo->GetHeight();
        baked = new Bitmap(w, h, PixelFormat32bppPARGB);
        Gdiplus::Graphics g(baked);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        Gdiplus::ImageAttributes ia;
        build_attrs(ia);
        g.DrawImage(gGeo, Gdiplus::Rect(0, 0, w, h), 0, 0, w, h, Gdiplus::UnitPixel, &ia);
    }
    std::wstring target = gPhotos[gSel].path;
    if (save_as) {
        wchar_t buf[32768]{};
        wcscpy(buf, target.c_str());
        std::wstring stem = pic::stem_of(target);
        std::wstring name = stem + L"-编辑" + pic::ext_of(target);
        wcscpy(buf, (pic::folder_of(target) + L"\\" + name).c_str());
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = gHwnd;
        ofn.lpstrFilter = L"PNG\0*.png\0JPEG\0*.jpg\0BMP\0*.bmp\0TIFF\0*.tif\0";
        ofn.lpstrFile = buf;
        ofn.nMaxFile = 32768;
        ofn.lpstrDefExt = L"png";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        if (!GetSaveFileNameW(&ofn)) { delete baked; return; }
        target = buf;
    }
    // write to a sibling temp file first, then replace, so a failed encode never
    // truncates the original.
    std::wstring tmp = target + L".xiaoupic.tmp" + pic::ext_of(target);
    bool ok = pic::save_bitmap(baked, tmp, 95, &err);
    if (ok) {
        if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            ok = false;
            err = L"写入被拒绝（文件只读或被占用）。请用「另存为」。";
            DeleteFileW(tmp.c_str());
        }
    }
    delete baked;
    if (!ok) {
        MessageBoxW(gHwnd, err.c_str(), L"小U看图 · 保存失败", MB_ICONWARNING);
        return;
    }
    set_status(L"已保存：" + pic::file_name_of(target));
    if (target != gPhotos[gSel].path) {
        // a new file appeared: refresh the folder listing but keep the current image
        std::vector<std::wstring> paths{target};
        open_paths(paths, 0);
    } else {
        Photo& p = gPhotos[gSel];
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(p.path.c_str(), GetFileExInfoStandard, &fad))
            p.bytes = ((unsigned long long)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
        if (p.thumb) { delete p.thumb; p.thumb = nullptr; p.tried = false; }
        InvalidateRect(gHwnd, nullptr, FALSE);
    }
}

// Bake the current crop into the working image (the crop becomes the new base,
// so rotate/flip afterwards behaves like a normal editor).
static void apply_crop() {
    if (!gGeo) return;
    int gw = (int)gGeo->GetWidth(), gh = (int)gGeo->GetHeight();
    Gdiplus::Rect r = gCropRect;
    r.X = cmax(0, cmin(r.X, gw - 2));
    r.Y = cmax(0, cmin(r.Y, gh - 2));
    if (r.X + r.Width > gw) r.Width = gw - r.X;
    if (r.Y + r.Height > gh) r.Height = gh - r.Y;
    if (r.Width < 2 || r.Height < 2) return;
    Bitmap* cropped = gGeo->Clone(r, PixelFormat32bppPARGB);
    if (!cropped) return;
    delete gOrig;
    gOrig = cropped->Clone(0, 0, cropped->GetWidth(), cropped->GetHeight(),
                           PixelFormat32bppPARGB);
    delete cropped;
    gRot = 0;
    gFlipH = gFlipV = false;
    gCropped = false;
    gCropMode = false;
    gCropRect = Gdiplus::Rect{};
    rebuild_geometry();
    InvalidateRect(gHwnd, nullptr, FALSE);
}

static void ensure_layout() {
    RECT rc{};
    GetClientRect(gHwnd, &rc);
    layout(rc.right, rc.bottom);
}

static void do_undo() {
    gRot = 0;
    gFlipH = gFlipV = false;
    gCropped = false;
    gCropMode = false;
    gBright = gContrast = gSat = 0;
    rebuild_geometry();
    InvalidateRect(gHwnd, nullptr, FALSE);
}

static void toggle_full() {
    gFull = !gFull;
    if (gFull) {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromWindow(gHwnd, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLongPtrW(gHwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(gHwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
    } else {
        SetWindowLongPtrW(gHwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPos(gHwnd, nullptr, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    }
    InvalidateRect(gHwnd, nullptr, TRUE);
}

static void show_filter_menu(POINT pt) {
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < 6; ++i)
        AppendMenuW(m, MF_STRING | (gFilter == i ? MF_CHECKED : 0), 3000 + i, kFilterNames[i]);
    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN, pt.x,
                                 pt.y, 0, gHwnd, nullptr);
    DestroyMenu(m);
    if (cmd >= 3000) {
        gFilter = cmd - 3000;
        rebuild_view(true);
        if (!gView.empty()) goto_view(gViewPos);
        InvalidateRect(gHwnd, nullptr, TRUE);
    }
}

static void run_openas(const std::wstring& file) {
    std::wstring cmd = L"rundll32.exe shell32.dll,OpenAs_RunDLL \"" + file + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

static void do_set_default() {
    std::wstring report;
    pic::install_assoc(&report, true);
    std::wstring target;
    if (gViewPos >= 0 && gViewPos < (int)gView.size()) target = gView[gViewPos];

    std::wstring msg = L"已把「小U看图」登记为图片打开方式（共 24 种格式）。\n" + report;
    if (!target.empty())
        msg += L"\n\n接下来系统会弹「你要如何打开这个文件？」：\n"
               L"1. 在列表里选「小U看图」\n"
               L"2. 勾上「始终使用此应用」\n"
               L"3. 点确定 —— 之后所有图片双击都会进小U看图。\n\n"
               L"（这是 Windows 10/11 的强制规则，任何看图软件都必须由用户点一次，"
               L"程序无法自己改写系统默认。）";
    else
        msg += L"\n\n请先打开一张图片，再点「设为默认」，我会直接弹系统的打开方式选择框。";
    MessageBoxW(gHwnd, msg.c_str(), L"小U看图 · 设为默认", MB_ICONINFORMATION);

    if (!target.empty()) run_openas(target);
    else ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
}

static void set_slider(int which, int x) {
    RECT tr = gL.sliders[which];
    int w = tr.right - tr.left;
    if (w <= 0) return;
    float t = (float)(x - tr.left) / w;
    t = cmax(0.f, cmin(1.f, t));
    int v = (int)std::lround(t * 200.f - 100.f);
    if (which == 0) gBright = v;
    else if (which == 1) gContrast = v;
    else gSat = v;
    InvalidateRect(gHwnd, nullptr, FALSE);
}

// ------------------------------------------------------------------ hit test

static bool in(const RECT& r, POINT p) { return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom; }

static int hit_button(POINT p) {
    for (int i = 0; i < B_COUNT; ++i)
        if (gL.btn[i].right > gL.btn[i].left && in(gL.btn[i], p)) return i;
    for (int i = 0; i < 5; ++i)
        if (in(gL.stars[i], p)) return B_STAR0 + i;
    return -1;
}

static int hit_film(POINT p) {
    if (!gL.hasFilm || !in(gL.film, p)) return -1;
    int tw = S(104), gap = S(8);
    int first = gFilmScroll / (tw + gap);
    first = cmax(0, first);
    int idx = first + (p.x - gL.film.left - S(6)) / (tw + gap);
    if (idx < 0 || idx >= (int)gView.size()) return -1;
    int local = (p.x - gL.film.left - S(6)) % (tw + gap);
    if (local > tw) return -1;
    return idx;
}

// ------------------------------------------------------------------ updater

static DWORD WINAPI upd_check_thread(LPVOID p) {
    int mode = (int)(INT_PTR)p;
    upd::Latest lt;
    std::wstring err;
    bool ok = upd::query_latest(L"XiaoUL", L"XiaoU-Pic", L"XiaoUPic.exe", &lt, &err);
    gUpdLatest = lt;
    gUpdOk = ok;
    gUpdErr = err;
    if (gHwnd) PostMessageW(gHwnd, WM_UPD_CHECK, (WPARAM)mode, 0);
    return 0;
}

static void upd_start_check(bool silent) {
    if (gUpdBusy) {
        set_status(L"正在检查更新，稍等…");
        return;
    }
    gUpdBusy = true;
    set_status(L"正在检查更新…");
    CreateThread(nullptr, 0, upd_check_thread, (LPVOID)(INT_PTR)(silent ? 2 : 1), 0, nullptr);
}

static DWORD WINAPI upd_apply_thread(LPVOID) {
    std::wstring tmp = upd::temp_file(L"XiaoUPic.new.exe");
    std::wstring err;
    std::wstring url = gUpdLatest.url;
    bool ok = upd::download_to(url, tmp, &err);
    gUpdErr = err;
    if (gHwnd) PostMessageW(gHwnd, WM_UPD_APPLY, ok ? 1 : 0, 0);
    return 0;
}

static void upd_begin_apply() {
    gUpdBusy = true;
    set_status(L"正在下载新版本…");
    CreateThread(nullptr, 0, upd_apply_thread, nullptr, 0, nullptr);
}

// ------------------------------------------------------------------ window proc

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: return 0;
        case WM_ERASEBKGND: return 1;
        case WM_UPD_CHECK: {
            int mode = (int)wp;
            gUpdBusy = false;
            if (!gUpdOk) {
                set_status(L"检查更新失败 · " + gUpdErr);
                if (mode != 2)
                    MessageBoxW(hwnd, (L"没能查到最新版本。\n\n" + gUpdErr).c_str(),
                                L"小U看图 · 更新", MB_OK | MB_ICONWARNING);
                return 0;
            }
            if (upd::compare_version(gUpdLatest.tag, upd::kVersion) <= 0) {
                gUpdTag.clear();
                set_status(std::wstring(L"已是最新版本 v") + upd::kVersion);
                return 0;
            }
            gUpdTag = gUpdLatest.tag;
            InvalidateRect(hwnd, &gL.bar, FALSE);
            if (mode == 2) {
                set_status(L"发现新版本 " + gUpdTag + L" · 点工具栏「更新」升级");
                return 0;
            }
            std::wstring msg2 = L"当前版本 v" + std::wstring(upd::kVersion) +
                                L"\n最新版本 " + gUpdTag +
                                L"\n\n现在下载并更新吗？装好后本程序会自动重启。";
            if (MessageBoxW(hwnd, msg2.c_str(), L"小U看图 · 发现新版本",
                            MB_YESNO | MB_ICONINFORMATION) == IDYES)
                upd_begin_apply();
            return 0;
        }
        case WM_UPD_APPLY: {
            gUpdBusy = false;
            if (!wp) {
                set_status(L"更新失败 · " + gUpdErr);
                MessageBoxW(hwnd, (L"下载新版本失败。\n\n" + gUpdErr).c_str(),
                            L"小U看图 · 更新失败", MB_OK | MB_ICONWARNING);
                return 0;
            }
            std::wstring tmp = upd::temp_file(L"XiaoUPic.new.exe");
            std::wstring err;
            set_status(L"正在替换程序…");
            if (upd::replace_self_and_restart(tmp, &err)) {
                save_store();
                PostQuitMessage(0);  // 更新器会在本进程退出后拉起新版本
                return 0;
            }
            MessageBoxW(hwnd, err.c_str(), L"小U看图 · 更新失败", MB_OK | MB_ICONERROR);
            set_status(L"更新失败 · 程序仍在原版本");
            return 0;
        }
        case WM_SIZE: InvalidateRect(hwnd, nullptr, TRUE); return 0;
        case WM_GETMINMAXINFO: {
            MINMAXINFO* mm = (MINMAXINFO*)lp;
            mm->ptMinTrackSize.x = S(1040);   // 工具栏（含「更新」）在更窄时会被挤到重叠
            mm->ptMinTrackSize.y = S(520);
            return 0;
        }
        case WM_TIMER: {
            if (wp == 1) {
                // lazy filmstrip thumbnails
                int made = 0;
                int tw = S(104);
                for (size_t i = 0; i < gView.size() && made < 2; ++i) {
                    Photo& p = gPhotos[gView[i]];
                    if (p.tried) continue;
                    p.tried = true;
                    Bitmap* src = pic::decode(p.path);
                    if (src) {
                        p.thumb = pic::make_thumb(src, tw);
                        delete src;
                    }
                    ++made;
                    InvalidateRect(hwnd, &gL.film, FALSE);
                }
                if (made == 0) KillTimer(hwnd, 1);
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ old = SelectObject(mem, bmp);
            paint(mem, rc);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ensure_layout();
            if (gDraggingSlider) { set_slider(gDragSlider, p.x); return 0; }
            if (gPanning) {
                gPanX += p.x - gPanStart.x;
                gPanY += p.y - gPanStart.y;
                gPanStart = p;
                gFit = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (gCropDragging) {
                float sc = 1.f;
                RECT d = image_rect(&sc);
                int x0 = (int)std::lround((cmin(gCropStart.x, p.x) - d.left) / sc);
                int y0 = (int)std::lround((cmin(gCropStart.y, p.y) - d.top) / sc);
                int x1 = (int)std::lround((cmax(gCropStart.x, p.x) - d.left) / sc);
                int y1 = (int)std::lround((cmax(gCropStart.y, p.y) - d.top) / sc);
                if (gGeo) {
                    x0 = cmax(0, cmin(x0, (int)gGeo->GetWidth() - 1));
                    y0 = cmax(0, cmin(y0, (int)gGeo->GetHeight() - 1));
                    x1 = cmax(0, cmin(x1, (int)gGeo->GetWidth()));
                    y1 = cmax(0, cmin(y1, (int)gGeo->GetHeight()));
                }
                gCropRect = Gdiplus::Rect(x0, y0, x1 - x0, y1 - y0);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            int h = hit_button(p);
            if (h != gHover) {
                gHover = h;
                InvalidateRect(hwnd, &gL.bar, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            SetCapture(hwnd);
            ensure_layout();
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (in(gL.canvas, p) && gGeo) {
                if (gCropMode) {
                    gCropDragging = true;
                    gCropStart = p;
                    gCropRect = Gdiplus::Rect(0, 0, 0, 0);
                    return 0;
                }
                gPanning = true;
                gPanStart = p;
                return 0;
            }
            if (gL.hasPanel && in(gL.panel, p)) {
                for (int i = 0; i < 3; ++i)
                    if (gEdit && p.y >= gL.sliders[i].top - S(10) &&
                        p.y <= gL.sliders[i].bottom + S(10) && p.x >= gL.sliders[i].left - S(8) &&
                        p.x <= gL.sliders[i].right + S(8)) {
                        gDraggingSlider = true;
                        gDragSlider = i;
                        set_slider(i, p.x);
                        return 0;
                    }
            }
            int idx = hit_film(p);
            if (idx >= 0) {
                goto_view(idx);
                return 0;
            }
            int h = hit_button(p);
            if (h < 0) return 0;
            switch (h) {
                case B_OPEN: do_open_file(); break;
                case B_FOLDER: do_open_folder(); break;
                case B_PREV: goto_view(gViewPos - 1); break;
                case B_NEXT: goto_view(gViewPos + 1); break;
                case B_PICK: set_flag(1); break;
                case B_REJECT: set_flag(-1); break;
                case B_UNFLAG: if (gSel >= 0) { gPhotos[gSel].flag = 0; save_store(); } break;
                case B_FILTER: {
                    POINT sp = p;
                    ClientToScreen(hwnd, &sp);
                    show_filter_menu(sp);
                    break;
                }
                case B_EDIT: gEdit = !gEdit; if (gEdit) gInfo = false; break;
                case B_INFO: gInfo = !gInfo; if (gInfo) gEdit = false; break;
                case B_FILM: gFilm = !gFilm; break;
                case B_FULL: toggle_full(); break;
                case B_UPDATE: upd_start_check(false); break;
                case B_DEFAULT: do_set_default(); break;
                case B_ROTL: gRot -= 90; rebuild_geometry(); break;
                case B_ROTR: gRot += 90; rebuild_geometry(); break;
                case B_FLIPH: gFlipH = !gFlipH; rebuild_geometry(); break;
                case B_FLIPV: gFlipV = !gFlipV; rebuild_geometry(); break;
                case B_CROP: gCropMode = !gCropMode; if (!gCropMode) gCropRect = Gdiplus::Rect{}; break;
                case B_UNDO: do_undo(); break;
                case B_SAVE: do_save(false); break;
                case B_SAVEAS: do_save(true); break;
                default:
                    if (h >= B_STAR0 && h <= B_STAR0 + 4) {
                        int want = h - B_STAR0 + 1;
                        set_rating(gSel >= 0 && gPhotos[gSel].rating == want ? want - 1 : want);
                    }
                    break;
            }
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        case WM_LBUTTONUP:
            ReleaseCapture();
            if (gDraggingSlider) { gDraggingSlider = false; }
            if (gCropDragging) {
                gCropDragging = false;
                if (gCropRect.Width < 4 || gCropRect.Height < 4)
                    gCropRect = Gdiplus::Rect{};
            }
            gPanning = false;
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &p);
            ensure_layout();
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (gL.hasFilm && in(gL.film, p)) {
                gFilmScroll += delta > 0 ? -S(112) : S(112);
                int maxScroll = cmax(0, (int)((int)gView.size() * (S(104) + S(8)) -
                                                (int)(gL.film.right - gL.film.left)));
                gFilmScroll = cmax(0, cmin(maxScroll, gFilmScroll));
                InvalidateRect(hwnd, &gL.film, FALSE);
                return 0;
            }
            if (!gGeo) return 0;
            float sc = 1.f;
            image_rect(&sc);
            float nz = sc * (delta > 0 ? 1.15f : 1.f / 1.15f);
            nz = cmax(0.02f, cmin(32.f, nz));
            // Keep the pixel under the cursor anchored while zooming.
            float cx = (float)(gL.canvas.left + (gL.canvas.right - gL.canvas.left) / 2);
            float cy = (float)(gL.canvas.top + (gL.canvas.bottom - gL.canvas.top) / 2);
            float dx = p.x - cx, dy = p.y - cy;
            gPanX = (int)std::lround(dx * (1.f - nz / sc) + gPanX * (nz / sc));
            gPanY = (int)std::lround(dy * (1.f - nz / sc) + gPanY * (nz / sc));
            gFit = false;
            gZoom = nz;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            if (gFull) { toggle_full(); return 0; }
            gFit = !gFit;
            if (gFit) { gZoom = 1.f; gPanX = gPanY = 0; }
            else gZoom = 1.f;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_KEYDOWN: {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            switch (wp) {
                case VK_LEFT: case VK_PRIOR: goto_view(gViewPos - 1); return 0;
                case VK_RIGHT: case VK_NEXT: goto_view(gViewPos + 1); return 0;
                case VK_HOME: goto_view(0); return 0;
                case VK_END: goto_view((int)gView.size() - 1); return 0;
                case VK_SPACE: toggle_full(); return 0;
                case VK_TAB: gFilm = !gFilm; InvalidateRect(hwnd, nullptr, TRUE); return 0;
                case VK_ESCAPE:
                    if (gCropMode) { gCropMode = false; gCropRect = Gdiplus::Rect{}; }
                    else if (gFull) toggle_full();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                case VK_RETURN:
                    if (gCropMode && gCropRect.Width > 1 && gCropRect.Height > 1) {
                        apply_crop();
                        set_status(L"已裁剪 · Ctrl+S 保存");
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                case 'S':
                    if (ctrl) do_save(shift);
                    return 0;
                case 'Z':
                    if (ctrl) do_undo();
                    return 0;
                case 'P': set_flag(1); maybe_advance(); InvalidateRect(hwnd, nullptr, FALSE); return 0;
                case 'X': set_flag(-1); maybe_advance(); InvalidateRect(hwnd, nullptr, FALSE); return 0;
                case 'U': if (gSel >= 0) { gPhotos[gSel].flag = 0; save_store(); } maybe_advance(); InvalidateRect(hwnd, nullptr, FALSE); return 0;
                case 'A':
                    gAutoAdvance = !gAutoAdvance;
                    set_status(gAutoAdvance ? L"打分后自动前进：开" : L"打分后自动前进：关");
                    return 0;
                case 'E': gEdit = !gEdit; if (gEdit) gInfo = false; InvalidateRect(hwnd, nullptr, TRUE); return 0;
                case 'I': gInfo = !gInfo; if (gInfo) gEdit = false; InvalidateRect(hwnd, nullptr, TRUE); return 0;
                case 'F': gFit = true; gPanX = gPanY = 0; InvalidateRect(hwnd, nullptr, FALSE); return 0;
                case 'G': gFit = false; gZoom = 1.f; gPanX = gPanY = 0; InvalidateRect(hwnd, nullptr, FALSE); return 0;
                case 'C': if (gGeo) { gCropMode = !gCropMode; gCropRect = Gdiplus::Rect{}; InvalidateRect(hwnd, nullptr, FALSE); } return 0;
                case VK_OEM_PLUS: case VK_ADD: gZoom = cmin(32.f, (gFit ? 1.f : gZoom) * 1.2f); gFit = false; InvalidateRect(hwnd, nullptr, FALSE); return 0;
                case VK_OEM_MINUS: case VK_SUBTRACT: gZoom = cmax(0.02f, (gFit ? 1.f : gZoom) / 1.2f); gFit = false; InvalidateRect(hwnd, nullptr, FALSE); return 0;
                default: break;
            }
            if (wp >= '0' && wp <= '5') {
                set_rating(wp - '0');
                maybe_advance();
                return 0;
            }
            return 0;
        }
        case WM_DROPFILES: {
            HDROP hd = (HDROP)wp;
            UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
            std::vector<std::wstring> paths;
            for (UINT i = 0; i < n; ++i) {
                wchar_t buf[32768]{};
                DragQueryFileW(hd, i, buf, 32768);
                paths.push_back(buf);
            }
            DragFinish(hd);
            if (!paths.empty()) open_paths(paths, 0);
            return 0;
        }
        case WM_CLOSE:
            save_store();
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default: break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ------------------------------------------------------------------ entry

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
    gInst = inst;
    SetProcessDPIAware();
    {
        HDC dc = GetDC(nullptr);
        gDpi = GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(nullptr, dc);
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // /assoc 登记文件关联（可加 /quiet 不弹窗），/unassoc 取消
    {
        int ac = 0;
        LPWSTR* av = CommandLineToArgvW(GetCommandLineW(), &ac);
        bool doAssoc = false, doUnassoc = false, quiet = false;
        for (int i = 1; av && i < ac; ++i) {
            if (_wcsicmp(av[i], L"/assoc") == 0) doAssoc = true;
            else if (_wcsicmp(av[i], L"/unassoc") == 0) doUnassoc = true;
            else if (_wcsicmp(av[i], L"/quiet") == 0) quiet = true;
        }
        if (av) LocalFree(av);
        if (doAssoc || doUnassoc) {
            std::wstring rep;
            if (doAssoc) pic::install_assoc(&rep, true);
            else pic::remove_assoc(&rep);
            if (!quiet)
                MessageBoxW(nullptr, rep.c_str(), L"小U看图 · 文件关联", MB_OK | MB_ICONINFORMATION);
            CoUninitialize();
            return 0;
        }
    }

    Gdiplus::GdiplusStartupInput gi;
    Gdiplus::GdiplusStartup(&gToken, &gi, nullptr);

    gFUi = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                       OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH, L"Microsoft YaHei UI");
    gFSm = CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                       OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH, L"Microsoft YaHei UI");
    gFTitle = CreateFontW(-S(16), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH, L"Microsoft YaHei UI");
    gFStar = CreateFontW(-S(18), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH, L"Segoe UI Symbol");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"XiaoUPicWnd";
    RegisterClassExW(&wc);

    int w = S(1280), h = S(820);
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.left + ((wa.right - wa.left) - w) / 2;
    int y = wa.top + ((wa.bottom - wa.top) - h) / 2;
    gHwnd = CreateWindowExW(WS_EX_ACCEPTFILES, L"XiaoUPicWnd",
                            L"小U看图", WS_OVERLAPPEDWINDOW | WS_VISIBLE, x, y, w, h,
                            nullptr, nullptr, inst, nullptr);
    if (!gHwnd) return 1;
    {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(gHwnd, 20, &dark, sizeof(dark));
    }
    DragAcceptFiles(gHwnd, TRUE);

    // command line: files and/or a folder
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> files;
    bool wantEdit = false;
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (_wcsicmp(argv[i], L"/edit") == 0 || _wcsicmp(argv[i], L"-edit") == 0) {
                wantEdit = true;
                continue;
            }
            DWORD a = GetFileAttributesW(argv[i]);
            if (a == INVALID_FILE_ATTRIBUTES) continue;
            files.push_back(argv[i]);
        }
        LocalFree(argv);
    }
    if (wantEdit) gEdit = true;
    if (!files.empty()) open_paths(files, 0);
    else {
        // no arguments: show the folder of the last session? keep it simple — empty state
        rebuild_view(false);
    }
    SetTimer(gHwnd, 1, 40, nullptr);

    // 自更新：清掉上次替换留下的 .old，再静默查一次新版本
    upd::cleanup_old();
    upd_start_check(true);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    save_store();
    for (auto& p : gPhotos)
        if (p.thumb) delete p.thumb;
    clear_image();
    Gdiplus::GdiplusShutdown(gToken);
    CoUninitialize();
    return 0;
}
