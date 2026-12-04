# IFIT DebugTools

面向 IFIT 考试系统的 Windows 图形化调试 / 运维工具。单个 exe 即可运行，内置
服务端与考生端所需的注入组件，不依赖额外运行库（Win32 API + Winsock）。

> 仅限在自有或已获得明确授权的 IFIT 考试环境中用于调试、演练与故障排查。

## 功能概览

### 1. 监考端

- 指定目标 IP、HTTP 端口、回连端口，一键建立服务端反向 shell。
- 本地部署 / 远程部署 / 远程还原服务端文件。
- 内置远程文件管理：目录浏览、下载、上传。
- 命令行窗口，可直接在服务端执行命令。

### 2. 考生端

- 拉取在线考生名单，显示姓名、座位、IP、ecpKey。
- 对**单个考生**下发控制命令（通过 JVM 注入，按 ecpKey 精确投递）：
  - 锁定 Win 键 / 解除 Win 键锁定
  - 关闭考生端程序
  - 重启考试机
- 对单个考生建立反向 shell，内置心跳，断联后自动清理监听。
- 针对已连接的考生 shell 提供远程文件管理（浏览 / 下载 / 上传）。
- 状态栏实时显示当前已连接考生的姓名、座位、IP、ecpKey。

### 3. 本地部署

- 选择监考端 / 考生端目录，启动或停止进程。
- 批量拉起多个考生端实例（可设置实例数与起始座位）。
- 取消考生端强制全屏（DLL 注入 + 外部窗口兜底）。
- 一键导出所有日志为 zip。

## 目录结构

```
IFIT_DebugTools/
├── src/                     GUI 与 Agent 源码
│   ├── app.h                公共声明
│   ├── win_gui.c            程序入口 / 主窗口
│   ├── ui.c                 三个功能页与交互
│   ├── shell.c              反向 shell、考生名单、单考生控制
│   ├── net.c                HTTP 客户端、上传、网络探测
│   ├── server.c             服务端部署 / 启停 / 日志导出
│   ├── local.c              本地部署、考生端进程管理
│   ├── util.c               编码、日志、文件、进程等工具
│   ├── inject.c             通用 LoadLibrary 注入器
│   ├── push3012.c           注入到服务端 JVM 的 Agent（按 ecpKey 下发消息）
│   ├── nofullscreen.c       取消考生端强制全屏的注入 DLL
│   └── win_loader.c         轻量 loader
├── include/
│   └── jni_md.h             Windows 版 JNI 平台头（配合 JDK 的 jni.h 使用）
├── agents/                  预编译的注入器与 Agent（会被嵌入 exe）
│   ├── inject.exe
│   ├── inject64.exe
│   ├── push3012.dll
│   ├── push3012_64.dll
│   ├── loader32.exe
│   └── nofullscreen.dll
├── generated/               由 agents/ 生成的 C 数组头文件
├── tools/
│   └── gen_blobs.py         生成 generated/*_blob.h
├── build.bat                Windows 构建脚本
├── build.sh                 Linux 交叉编译脚本
└── README.md
```

## 单考生控制的实现方式

服务端已有的 HTTP 接口大多是**全局**的（关闭全部、重启全部、锁定全部），
无法只针对某一台考试机。本工具复用了仓库里已经验证过的 JVM 注入链路：

1. `inject.exe` / `inject64.exe` 把 `push3012.dll` 注入服务端的 `java.exe`。
2. `push3012.dll` 通过 JNI / JVMTI 找到服务端的消息处理器单例。
3. 按 `push3012.ini` 中的 `ecpKey`、`room`、`code` 调用
   `handlerSingleton(msg, room, ecpKey, type)`，只投递给指定的考试机。

命令编号与考试端 `SocketCommand` 保持一致：

| 功能 | code | 命令 |
|---|---|---|
| 关闭考生端程序 | 1002 | `CLOSE_CLIENT_PROGRAM` |
| 重启考试机 | 1004 | `RESTART_CLIENT_SYSTEM` |
| 锁定 Win 键 | 1005 | `LOCK_WIN_KEY` |
| 解除 Win 键锁定 | 1006 | `RELEASE_WIN_KEY` |

