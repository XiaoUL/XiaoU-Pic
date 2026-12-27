# 小U 看图 · XiaoU Pic

独立的 Windows 看图 / 选片软件。C++17 + Win32 + GDI+ / WIC，静态链接，单文件 `XiaoUPic.exe`，无运行时依赖、无安装目录。

![c++17](https://img.shields.io/badge/C%2B%2B-17-blue) ![platform](https://img.shields.io/badge/platform-Windows%2010%2F11-lightgrey) ![license](https://img.shields.io/badge/license-MIT-green)

XiaoU Studio · v1.1.0

它不属于 XiaoU Desk 的内置功能，而是一个独立程序：XiaoU Desk 只保留调用入口，双击看图、编辑都交给它。

## 下载

到 [Releases](../../releases) 下 `XiaoUPic.exe` 直接双击运行，或从 XiaoU Desk 的安装包一起装上（安装器会把两个程序放到同一目录）。

## 怎么让它接管双击

1. 打开任意一张图片，点工具栏右侧 **「设为默认」**。
2. 系统弹出「你要如何打开这个文件？」。
3. 选 **小U看图** → 勾 **「始终使用此应用」** → 确定。

Windows 10/11 的默认程序带哈希保护，只允许用户本人确认一次，程序无法自己改写。点完之后所有图片双击都进本程序。
右键菜单里也有 **"用 小U看图 打开"**，可单次打开。

命令行：

```
XiaoUPic.exe /assoc /quiet      登记 24 种图片扩展名关联，并清理已卸载软件的失效关联
XiaoUPic.exe /unassoc /quiet    取消登记
XiaoUPic.exe <图片或文件夹>      直接打开
```

## 功能

**选片（对齐 Lightroom Classic）**
- 胶片栏缩略图、左右键切换、窗口内拖放文件或文件夹
- 五星评级 `1–5` / `0` 清星，旗标 `P` 保留 / `X` 排除 / `U` 清除
- 筛选：全部 / 已评星 / 待评 / 已标旗 / 已排除
- `A` 开关「打分后自动前进」，像 LRC 一样一路刷片
- 星级与旗标存在 `%APPDATA%\XiaoU Pic\ratings.txt`，纯文本可手改

**查看**
- 滚轮缩放、空格拖动平移、`F` 全屏、`T` 胶片栏、`I` 信息面板
- GDI+ 与系统 WIC 双解码；解码器缺失时明确报错，不会假死
- 读图走 `CreateFile → SHCreateMemStream → FromStream → Clone`，文件不被锁占，保存时能直接覆盖

**编辑**
- 左右旋转、水平 / 垂直翻转、裁剪（拖动 + `Enter`）
- 亮度 / 对比度 / 饱和度
- 撤销、保存（覆盖原文件）、另存为

**自动更新**
- 启动时后台静默查一次 GitHub 最新 Release，有新版本只在状态栏提示，不打断看片
- 工具栏「更新」手动检查；确认后自动下载、替换自身并重启，评级记录与文件关联都不会动

## 支持格式

png、apng、jpg、jpeg、jpe、jfif、gif、bmp、dib、ico、cur、tif、tiff、webp、heic、heif、avif、jxl、psd、svg、wmf、emf、tga、dds。

psd / svg / heic 等依赖系统解码器的格式，缺解码器时会明确提示。

## 快捷键

| 键 | 作用 |
| --- | --- |
| ← / → | 上一张 / 下一张 |
| 1–5 / 0 | 打星 / 清星 |
| P / X / U | 保留 / 排除 / 清除标记 |
| A | 打分后自动前进开关 |
| E | 编辑面板 |
| F / T / I | 全屏 / 胶片栏 / 信息 |
| Ctrl+O / Ctrl+Shift+O | 打开文件 / 打开文件夹 |
| Esc | 退出全屏、关闭裁剪或面板 |

## 构建

需要 MinGW-w64 GCC（[MSYS2](https://www.msys2.org/)）：

```
pacman -S --noconfirm mingw-w64-x86_64-gcc
build.bat
```

或手动：

```
g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -municode -mwindows -static -o XiaoUPic.exe ^
    main.cpp imgio.cpp assoc.cpp update.cpp ^
    -lgdiplus -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32 -lshlwapi -ldwmapi -lwindowscodecs -lwinhttp
```

注意：必须在同一命令行会话里先把 `C:\msys64\mingw64\bin` 加进 `PATH`，否则 g++ 会静默退出。

## 源码结构

| 文件 | 职责 |
| --- | --- |
| `main.cpp` | 窗口与交互：工具栏、画布、胶片栏、信息 / 编辑面板、评分与旗标、缩放平移、裁剪、拖放、命令行 |
| `update.cpp/.hpp` | 自更新：查 GitHub Release、比较版本、下载并替换自身后重启 |
| `imgio.cpp` | 扩展名表、自然排序、GDI+ / WIC 双解码、缩略图、编码保存 |
| `assoc.cpp` | 文件关联：ProgId、Applications、SystemFileAssociations、OpenWithList / OpenWithProgids、失效 UserChoice 清理、备份 |
| `pic.hpp` | 公共声明与 `cmin / cmax`（避开 `windows.h` 的 min/max 宏） |

## 说明

- 星级、旗标存 `%APPDATA%\XiaoU Pic\ratings.txt`；每次改关联前会把注册表状态备份到 `%APPDATA%\XiaoU Pic\assoc-backup-*.txt`
- 保存是直接覆盖原文件，重要照片请先备份或用「另存为」
- 无广告、无捆绑、无网络请求、无数据上传
- 批量处理、目录树、预设同步尚未实现，见 [CHANGELOG](CHANGELOG.md) 的待办

## 许可

MIT License © 2026 XiaoU Studio
