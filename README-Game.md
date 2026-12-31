# Osmium Aleafy

本分支基于 OsmiumRemote/Osmium 的 master，应用版本为 **1.4.1**。连接前优先让两端使用相同版本。1.4.1 的云信令和中继已切换到 HTTPS。用 1.4.1 的 Linux Aleafy 连接 1.3.1 的 Windows 原版时，可能在开始传输画面前收到版本不兼容提示。

**同一台 Windows 主机有两个设备码时**，先保留原版在线，在 Linux Aleafy 中输入 **Osmium Aleafy** 窗口显示的新设备码和密码。原版设备码仍连接原版程序。需要对照画面效果时，先连通游戏版，再选择「原版」画面档位。切换档位会改变视频策略，信令版本保持不变。

游戏版沿用上游视频格式。可互连的版本混用时，游戏版主机优化采集、编码和发送，游戏版主控优化补包、解码和显示。原版主控沿用原有的接收策略和性能面板。要在详细 OSD 中查看主机各阶段耗时，两端都需要 Windows 游戏版。

## Windows x64 安装与升级

从 [GitHub Releases](https://github.com/zhuceyezi/Osmium/releases/latest) 下载 Windows x64 的 `Setup.exe`，用管理员权限安装。程序位于 `%ProgramFiles%\Osmium Aleafy`。默认安装虚拟 USB、虚拟显示器和 HIDMaestro 手柄驱动。登录后启动和开机受控是两个独立选项。

**全新安装**时，安装程序注册系统服务。需要开机受控时，在设置中启用并确认登录前可以连接。设备码、设置和日志按 Windows 用户保存在安装目录下的 **OsmiumData** 中，开机受控资料保存在同级 **ServiceProfile**。首次启动会从旧安装版目录 `%LOCALAPPDATA%\Programs\Osmium Game\OsmiumData` 迁移设置。从便携版切换时请重新核对设备码。

**与原版共存**时，两版分别保存设备码。系统只允许一份 OsmiumSvc。原版占用服务时，安装程序保留原版的服务。先在另一台设备验证 Aleafy 的普通连接，再安排切换。切换时请保留本地或其他远控入口，卸载原版，重新运行 Aleafy 安装程序以补齐服务和驱动，然后在设置中启用开机受控。

**检查更新**时，Windows 安装版和 Android 只接受 `zhuceyezi/Osmium` 以 `game` 为目标分支发布的 Aleafy 正式版。Windows 在安装前核对 GitHub 提供的 SHA-256、文件大小、产品描述和版本。Linux 读取同一分支的版本清单，通过 aleafy 软件源更新。

从 r18 起，Windows 安装版和 Android 正式版可在应用内点「立即更新」。Windows 确认管理员权限后自动安装并重新启动应用。Android 首次需允许安装此来源的应用，按系统提示确认安装，完成后可点「打开」。从旧版首次升级仍走旧版的更新流程。

客户端优先使用当前版本对应的差分包，找不到或校验失败时自动下载完整包。Windows 安装目录中的 `update-base.bin` 是差分所需的原安装包，Android 直接复用已安装 APK。两端均校验最终文件的 SHA-256，Android 还会检查包名、签名和版本。

**远程更新**时，选择设备菜单里的「检查更新」或「下载并安装更新」。被控端需要运行支持 Aleafy 标识的 Windows 安装版。首次从 r16 正式版升级时，请在被控端手动覆盖安装。安装过程可能需要在被控端确认 Windows 管理员权限提示。

**手动升级**前，从系统托盘退出 Aleafy，运行新的安装程序。卸载会保留设备信息及共享驱动。分发时只发送安装包，避免泄露设备信息。便携 ZIP 可解压后运行 `Osmium.exe`，请保留 `portable.dat`，需要系统服务时使用正式安装版。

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

## 手动编译

在目标系统安装下方对应的依赖，再用 Git 获取源码。Windows 请克隆到本地磁盘，Linux 请使用支持符号链接的文件系统。

```sh
git clone -b game https://github.com/zhuceyezi/Osmium.git
cd Osmium
```

| 生成内容 | Windows 开发者 PowerShell | Linux Bash |
| --- | --- | --- |
| 本机桌面版（默认） | `.\build.ps1` | `./build.sh` |
| Android 双架构正式包 | `.\build.ps1 android` | `./build.sh android` |
| 本机桌面版和 Android 正式包 | `.\build.ps1 all` | `./build.sh all` |
| Android 双架构调试包 | `.\build.ps1 android --debug-apk` | `./build.sh android --debug-apk` |

发布差分包时，构建命令追加 `--delta-from 上版成品目录`，或在所有签名完成后执行 `python3 scripts/aleafy_delta.py 上版成品目录 本版成品目录`。将生成的 `.osd` 和对应的完整安装包一同上传至同一个 Release。节省不足 10% 时只发布完整包。

两端都需要 Git 和 Python 3.9+。第一次构建会联网下载依赖，Linux 和 Android 会自动初始化 mbedTLS 子模块。追加 `--check` 可先检查命令和签名配置入口。版本读取自 `aleafy-release.json`。成品放在仓库根目录的 `dist/`，重复构建会覆盖同名文件。脚本只做本地构建。Flutter 会重新生成 mac 和 mobile 下的 lib/l10n/generated 本地化文件，构建后 Git 可能显示这些文件有变化。

没有正式证书时可用 `all --debug-apk` 同时生成正式桌面包和调试 APK。调试 APK 使用 Android 调试证书，文件名带 `-debug`，和正式版包名相同，签名不同，无法覆盖安装正式版。

### Windows x64

安装 Visual Studio 的 C++ 桌面组件、Windows SDK、.NET 10 SDK、Python 启动器（`py -3`）和 Rust MSVC 工具链。在 x64 Developer PowerShell 中运行脚本。MSBuild 会准备 FFmpeg。请使用未启动过的干净构建目录。默认生成通用 x64 便携 ZIP 和带驱动的 **-Setup.exe** 安装程序。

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

Linux 桌面构建需要 Flutter 3.47.9、Rust、Clang（支持 znver4）、CMake、Ninja、pkg-config 和 [PKGBUILD](linux/arch/PKGBUILD) 中各库的开发文件，包括 FFmpeg、GTK 3 和 WebKitGTK 4.1。使用普通用户运行脚本。

默认生成 `znver4` 的 `.tar.gz`，解压后运行 `bundle/osmium-game`。在已安装 base-devel 的 Arch Linux 上还会调用 makepkg 生成 pacman 包，签名按本机 makepkg 配置执行。其他 CPU 做功能测试可运行 `./build.sh desktop --generic`，使用独立构建目录，仅生成通用压缩包。

## Android

大多数手机和平板安装 `arm64-v8a` 包。使用 x86_64 系统的设备选择 `x86_64` 包。**Osmium Aleafy** 使用独立的包名 `com.osmium.osmium_mobile.game`，可以和原版共存。第一次使用时重新登录。浏览器授权后如果自动切到原版，返回游戏版即可继续等待登录结果。

游戏版在收到后续帧时会更早请求缺失的关键帧分片。解码器积压时，仍然解码参考帧，优先把最新画面送到屏幕。

Windows 和 Linux 都需要 Flutter 3.47.9、JDK 25、Android SDK Platform 36、Build Tools 36.0.0、NDK 28.2.13676358、Android SDK CMake 3.22.1 和 Rust（rustup）。Windows 还需要 `py -3`。设置 `JAVA_HOME` 和 `ANDROID_HOME`，将 Flutter 和 Rust 加入 PATH，接受 Android SDK 许可后安装两个 Rust 目标。

```sh
rustup target add aarch64-linux-android x86_64-linux-android
```

正式签名沿用原证书。在本机创建已被 Git 忽略的 `mobile/android/key-game.properties`，填写以下四项。Windows 路径请用正斜杠。密钥库放在仓库外。

```properties
storeFile=/absolute/path/to/release.p12
storePassword=替换为密钥库密码
keyAlias=osmium-game
keyPassword=替换为密钥密码
```

也可设置 `OSMIUM_GAME_SIGNING_STORE`（密钥库绝对路径）和 `OSMIUM_GAME_SIGNING_PASSWORD`（两个密码相同时使用），别名固定为 `osmium-game`，优先于配置文件。脚本会用 apksigner 分别验签，再将两个 APK 放入 `dist/`。
