# Osmium Game

本分支基于 OsmiumRemote/Osmium 的 master。游戏版沿用上游视频格式，原版客户端可以继续连接。主机和主控分别使用本机设置。

## Windows 便携版

解压整个 ZIP，运行 `Osmium.exe`，窗口标题为 **Osmium Game**。保留同目录的 `portable.dat`。便携版使用自己的 `OsmiumData` 目录和设备码，启动时跳过官方自动更新和驱动自动安装，保留原版后台服务。请先用另一台设备连通新设备码，再决定是否退出原版。转发给其他电脑时使用未启动过的原始 ZIP。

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
./scripts/package-windows-game.ps1 -OutputPath ../Osmium-Game-win-x64.zip
```

打包脚本只读取构建输出，生成独立 ZIP。请使用空白构建目录，避免混入上一次运行的数据。
