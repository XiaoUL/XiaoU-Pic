# 更新日志 · 小U 看图

版本号遵循 [语义化版本](https://semver.org/lang/zh-CN/)：`主版本.次版本.修订号`。
主版本：界面或文件关联行为有破坏性变化；次版本：新增功能；修订号：只修 bug。

## 版本速览

| 版本 | 日期 | 主题 |
| --- | --- | --- |
| v1.0.0 | 2026-12-27 | 首个版本：看图 + LRC 式选片 + 编辑 + 全格式关联 |

---

## v1.0.0 — 首个版本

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
