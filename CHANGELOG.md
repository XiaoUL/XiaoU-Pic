# 更新日志 · 小U 看图

> 一个版本一节，标题只写版本号，内容只写这个版本自己的改动。新版本在上。

## v1.1.0

2026-12-27

### 新增

- **自动检查更新**：每次启动在后台静默查一次 GitHub 最新 Release；发现新版本时只在状态栏提示「发现新版本 vX · 点工具栏「更新」升级」，不打断看片
- **工具栏「更新」按钮**：手动查一次；有新版本时按钮文字变蓝并带圆点（`更新 ●`），点击后给出「当前版本 / 最新版本」确认框
- **一键更新**：确认后下载新版 exe 到 `%TEMP%`，校验 MZ 头和体积（防止把错误页当程序），然后改名替换自身并自动重启；配置、评级记录与文件关联都不会动
- **失败安全**：下载或替换失败只在对话框里报错，原程序原样保留；替换中途出错会把旧 exe 改回来
- **清理残留**：启动时删除上次更新留下的 `XiaoUPic.exe.old`

### 变更

- 最小窗口宽度 760 → 1040：工具栏多了「更新」后，太窄会把右侧按钮挤到重叠

### 实现

- 查版本走 `api.github.com/repos/XiaoUL/XiaoU-Pic/releases/latest`，取 `tag_name` 与 `browser_download_url`；版本按数字逐段比较（`1.3.10 > 1.3.5` 也正确）
- 下载走 WinHTTP，自动跟随 GitHub 的 302 到对象存储；只新增 `src/update.cpp`、`src/update.hpp`，编译多链一个 `-lwinhttp`
- 替换利用「运行中的 exe 以 FILE_SHARE_DELETE 打开」这个特性：先把自己改名成 `.old`，再把新版放回原名，最后由一个隐藏的 PowerShell 等本进程退出后拉起新版

## v1.0.0

2026-12-27

### 看图

- 单文件 `XiaoUPic.exe`，C++17 / Win32 / GDI+，静态链接，无运行时依赖
- GDI+ 与系统 WIC 双解码，覆盖 24 种图片扩展名
- 滚轮缩放、空格拖动平移、双击 1:1、`F` 全屏
- 读图不占用文件句柄（`CreateFile → SHCreateMemStream → FromStream → Clone`），编辑后能直接覆盖保存

### 选片

- 胶片栏缩略图（后台按需生成，第一次看图片目录时缓存）
- 五星评级、保留 / 排除旗标，评级与旗标存 `%APPDATA%\XiaoU Pic\ratings.txt`
- 筛选：全部 / 已评星 / 待评 / 已标旗 / 已排除
- `A` 键开关「打分后自动前进」，打完分自动跳下一张，对齐 Lightroom Classic 的刷片节奏
- 窗口内拖放文件或文件夹，支持命令行直接指定

### 编辑

- 旋转（左右 90°）、水平 / 垂直翻转
- 裁剪：拖动框选 + `Enter` 确认
- 亮度 / 对比度 / 饱和度
- 撤销、保存（覆盖原文件）、另存为

### 文件关联

- 登记 ProgId `XiaoUPic.Image`、`Applications\XiaoUPic.exe`、`SystemFileAssociations\image\shell\XiaoUPic`、各扩展名 `OpenWithList` / `OpenWithProgids`
- 清理指向已卸载程序的失效 `UserChoice`（这正是 `.png` 双击没反应的典型原因），改前备份到 `%APPDATA%\XiaoU Pic\assoc-backup-*.txt`
- 「设为默认」直接弹出系统打开方式选择框：Windows 10/11 的默认程序带哈希保护，只能由用户确认一次
- 命令行 `/assoc`、`/unassoc`、`/quiet`，供安装器或脚本静默调用

## 待办

- 批量处理（批量改尺寸 / 批量导出 / 批量评级）
- 目录树与目录间快速跳转
- 预设与编辑参数保存、复制粘贴编辑
- HEIC / PSD 自带解码器，不再依赖系统
- 与 XiaoU Desk 的收纳库联动：在收纳库里直接以本程序打开
