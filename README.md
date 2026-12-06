# TellCalls / TellUs

> **"TellCalls, tell us! Feel free to speak your mind here!"**
> **"Do it, do what you want to do, in a blink, in a moment, take it a little lighter."**

一个极简、纯粹、原生、跨平台的局域网通讯工具。由一名初一的极客从零手搓，没有 Electron，没有第三方依赖，只有最纯粹的 C++ 与操作系统底层 API。

## 🌟 核心特性 (Features)

- **极致体积**：Windows 客户端仅 282 KB，服务端仅 314 KB。甚至能装进一张 3.5 英寸软盘。
- **原生渲染**：基于 Win32 API 与 Windows RichEdit 控件开发，完美支持富文本解析（如 `{$red$:"text"}`）与 Emoji 彩色渲染。
- **房间路由系统**：支持多房间创建与隔离、房间权限管理，以及防止垃圾邀请的 `/room approve -qj`（静默加入）机制。
- **跨平台服务端**：服务端采用纯 C++17 编写，可在 Windows 与 Linux (Ubuntu) 下跨平台编译运行，支持交互式终端 REPL。
- **解决 TCP 粘包**：底层手写 Length-Prefix 协议包头，确保数据流坚如磐石。

## 🚀 如何运行 (How to run)

1. **编译**：
   - Windows: 使用 CMake + MSVC 生成 `server.exe` 和 `client.exe`。
   - Linux: 使用 GCC (build-essential) + CMake 编译服务端。
2. **启动服务端**：运行 `server` 或在终端启动服务。
3. **启动客户端**：双击 `client.exe`，输入用户名，填入服务端 IP（默认监听 8888 端口），点击连接。

## ⚖️ 体积对比 (Size Comparison)

| 软件 | 体积 |
| :--- | :--- |
| **TellUs (本项目)** | **282 KB** |
| 初代微信 (v1.0) | ~20 MB |
| 现代 Electron 套壳聊天室 | ~150 MB |
| 现代 PC 端微信 | 几百 MB |

## 🛡️ 免责声明 (Disclaimer)
*This is a LAN chat tool designed for educational purposes and pure geek fun. By default, it doesn’t encrypt any data; if you’re concerned about data security, then don’t use it.use it to transmit sensitive information.*

---
*Copyright (c) 2026 Creative Gears / Trollface1145*
