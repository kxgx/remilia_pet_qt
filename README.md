# 蕾米埃尔桌宠 (Remilia Pet)

> ⚠️ **本分支（`dev`）为实验功能分支**：在手柄键位显示 + 音乐信息显示基础上开发，
> **实验功能仅支持 Windows**（XInput/DirectInput 手柄轮询、系统媒体控制 SMTC）。
> macOS / Linux / FreeBSD 可正常编译运行（实验功能为空实现），但无手柄/音乐显示。
> 稳定版在 `master` 分支；本分支推送不触发 CI（build.yml 仅 master、`v*` tag、PR 触发）。

基于 Qt6 的桌面宠物程序，支持 GIF 动画播放、抽卡、随机画画、闹钟计时等功能。

- **原作者**：[b站诉说新语](https://www.bilibili.com/video/BV1M13h6AEHr)
- **移植优化**：[b站星光-k](https://www.bilibili.com/video/BV1T5uF6KEas)（使用 AI 工具）

## 功能概览

- **桌面宠物**：GIF 动画与状态机、抽卡、随机画画、闹钟计时、音量控制、多屏位置保存
- **资源可替换**：GIF / 音效 / 卡片 / 画作 / 作者图均可通过外部目录覆盖，内置资源管理器、文件浏览器与即时重载；支持动态追加卡片/画作 → [资源替换](docs/资源替换.md)
- **键位显示**：键盘按键气泡、独立置顶开关、随宠物缩放/移动贴靠 → [键位显示](docs/键位显示.md)
- **实验功能（仅本分支，Windows）**：手柄键位显示 + 音乐信息显示 → [实验功能](docs/实验功能.md)
- **多平台**：Windows / macOS / Linux 原生包；Windows x64 另提供单文件全静态版

## 下载与安装

从 [Releases](https://github.com/kxgx/remilia_pet_qt/releases) 下载对应平台产物：

| 平台 | 产物 | 说明 |
|------|------|------|
| Windows | x64：动态 zip / 静态 Setup / 静态便携 zip；ARM64：动态 zip | 动态版需 VC++ 可再发行组件（[x64](https://aka.ms/vs/17/release/vc_redist.x64.exe) / [ARM64](https://aka.ms/vs/17/release/vc_redist.arm64.exe)）；静态版仅 x64、无需额外依赖 |
| macOS | `.dmg`（x86_64 / arm64） | 要求 macOS 14.4+；首次打开见 [安装说明](docs/安装说明.md#macos-安装说明) |
| Linux | `.deb` / `.rpm` / `.tar.gz`（x64 / arm64） | 安装与系统要求见 [安装说明](docs/安装说明.md#linux-安装说明) |

- 运行环境、产物说明与安装步骤见 [安装说明](docs/安装说明.md)。

## 构建与发布

- 构建、CI 与发布流程见 [构建与发布](docs/构建与发布.md)；Windows 静态版本地构建见 [静态编译](docs/静态编译.md)；开发/编码约束见 [项目约束文件](docs/项目约束文件.md)。

## 文档索引

| 文档 | 内容 |
|------|------|
| [安装说明](docs/安装说明.md) | Windows 运行环境、macOS Gatekeeper 处理、Linux 各包安装与系统要求 |
| [资源替换](docs/资源替换.md) | 资源目录与优先级、替换规则、资源管理窗口、内嵌浏览器、动态新增卡片/画作 |
| [键位显示](docs/键位显示.md) | 键盘键位气泡、置顶规则与平台授权 |
| [实验功能](docs/实验功能.md) | 手柄键位显示、音乐信息显示（仅 dev、仅 Windows） |
| [静态编译](docs/静态编译.md) | 单文件全静态 EXE：环境、产物、本地构建步骤与安装器 |
| [构建与发布](docs/构建与发布.md) | Actions 工作流、门禁、编译矩阵、版本标签与发布流程 |
| [项目约束文件](docs/项目约束文件.md) | 53 项自动检查与编码/构建/发布约束 |
| [AGENTS.md](AGENTS.md) | AI 协作、归因与事实要求 |
