# Osmium for Linux

独立的 Qt 6 桌面程序。Linux 可以用设备 ID 和临时访问码控制其他 Osmium 设备，也可以共享已登录的 KDE Plasma Wayland 桌面。两端使用 Osmium 的加密 UDP 协议直连，默认使用官方 TLS 信令服务。

## 安装和运行

在 Arch 或 CachyOS 安装候选包后，从应用菜单打开「Osmium 远程桌面」，或执行 `osmium-remote`。左侧「本机」显示设备状态，「开始协助」集中展示本机验证码、伙伴连接和最近记录。远控窗口的「控制中心」提供仅观看、全屏和断开操作。

- **系统托盘**：在 KDE 等支持系统托盘的桌面环境，关闭主窗口会隐藏到托盘，登录和共享继续有效。点击托盘图标或从应用菜单再次启动可恢复窗口。需要结束共享并退出程序时，选择托盘菜单中的「退出 Osmium」。
- **控制其他设备**：输入该设备的 ID 和临时访问码。信令服务要求登录时，从「账户管理」扫码、用邮箱或登录密钥登录，也可选择服务当前开放的第三方登录。扫码用已登录的 Osmium 手机端确认。登录状态仅用于本次运行。
- **共享本机**：在「开始协助」开启「允许他人远程协助」，在系统授权窗口确认。可用「复制并分享」将设备 ID 和临时验证码交给控制端，也可以选择「验证码 + 本机确认」。在「采集与安全」关闭键鼠权限即可开启仅观看共享。
- **连接范围**：两台设备应能通过局域网直连。Linux 被控端输出 H.264 SDR，最高 1080p/60 fps，由控制端请求值和源画面共同决定。Linux 控制端默认请求 H.264。
- **KDE 多显示器**：启用键鼠共享时，先在应用中选择一块屏幕，再在 KDE 授权窗口确认。仅观看模式下，在系统授权窗口选屏。

当前版本覆盖画面和基础键鼠。音频、文件传输、剪贴板、独立手柄和公网中继留待后续适配。

## 从源码构建

需要 C++20、CMake、Qt 6 Widgets/Network/WebSockets/DBus、PipeWire、Mbed TLS 3.6、libqrencode 和 FFmpeg（含 libx264）。从仓库根目录执行：

```sh
cmake -S linux -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --parallel
./build-linux/osmium-remote
```

KDE 被控还需要会话中运行 `pipewire` 和 KDE 的 XDG Desktop Portal 后端。自行部署兼容信令服务时可以用 `osmium-remote --server wss://example.org`。

Arch 打包配方位于 `linux/arch/PKGBUILD`。在独立打包目录使用 `makepkg`，将 `_ref` 设置为 `commit=<提交 SHA>` 可固定候选包的源码版本。
