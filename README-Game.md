# Osmium Aleafy

本分支基于 OsmiumRemote/Osmium 的 master，应用版本为 **1.4.1**。连接前优先让两端使用相同版本。1.4.1 的云信令和中继已切换到 HTTPS。用 1.4.1 的 Linux Aleafy 连接 1.3.1 的 Windows 原版时，可能在开始传输画面前收到版本不兼容提示。

**同一台 Windows 主机有两个设备码时**，先保留原版在线，在 Linux Aleafy 中输入 **Osmium Aleafy** 窗口显示的新设备码和密码。原版设备码仍连接原版程序。需要对照画面效果时，先连通游戏版，再选择「原版」画面档位。切换档位会改变视频策略，信令版本保持不变。

游戏版沿用上游视频格式。可互连的版本混用时，游戏版主机优化采集、编码和发送，游戏版主控优化补包、解码和显示。原版主控沿用原有的接收策略和性能面板。要在详细 OSD 中查看主机各阶段耗时，两端都需要 Windows 游戏版。

## Windows x64 安装与升级

从 [GitHub Releases](https://github.com/zhuceyezi/Osmium/releases/latest) 下载 Windows x64 的 `Setup.exe`，用管理员权限安装。程序位于 `%ProgramFiles%\Osmium Aleafy`。默认安装虚拟 USB、虚拟显示器和 HIDMaestro 手柄驱动。登录后启动和开机受控是两个独立选项。

**全新安装**时，安装程序注册系统服务。需要开机受控时，在设置中启用并确认登录前可以连接。设备码、设置和日志按 Windows 用户保存在安装目录下的 **OsmiumData** 中，开机受控资料保存在同级 **ServiceProfile**。首次启动会从旧安装版目录 `%LOCALAPPDATA%\Programs\Osmium Game\OsmiumData` 迁移设置。从便携版切换时请重新核对设备码。

**与原版共存**时，两版分别保存设备码。系统只允许一份 OsmiumSvc。原版占用服务时，安装程序保留原版的服务。先在另一台设备验证 Aleafy 的普通连接，再安排切换。切换时请保留本地或其他远控入口，卸载原版，重新运行 Aleafy 安装程序以补齐服务和驱动，然后在设置中启用开机受控。

**升级**前，从系统托盘退出 Aleafy，运行新的安装程序。卸载会保留设备信息及共享驱动。分发时只发送安装包，避免泄露设备信息。便携 ZIP 可解压后运行 `Osmium.exe`，请保留 `portable.dat`，需要系统服务时使用正式安装版。

## Windows 游戏串流

打开 **设置 → 画面 → 游戏串流档位**，更改后重新连接。先在相同分辨率、帧率和码率下对比。

| 档位 | 适用场景 | Windows 主机使用 NVIDIA 硬件编码时 |
| --- | --- | --- |
| 原版 | 对照上游视频策略 | 使用原有配置 |
| 电竞（默认） | 快速转身、需要低延迟的游戏 | P1，带宽紧张时优先保帧率 |
| 均衡 | 动作和细节兼顾 | P3，空间自适应量化 |
| 画质 | 风景、文字和远处细节 | P4，空间自适应量化。局域网 HEVC 还启用四分之一分辨率双遍分析和恒定码率 |

游戏档位默认优先即时呈现。画面有撕裂时，在主控打开 **平滑呈现**。**优先保留画面中央细节** 适用于支持区域编码的 Intel QSV H.264 和 HEVC 主机。

在会话菜单的 **性能与状态OSD** 中打开显示，详细程度选择 **详细**。帧时间 P95/P99 越低，长帧越少。1% 低帧率在样本足够后显示。跳绘统计表示为追上新画面而暂缓绘制的次数，解码器仍会处理参考帧。主机采集、编码、发送与 QP 需要游戏版主机回传，QP 还取决于编码器支持。

## 从源码构建 Windows x64

准备包含 C++ 桌面组件的 Visual Studio、Windows SDK、.NET 10 SDK、Python 3 和 Rust MSVC 工具链。在开发者 PowerShell 中从仓库根目录执行。

```powershell
./scripts/setup-ffmpeg.ps1
msbuild native/osmium-engine/OsmiumEngine.vcxproj /m /p:Configuration=Release /p:Platform=x64
dotnet build src/Osmium.App/Osmium.App.csproj -c Release -r win-x64 -p:Platform=x64 -p:RuntimeIdentifiers=win-x64 -p:OsmiumWinUIGraphics=false
./scripts/package-windows-game.ps1 -OutputPath ../Osmium-Aleafy-win-x64.zip
```

请使用未启动过的干净构建目录。默认同时生成便携 ZIP 和同名的 **-Setup.exe** 安装程序。只需要便携版时加上 **-ZipOnly**。

制作安装程序需要 Inno Setup 6.7、Visual C++ x64 运行库及 WebView2 Evergreen 引导程序。脚本会查找本机 Inno Setup 和 Visual Studio 的可再发行文件，按需下载微软的 WebView2 引导程序，并验证两个微软文件的签名。可通过以下环境变量指定已有文件。

| 环境变量 | 指向的文件 |
| --- | --- |
| OSMIUM_ISCC | Inno Setup 的 ISCC.exe |
| OSMIUM_VCRUNTIME_X64 | Visual C++ 可再发行目录中的 x64 vcruntime140.dll |
| OSMIUM_WEBVIEW2_SETUP | MicrosoftEdgeWebview2Setup.exe |

如果已有干净的 Game 便携包，可单独运行打包脚本。

~~~powershell
./scripts/new-windows-game-installer.ps1 -ArchivePath ../Osmium-Aleafy-win-x64.zip
~~~

## Arch Linux x86_64

aleafy 源分发的 x86_64 包面向 AMD Zen 4（`znver4`）。在支持该指令集且已配置 aleafy 源的电脑上执行 `sudo pacman -Syu osmium-game`。在应用菜单打开 **Osmium Aleafy**，或运行 `osmium-game`。原版与游戏版分开保存设备信息和设置。登录凭据使用桌面环境的密钥环，请先解锁。

Linux 版默认启用游戏优化。主机依据往返延迟和丢包调整码率，网络好转后逐步恢复。主控会更早请求缺失的关键帧分片，画面排队时优先显示最新解码帧。Windows 的手动档位和详细性能面板仅在 Windows 版提供。

在 Arch 上从源码打包时，请使用保留符号链接的 Linux 检出目录，准备 Flutter 3.47.9、Rust、Clang、CMake、Ninja、Python 3、base-devel 和 PKGBUILD 中的运行库（FFmpeg 提供音视频库）。从仓库根目录执行。

```bash
git submodule update --init --recursive
export OSMIUM_LINUX_GAME=1
export OSMIUM_GAME_RELEASE=88
bash linux/flutter.sh pub get --enforce-lockfile
bash linux/flutter.sh build linux --release --no-pub
cd linux/arch
makepkg --cleanbuild
```

x86_64 发行构建默认给 C/C++ 和 Rust 组件指定 `znver4`。在其他 CPU 上做功能测试时，先设置 `export OSMIUM_GAME_CPU=generic`，再运行上述两条 Flutter 命令。通用构建保存在单独目录，PKGBUILD 仅读取 Zen 4 构建。

## Android

大多数手机和平板安装 `arm64-v8a` 包。使用 x86_64 系统的设备选择 `x86_64` 包。**Osmium Aleafy** 使用独立的包名 `com.osmium.osmium_mobile.game`，可以和原版共存。第一次使用时重新登录。浏览器授权后如果自动切到原版，返回游戏版即可继续等待登录结果。

游戏版在收到后续帧时会更早请求缺失的关键帧分片。解码器积压时，仍然解码参考帧，优先把最新画面送到屏幕。

从源码构建前，按上游移动端流程准备 Flutter、Android SDK、NDK 和 Rust，初始化 Git 子模块。正式签名配置放在未跟踪的 `mobile/android/key-game.properties` 中，使用 `storeFile`、`storePassword`、`keyAlias` 和 `keyPassword`。也可以通过 `OSMIUM_GAME_SIGNING_STORE` 和 `OSMIUM_GAME_SIGNING_PASSWORD` 提供别名为 `osmium-game` 的签名密钥，更新时沿用同一证书。

```bash
cd mobile
export OSMIUM_GAME_BUILD=true
flutter pub get --enforce-lockfile
flutter build apk --release --target-platform=android-arm64,android-x64 --split-per-abi
```
