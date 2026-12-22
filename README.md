# 蕾米埃尔桌宠 (Remilia Pet)

> ⚠️ **本分支（`dev`）为实验功能分支**：在手柄键位显示 + 音乐信息显示基础上开发，
> **实验功能仅支持 Windows**（XInput/DirectInput 手柄轮询、系统媒体控制 SMTC）。
> macOS / Linux / FreeBSD 可正常编译运行（实验功能为空实现），但无手柄/音乐显示。
> 稳定版在 `master` 分支；本分支的推送不触发 CI（build.yml 仅 master/tag/PR 触发）。

基于 Qt6 的桌面宠物程序，支持 GIF 动画播放、抽卡、随机画画、闹钟计时等功能。

- **原作者**：[b站诉说新语](https://www.bilibili.com/video/BV1M13h6AEHr)
- **移植优化**：[b站星光-k](https://www.bilibili.com/video/BV1T5uF6KEas)（使用 AI 工具）

## 资源文件替换

将自定义文件放入以下任一位置即可替换内置资源（按优先级查找）：
1. **用户数据目录** `resources/` — 推荐，各平台均保证可写
2. **程序根目录** `resources/` — 便携/静态版直接放旁边
3. **程序根目录** `资源/` — 中文目录名

右键菜单「📁 资源替换」可查看替换状态和管理文件。

### 目录结构

```
（以用户数据目录为例，Linux: ~/.local/share/RemiliaPet/）
resources/          ← 替换资源根目录（也支持中文名"资源"）
  gif/              ← GIF 动画替换
    idle.gif
    click.gif
    ...
  audio/            ← 音效替换 (.wav)
    start.wav
    ...
  cards/            ← 卡片替换
    card_1.png
    ...
  drawing/          ← 画作替换
    drawing_1.png
    author.png
```

### 替换规则

| 资源类别 | 数量 | 后缀 | 命名要求 |
|---------|------|------|---------|
| GIF 动画 | 6 | .gif | 文件名完全匹配 (idle/click/drag/sleep/draw/result) |
| 音效 | 7 | .wav | 文件名完全匹配 (start/draw/drawing/result/reset/alarm/clock) |
| 卡片 | 55 | .png | card_N (N=1~55) |
| 画作 | 15 | .png | drawing_N (N=1~15) |
| 作者图 | 1 | .png | author |

### 资源管理窗口

右键菜单 -> 「📁 资源替换」打开管理侧窗：
- **替换** — 弹出文件选择框，选取外部文件直接替换对应资源
- **全部替换** — 选取一个目录，自动扫描同名文件批量替换
- **打开** — 弹出内嵌文件浏览器查看对应资源子目录
- **删除** — 删除替换文件，恢复为内置资源
- 状态显示：绿色「已替换」或灰色「默认」

### 内嵌文件浏览器

「打开」按钮不再依赖系统文件管理器，改为应用内嵌浏览器（InAppFileDialog）：
- **无外部依赖** — 纯 Qt (QFileSystemModel + QTreeView)，所有平台一致（无需 dbus/xdg-open/GLib）
- **导航** — 向上/后退/前进/主页按钮，浏览历史可回退
- **路径跳转** — 点击路径标签可直接输入目标路径（无效路径弹提示）
- **双击打开/进入** — 双击文件用系统默认应用打开，双击目录进入
- **排序** — 表头点击按名称/大小/类型/日期排序
- **状态栏** — 底部显示条目数与选中数
- **新建** — 工具栏/右键菜单新建文件或文件夹，创建后自动选中
- **搜索** — 顶部输入框按文件名实时过滤
- **拖拽导入** — 从外部拖拽文件/目录自动复制到当前目录（同名提示覆盖确认，悬停高亮目标行）
- **右键菜单** — 新建文件夹 / 新建文件 / 打开 / 删除 / 重命名 / 刷新
- **多选删除** — Ctrl/Shift 多选，批量删除带总数确认
- **即时生效** — 管理器内或外部文件管理器增删改文件后，程序立即重载对应 GIF/音频/尺寸（300ms 防抖），宠物换尺寸时所有打开窗口自动贴靠自适应，无需重启
- **快捷键** — F2 重命名、Delete 删除、F5 刷新、Enter 打开、Backspace/Alt+↑ 向上、Alt+←/→ 后退/前进、Esc 关闭
- **单实例** — 重复点击「打开」复用同一窗口，切换目录

### 新增卡片/画作资源

抽卡结果（`cards/card_N.png`）与随机画画（`drawing/drawing_N.png`）支持**动态增加**：
- 把 `card_56.png`、`card_57.png`…（或 `drawing_16.png`…）放进对应子目录，宠物马上能抽到——编号需**连续**（从内置数量 +1 开始）
- 资源替换窗口会自动列出新增编号的行，可继续替换/删除

### 键盘键位显示

右键菜单 / 托盘菜单 →「⌨ 键位显示」开关：
- 宠物上方弹出粉色圆框，显示当前按下的键（空格、回车、方向键等都会显示），2 秒无输入自动隐藏
- 右键菜单/托盘另有「⌨ 键位显示置顶」开关（独立于全局置顶）：全局置顶关闭时，开启它键位窗口仍单独保持置顶；全局置顶开启时所有窗口置顶，开关自然不冲突
- 状态自动保存，下次启动保持；随宠物缩放联动
- **macOS**：需在「系统设置 → 隐私与安全 → 辅助功能（输入监控）」中授权本应用，否则无显示
- **Linux**：基于 X11 轮询，XWayland 正常；纯 Wayland 会话无显示

### 手柄键位显示 + 音乐信息显示（实验性，仅 Windows）

与「⌨ 键位显示」共用同一开关（右键菜单 / 托盘菜单），开启后键盘气泡 / 手柄图 / 手柄文字气泡 / 音乐窗联动：

- **手柄键位显示**：程序绘制的手柄图 + 独立文字气泡（贴手柄图左侧）双窗显示，按下按键即时高亮（A/B/X/Y、方向键、肩键/扳机、摇杆方向、L3/R3 等），与键盘气泡并排；2 秒无输入自动隐藏，手柄断开时手柄图立即隐藏、文字气泡提示「手柄未连接」2 秒后自动隐藏
- **音乐信息显示**：独立窗口显示系统当前播放媒体的**标题 / 歌手 / 专辑 / 专辑封面 / 播放状态 / 时间与进度条**（Windows 系统媒体控制 SMTC，兼容浏览器、网易云、Spotify、Windows Media Player 等接入 SMTC 的播放器）；长标题自动**跑马灯滚动**显示；无播放内容时自动隐藏
- 手柄支持 **XInput**（Xbox 及兼容手柄，Steam 虚拟的 PS/Switch 手柄）与 **DirectInput**（旧式/杂牌手柄，通用尽力映射；按实际量程归一化，首次输入变化后显示，过滤恒值幽灵设备；开启后新插 DI 设备需重开开关）；零新依赖（XInput 动态加载系统 DLL，音乐信息使用 Windows SDK 自带 C++/WinRT 头文件）
- 置顶规则与键位气泡一致，随宠物缩放/移动自动贴靠

### 查找优先级

三级备选查找：**用户数据目录** → **程序根目录** `resources/` → **程序根目录** `资源/`。找到第一个存在的即用，启动时自动创建缺失的子目录。

## GitHub Actions 自动构建

本仓库包含 3 个 CI 工作流：

| 工作流 | 触发条件 | 职责 |
|--------|---------|------|
| [build.yml](.github/workflows/build.yml) | push master / PR / tag `v*`（.md 不触发；非代码变更跳过编译矩阵） | 唯一主流水线：**53 项约束检查 + DeepSec 漏洞审查 + clang-format 门禁**（任一不通过即终止编译）→ 全平台编译矩阵 → 发布（仅 tag） |
| [dev.yml](.github/workflows/dev.yml) | 手动触发 | Linux AppImage 开发测试（含 GStreamer） |
| [sync.yml](.github/workflows/sync.yml) | push master / 手动 | 多仓同步：GitHub → 极狐 GitLab + Gitee（含 tag 同步） |

> 纯 .md 文档变更通过 `paths-ignore` 完全不触发；仅工作流/格式配置等非代码变更只跑 53 项检查 + DeepSec 门禁（编译矩阵自动跳过）；代码变更照常全流程编译，**tag 恒编译**。

### 门禁（编译前）

- **53 项约束检查**（checks job）：QSettings/资源路径/窗口缩放/位置锚点/发布 job 安全护栏等，见 `docs/项目约束文件.md`
- **DeepSec 漏洞审查**（deepsec job）：全仓库 L1（幻觉包/硬编码密钥/不安全配置）+ L2（轻量 SAST）扫描，critical 发现即失败
- **clang-format 风格检查**：全量 `--dry-run --Werror`（配置在 `.clang-format`）
- 9 个编译 job 均 `needs` 门禁——检查不过，编译一步都不会启动；仅 .md/工作流等非代码变更时编译矩阵自动跳过（tag 恒编译）

### 编译矩阵

| 平台 | 架构 | Runner | 说明 |
|------|------|--------|------|
| Windows | x64 | windows-2022 | aqtinstall Qt 6.12.1 动态版 + 源码构建 Release-only 静态 Qt SDK（Actions 缓存）的静态版 |
| Windows | ARM64 | windows-11-arm | install-qt-action（自动处理宿主工具依赖） |
| macOS | x64 (Intel) | macos-26-intel | install-qt-action Qt 6.12.1 官方 universal2（Homebrew qt 6.12.1 已无 Intel bottle） |
| macOS | ARM64 | macos-latest | install-qt-action Qt 6.12.1 官方 universal2（Homebrew 仅用于 Ninja/create-dmg） |
| Linux | x86_64 / ARM64 | ubuntu-latest / ubuntu-26.04-arm | apt Qt（Ubuntu 26.04 为 Qt 6.10.2；其余发行版随容器矩阵）；dpkg-deb + alien 打包 deb/rpm + 便携 tar.gz |
| Linux 15 发行版矩阵 | x86_64 / ARM64 | 容器内编译检查 | Debian stable/testing、Fedora latest/rawhide、openSUSE Tumbleweed、Arch、Ubuntu latest/devel（仅编译检查，不打包） |
| FreeBSD | x86_64 | vmactions VM | pkg Qt，编译检查 |

所有编译平台均开启 `-DCMAKE_COMPILE_WARNING_AS_ERROR=ON`（警告即失败）。

> **已知限制**：
> - **Arch Linux**：发行版矩阵仅编译检查，不打包 `.pkg.tar.zst`，用户下载便携版 `.tar.gz`
> - **Flatpak**：清单保留在 `deploy/linux/` 备用，暂未接入 CI

### 发布正式版

推送 `v` 开头的标签（如 `v1.0.10`）自动触发全平台构建并创建 GitHub Release：

- 动态版标记 **Latest**（`make_latest: true`），静态版不标记
- 发布产物附 `sums.txt`（Build 版本头 + sha256 校验和）与 `changelog.txt`（最近 15 条变更）
- 每次运行的「全平台编译通过」job 会输出**编译摘要**（job summary：✅ 通过 / 跳过 / ❌ 失败 表；非代码变更时注明矩阵跳过）
- 静态版与 Gitee Release 同步均在 GitHub 托管 runner 上完成，无需自托管 NAS
- `dev` 实验版标签沿用 `X.Y.Z-dev`（当前 `1.1.1-dev`，无 `v` 前缀；Release 标题 `v1.1.1-dev`，Pre-release，不占 Latest）；`v*` 稳定标签仅用于 `master`

## 静态编译版本

> 单文件全静态 EXE 保留。静态版直接在 GitHub 托管 `windows-2022` 上编译：首次（或缓存失效时）由 [`scripts/build-qt-static-sdk.ps1`](scripts/build-qt-static-sdk.ps1) 用 Release-only + 静态 CRT（`-static -static-runtime`）构建最小 Qt 6.12.1 静态 SDK（仅 qtbase，自带 zlib/png/jpeg/freetype/harfbuzz/pcre，关闭 OpenSSL/zstd），安装前缀约 0.37 GB 存入 Actions cache；之后恢复缓存，只编译应用。
>
> 磁盘：Qt 源码 + 构建树约 8.1 GB + SDK 0.37 GB，峰值约 8.5 GB；应用构建约 0.17 GB。GitHub 标准 Windows runner（约 14 GB 可用磁盘）足够，**无需 NAS / vcpkg / 自托管 runner**。缓存未命中时需完整构建 Qt（本机 16 线程 844 秒；4 核 runner 约几十分钟量级）；修改 Qt 版本、编译参数或 runner 工具集时请同步更新缓存 key（当前 `qt-static-6.12.1-msvc2022-release-v1`）。
>
> Windows 动态版通过 `aqtinstall` 安装 Qt 6.12.1；PyPI 3.3.0 尚不支持 Qt 6.11+ 的仓库结构，CI 固定到上游修复提交 `4c759852`（3.3.1.dev180）。Windows ARM64 使用 `install-qt-action` 的 `aqtsource` 安装同一提交，Qt 架构为 `win64_msvc2022_arm64`（`windows_arm64` 原生包），并按 `windows-11-arm` 当前 VS 2026 使用 `Visual Studio 18 2026` 生成器。

### 编译环境要求

| 工具 | 版本/说明 |
|------|----------|
| Visual Studio | 2022（含 MSVC v14.44 工具集 + Windows SDK 10.0.26100） |
| CMake | 3.16+ |
| Qt 源码 | 6.12.1 qtbase（脚本自动下载并校验 SHA256） |
| Ninja | 最新版（Qt configure 使用；GitHub runner 自带） |
| Inno Setup | 7.1.1（CI 固定安装；6.7.1 兼容；仅打包安装器时需要） |
| 磁盘空间 | 首次缓存未命中峰值约 8.5–9 GB（GitHub `windows-2022` 14 GB 足够）；缓存命中后不足 2 GB |

### 当前支持平台

| 平台 | 架构 | 状态 |
|------|------|------|
| Windows | x64 | ✅ 可编译（Release-only 最小静态 Qt SDK，单文件全静态） |
| Windows | ARM64 | ❌ 静态版仅 x64（ARM64 提供动态版） |

### 构建产物

| 产物 | 大小 | 说明 |
|------|------|------|
| 便携版 EXE | 约 42 MB | 单文件全静态（CRT/静态 Qt 全部链接进 EXE），无需 DLL，解压即用 |
| 便携版 ZIP | 约 58 MB | 压缩包，含 EXE 与安装器 |
| 安装器 Setup.exe | 约 28 MB | Inno Setup 打包，安装到 Program Files |

### 本地编译步骤

```powershell
# 1. 在 VS 2022 x64 开发者环境（vcvars64.bat）中构建静态 Qt SDK（首次缓存未命中需完整编译 Qt）
powershell -ExecutionPolicy Bypass -File scripts\build-qt-static-sdk.ps1 -Prefix C:/Qt/6.12.1-static
#    已有归档时可加：-SourceArchive <qtbase-everywhere-src-6.12.1.tar.xz>

# 2. 配置 CMake（静态 Qt SDK）
cmake -B build-static -S . -G "Visual Studio 17 2022" -T version=14.44 `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.12.1-static" `
  -DSTATIC_BUILD=ON `
  -DCMAKE_COMPILE_WARNING_AS_ERROR=ON

# 3. 编译
cmake --build build-static --config Release --parallel

# 4. （可选）打包安装器
#    Inno Setup 7.1.1 默认安装示例（6.7.1 亦兼容；按实际 iscc.exe 路径调整）
& "C:\Program Files\Inno Setup 7\ISCC.exe" /DBuildDir="build-static\Release" installer.iss
#    无管理员权限时可安装到用户目录（CI 同款）：
#    & innosetup-7.1.1-x64.exe /VERYSILENT /CURRENTUSER /SUPPRESSMSGBOXES /DIR="$env:LOCALAPPDATA\InnoSetup7" /NOICONS /NORESTART
#    然后 & "$env:LOCALAPPDATA\InnoSetup7\ISCC.exe" /DBuildDir="build-static\Release" installer.iss
```

构建输出在 `build-static/Release/` 目录，Inno Setup 安装器输出在 `Output/`。

## 运行环境

- **动态版本**（从 Actions 下载）：需要安装 [Visual C++ 可再发行组件](https://aka.ms/vs/17/release/vc_redist.x64.exe)
- **静态版本**（Actions 下载或本地编译）：无需额外依赖，直接运行

## macOS 安装说明

DMG 安装包使用 ad-hoc 自签名，未经过 Apple 公证。

> 系统要求：Qt 6.12.1 官方 macOS 包（universal2：x86_64 + arm64）要求 **macOS 14.4 或更高版本**；需要支持更旧 macOS 时请使用旧 Qt（如 6.8 LTS）另行构建。

### 首次打开时的报错

macOS Gatekeeper 会拦截未签名应用，提示：

> **"蕾米埃尔桌宠_Qt6" 已损坏，无法打开。 你应该将它移到废纸篓。**
>
> 或
>
> **无法验证开发者。"蕾米埃尔桌宠_Qt6" 来自身份不明的开发者。**

### 解决方法

> ⚠️ **macOS Sequoia (15.x) 及更新版本**：Apple 已禁用右键→打开绕过 Gatekeeper 的方式，请使用以下方法。

**方法一：系统设置放行（推荐，适用于 macOS Sequoia+）**
1. 双击 `.app` → 弹出警告 → 点击 **"完成"**
2. 打开 **系统设置 → 隐私与安全性**
3. 滚动到底部"安全性"区域，找到："已阻止「蕾米埃尔桌宠_Qt6」以保护 Mac"
4. 点击旁边的 **"仍要打开"** 按钮 → 输入密码确认
5. 之后双击即可正常启动

**方法二：终端解除隔离（所有版本通用）**
```
# 拖入 .app 后执行
xattr -d com.apple.quarantine /Applications/蕾米埃尔桌宠_Qt6.app
# 然后双击打开
```

**方法三：右键打开（仅限 macOS Sonoma 14.x 及更早版本）**
1. 在 Finder 中找到 `.app`
2. **右键点击** → 选择 **"打开"**
3. 在弹出的对话框中点击 **"打开"** 确认
4. 之后双击即可正常启动

## Linux 安装说明

提供三种原生包 + 便携版，覆盖所有主流发行版：

| 发行版 | 包格式 | 安装命令 |
|--------|--------|----------|
| Debian / Ubuntu | `.deb` | `sudo dpkg -i RemiliaPet_Qt6-linux-{x64,arm64}.deb` |
| Fedora / RHEL | `.rpm` | `sudo rpm -i RemiliaPet_Qt6-linux-{x64,arm64}.rpm` |
| Arch / Manjaro | `.tar.gz` 便携版 | 见下方说明 |
| 通用便携 | `.tar.gz` | `tar -xzf RemiliaPet_Qt6-linux-{x64,arm64}.tar.gz && ./AppRun` |

安装后：
- 命令行输入 `remilia-pet` 即可启动
- 系统应用菜单中会出现"蕾米埃尔桌宠"图标
- 开机自启已默认启用，取消：`sudo rm /etc/xdg/autostart/remilia-pet.desktop`

### 安装方式

#### Debian / Ubuntu（.deb）

```bash
# 安装
sudo dpkg -i RemiliaPet_Qt6-linux-x64.deb
# 如有缺失依赖，自动修复
sudo apt-get install -f
```

安装后立即启用开机自启，取消：`sudo rm /etc/xdg/autostart/remilia-pet.desktop`
卸载：`sudo dpkg --purge remilia-pet`

#### Fedora / RHEL（.rpm）

```bash
# 安装（推荐 dnf，自动解析依赖）
sudo dnf install RemiliaPet_Qt6-linux-x64.rpm
# 或用 rpm 原生命令
sudo rpm -i RemiliaPet_Qt6-linux-x64.rpm
```

卸载：`sudo dnf remove remilia-pet`

#### Arch / Manjaro

推荐使用**便携版（tar.gz）**，零依赖、解压即用：

```
# 下载并解压
wget https://github.com/kxgx/remilia_pet_qt/releases/latest/download/RemiliaPet_Qt6-linux-x64.tar.gz
tar -xzf RemiliaPet_Qt6-linux-x64.tar.gz
cd 解压目录

# 运行
./AppRun
```

> 系统已自带 Qt6 运行时库，便携版直接复用无需额外安装依赖。

#### 便携版（tar.gz）

```
tar -xzf RemiliaPet_Qt6-linux-x64.tar.gz
cd 解压目录 && ./AppRun
```

无需安装，适用任何 Linux 发行版。需要系统已安装 Qt6 运行时库。

### 系统要求

- **Debian/Ubuntu** ≥ 20.04（自动安装依赖）
- **Fedora** ≥ 36
- **Arch / Manjaro**：使用便携版 `.tar.gz` 解压即用（见上方说明）
- 其他发行版可用 `tar.gz` 便携版直接运行

> **音频**：使用 miniaudio + WAV（嵌入 QRC），无需 GStreamer / FFmpeg / Qt Multimedia。
> **显示**：默认使用 XCB（X11），Wayland 桌面通过 XWayland 兼容层自动适配。