说明：

- 这些操作依赖“监考端反向 shell”，注入器需要在服务端机器上执行。
- 考试机 Agent 的 socket 类型可能是 `agent` 或 `client`，工具会在失败时自动切换重试。
- 协议中没有“按单台机器锁屏”的命令；全局锁定是另一套状态接口，工具未混用。

## 构建

### 依赖

- **MinGW-w64 32 位编译器**：`i686-w64-mingw32-gcc`
  - Windows 可用 MSYS2 安装 `mingw-w64-i686-gcc`
- **MinGW-w64 64 位编译器**（可选）：`x86_64-w64-mingw32-gcc`
  - 仅用于重新编译 64 位注入器 / Agent
- **Python 3**（可选）：重新生成嵌入的二进制数组
- **JDK 8**（可选）：仅在重新编译 `push3012.dll` 时需要 `include/jni.h`、`include/jvmti.h`

### Windows

```bat
build.bat
```

只编译 GUI，使用 `generated/` 里已生成好的 blob 头文件。

```bat
build.bat agents
```

先重新编译 `agents/` 下的组件（缺少 JDK / 64 位编译器时会保留预编译文件），
再重新生成 blob，最后编译 GUI。

### Linux 交叉编译

```bash
chmod +x build.sh
./build.sh
```

```bash
./build.sh agents
```

可用环境变量覆盖工具链与 JDK 路径：

```bash
CC=i686-w64-mingw32-gcc \
CC64=x86_64-w64-mingw32-gcc \
JDK8=/path/to/jdk8 \
./build.sh agents
```

### 重新生成嵌入二进制

`agents/` 中的文件会被转换成 `generated/*_blob.h` 并编译进 exe。替换或重新
编译 Agent 后执行：

```bash
python3 tools/gen_blobs.py
```

### 产物

- `IFIT_DebugTools.exe`：32 位 Windows GUI，可运行在 32 / 64 位 Windows。
- 仅依赖系统自带的 `ws2_32`、`gdi32`、`user32`、`ole32`、`shell32`、
  `iphlpapi`、`comdlg32`、`comctl32`。

## 使用说明

1. 运行 `IFIT_DebugTools.exe`。
2. 在“监考端”页填写目标 IP（默认 `127.0.0.1`）、HTTP 端口（默认 `8091`）、
   回连端口（默认 `4444`），点击“远程部署”或直接建立反向 shell。
3. 反向 shell 建立后，“考生端”页即可刷新名单并选择考生。
4. 对选中的考生可建立 shell、打开文件管理，或直接下发关闭 / 重启 / 锁 Win 键。
5. “本地部署”页用于在同一台机器上快速拉起监考端和多个考生端实例。

### 端口

| 端口 | 用途 |
|---|---|
| 8091 | 服务端 HTTP 接口 |
| 4444 | 监考端反向 shell 回连 |
| 4445 | 考生端反向 shell 回连 |
| 4446 | 下发考生脚本时的临时 HTTP 服务 |
| 4447 | 考生端脚本互斥占用的本地回环端口 |

### 常见问题

- **提示需要先建立反弹 shell**：单考生控制与文件管理都依赖监考端反向 shell，
  请先在“监考端”页建立连接。
- **注入器日志里 `handlerSingleton -> false`**：目标 `ecpKey` 不在线，或该版本
  Agent 的 socket 类型与预期不同；工具会自动尝试另一种类型。仍未成功时请刷新
  名单确认考生在线。
- **上传组件失败**：检查目标 HTTP 端口是否可达、接口是否正常；确认杀毒软件
  没有拦截临时释放的 exe / dll。
- **文件管理超时**：大文件传输耗时较长，可适当缩短路径层级或换用更稳定的网络。

## 免责声明

本项目仅用于授权范围内的系统调试、教学演练与安全评估。使用者应确保已获得
目标环境的明确授权，并自行承担因使用不当造成的一切后果。
