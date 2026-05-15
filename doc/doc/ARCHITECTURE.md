# FileAuto 代码阅读与理解指南（v1.0）

> 🎯 面向新接手工程师：一份能让你在 2 小时内读懂核心逻辑、定位关键模块、并开始高效开发的文档。

---

## 🌐 一、整体架构概览

FileAuto 是一个 **三层分层架构** 的文件自动化平台：

```
┌─────────────────┐    ┌──────────────────┐    ┌──────────────┐
│   Client      │    │     Server       │    │   MySQL      │
│ (Qt Widgets)  │◄──►│ (TCP Server +   │◄──►│ (InnoDB)    │
│               │    │  Business Logic) │    │              │
└────────┬────────┘    └────────┬─────────┘    └──────────────┘
         │                        │
         └────────────────────────┘
                 TCP Long Connection
```

- **Client 层**：Qt GUI 应用，负责用户交互、本地文件访问、网络连接。分为 `FaClientMainWindow`（UI）和 `FaTcpClient`（网络）。
- **Server 层**：无 UI 的 TCP 服务器，核心是 `FaTcpServer`（协议分发）+ `FaNodeRegistryService`（节点管理）+ `FaRepoService`（仓库）+ `FaTransferTaskService`（传输）。
- **MySQL 层**：持久化所有元数据，表结构定义在 `database.sql` 中。

> 💡 关键原则：**控制面（JSON 命令）与数据面（二进制分块）严格分离**，所有文件正文必须走 `FaBinaryFrameCodec` 二进制帧。

---

## 📁 二、项目目录结构详解

```text
.
├── doc/                    # ✅ 本文档所在目录（新增）
├── scripts/                # ✅ 自动化测试脚本（CLI 验证入口）
│   ├── verify_phase11_server_cache_binary.ps1  # SERVER_CACHE 二进制验收
│   ├── verify_phase10_ack_retry.ps1           # ACK 重试闭环验证
│   └── ...                                    # 全部 Phase 10-11 脚本
├── common/                 # ✅ 公共模块（所有协议、工具、类型）
│   ├── config/             # 配置读取（FaConfigFile）
│   ├── log/                # 日志（FaLogger）
│   └── protocol/            # 🧩 核心协议（必读！）
│       ├── FaBinaryFrameCodec.h/.cpp   # 【重中之重】二进制帧编解码（SERVER_CACHE/RELAY 分块）
│       ├── FaProtocolTypes.h/.cpp      # 【重中之重】MessageEnvelope, FrameType, ErrorCode
│       ├── FaJsonUtil.h/.cpp          # JSON 序列化/反序列化
│       └── FaRequestId.h/.cpp         # 请求 ID 生成器
├── FileAutoServer/         # ✅ 服务端工程
│   ├── bin/                # 构建产物（FileAutoServer.exe）
│   ├── src/                # 🧩 核心源码（必读！）
│   │   ├── main.cpp        # 服务端入口，初始化 Qt + MySQL + FaTcpServer
│   │   ├── FaTcpServer.h/.cpp     # 【核心】协议分发中枢（接收/转发 JSON + 二进制帧）
│   │   ├── FaClientConnection.h/.cpp # 【核心】每个客户端连接的封装
│   │   ├── FaDatabaseInitializer.h/.cpp # MySQL 初始化（CREATE DATABASE + 执行 database.sql）
│   │   ├── FaNodeRegistryService.h/.cpp # 【核心】节点注册、心跳、在线状态管理
│   │   ├── FaRepoService.h/.cpp       # 【核心】仓库注册、列表、浏览、权限校验
│   │   └── FaTransferTaskService.h/.cpp # 【核心】传输任务状态机、分块 ACK 处理、失败收敛
│   └── CMakeLists.txt      # 构建配置（已硬编码 Qt 5.12 MinGW 路径）
├── FileAutoClient/         # ✅ 客户端工程
│   ├── bin/                # 构建产物（FileAutoClient.exe）
│   ├── src/                # 🧩 核心源码（必读！）
│   │   ├── main.cpp        # 客户端入口，解析 CLI 参数 + 启动 FaClientMainWindow
│   │   ├── FaClientMainWindow.h/.cpp # GUI 主窗口（信号/槽驱动）
│   │   └── FaTcpClient.h/.cpp        # 【核心】TCP 连接 + JSON/二进制帧收发 + ACK 处理
│   └── CMakeLists.txt      # 构建配置
├── database.sql            # ✅ 数据库结构（唯一权威来源）
├── task.md               # ✅ 功能需求总纲（11 个阶段目标）
├── progress.md             # ✅ 当前进度记录（真实运行日志）
├── AGENTS.md              # ✅ 开发规则宪法（必须遵守）
└── CMakeLists.txt          # ✅ 根构建入口（已硬编码 Qt/MinGW 路径）
```

---

## 🔗 三、模块依赖关系（文字版）

### 1. 协议层（最底层，无依赖）
- `FaProtocolTypes.h` 定义 `MessageEnvelope`, `ErrorCode`, `FrameType` → 被所有模块引用
- `FaBinaryFrameCodec.h` 依赖 `FaProtocolTypes.h` → 实现二进制帧编解码
- `FaJsonUtil.h` 依赖 `FaProtocolTypes.h` → 实现 JSON 序列化

### 2. Server 层（依赖 common + Qt）
- `FaTcpServer` ← 依赖所有 Service（Node/Repo/Transfer）
- `FaNodeRegistryService` ← 依赖 `FaDatabaseInitializer`（MySQL）
- `FaRepoService` ← 依赖 `FaDatabaseInitializer`（MySQL）
- `FaTransferTaskService` ← 依赖 `FaDatabaseInitializer`（MySQL）

### 3. Client 层（依赖 common + Qt）
- `FaTcpClient` ← 依赖 `FaBinaryFrameCodec`（发送分块）、`FaProtocolTypes`（构造 MessageEnvelope）
- `FaClientMainWindow` ← 依赖 `FaTcpClient`（信号驱动）

### 4. 数据流向（关键路径）
```
Client: FaTcpClient
  ↓ 发送 JSON 命令（NODE_REGISTER_REQ）
Server: FaTcpServer → FaNodeRegistryService → MySQL
  ↓ 返回 JSON 响应（NODE_REGISTER_RSP）
Client: FaTcpClient → FaClientMainWindow（更新 UI）

Client: FaTcpClient
  ↓ 发送二进制帧（SERVER_CACHE_UPLOAD_CHUNK）
Server: FaTcpServer → FaTransferTaskService → MySQL（ft_server_cache_file）
  ↓ 服务端暂存文件
Client: 另一 FaTcpClient
  ↓ 发送 JSON 命令（SERVER_CACHE_DOWNLOAD_REQ）
Server: FaTcpServer → FaTransferTaskService → 返回二进制帧（SERVER_CACHE_DOWNLOAD_CHUNK）
```

---

## 🧭 四、推荐代码阅读顺序（新手 2 小时上手）

| 步骤 | 文件 | 为什么？ | 时间 |
|------|------|----------|------|
| **1️⃣ 入口** | `FileAutoServer/src/main.cpp` & `FileAutoClient/src/main.cpp` | 快速了解程序启动流程、参数解析、核心对象创建 | 10 分钟 |
| **2️⃣ 协议** | `common/protocol/FaProtocolTypes.h` | 理解所有消息的基础结构：`MessageEnvelope` 是什么？`ErrorCode` 有哪些？ | 15 分钟 |
| **3️⃣ 二进制帧** | `common/protocol/FaBinaryFrameCodec.h` | 理解 `SERVER_CACHE_UPLOAD_CHUNK` 如何被编码/解码，ACK v1/v2 payload 区别 | 20 分钟 |
| **4️⃣ Server 核心** | `FileAutoServer/src/FaTcpServer.h` | Server 的“大脑”，看它如何分发 `NODE_REGISTER_REQ` / `SERVER_CACHE_UPLOAD_CHUNK` | 25 分钟 |
| **5️⃣ 服务实现** | `FileAutoServer/src/FaTransferTaskService.h` | 最复杂模块，看 `recordChunkAck()` 如何收敛任务状态，`sendServerCacheDownloadChunk()` 如何发送分块 | 30 分钟 |
| **6️⃣ Client 核心** | `FileAutoClient/src/FaTcpClient.h` | 看客户端如何发送 `FILE_CHUNK`、处理 `FILE_CHUNK_ACK`、触发 UI 更新 | 20 分钟 |
| **7️⃣ 数据库** | `FileAutoServer/src/FaDatabaseInitializer.h` & `database.sql` | 理解 `ft_transfer_task`, `ft_server_cache_file` 表结构，以及它们如何被 Service 使用 | 15 分钟 |
| **✅ 总计** | — | **2 小时内掌握全貌** | **2h** |

> 💡 提示：不要一开始就陷入 `*.cpp` 实现细节！先读 `.h` 头文件，理解接口和职责；再结合 `progress.md` 中的验证脚本（如 `verify_phase11_server_cache_binary.ps1`），看它是如何驱动这些模块的。

---

## 🧩 五、关键类与协议详解

### ▶️ `FaBinaryFrameCodec`（二进制帧编解码器）
- **作用**：承载所有文件分块（`FILE_CHUNK`, `SERVER_CACHE_UPLOAD_CHUNK`, `SERVER_CACHE_DOWNLOAD_CHUNK`）和 ACK（`FILE_CHUNK_ACK`, `SERVER_CACHE_UPLOAD_ACK`, `SERVER_CACHE_DOWNLOAD_ACK`）。
- **帧结构**：`Magic(4)` + `Version(2)` + `FrameType(2)` + `HeaderLength(4)` + `PayloadLength(8)` + `HeaderJson` + `Payload`
- **ACK v1 vs v2**：
  - **v1**：`Payload` 为空，所有字段（`result`, `chunk_index`, `chunk_checksum_ok`）放在 `HeaderJson` 中。
  - **v2**：`Payload` 为二进制结构化数据（`QDataStream`），`HeaderJson` 只保留 envelope。
- **为什么重要？**：这是 SERVER_CACHE/RELAY 传输性能的关键，也是 Phase 11 的核心验收项。

### ▶️ `MessageEnvelope`（消息信封）
- **定义位置**：`common/protocol/FaProtocolTypes.h`
- **结构**：
  ```cpp
  struct MessageEnvelope {
      QByteArray headerJson; // {"header":{"version":1,"msg_type":"CMD","cmd":"NODE_REGISTER_REQ",...}, "body":{...}}
      QByteArray payload;    // 仅用于二进制帧，JSON 命令中为空
  };
  ```
- **作用**：统一所有消息的解析入口，无论 JSON 行还是二进制帧，最终都转为 `MessageEnvelope` 交给 `FaTcpServer` 分发。

### ▶️ `FaTransferTaskService`（传输任务服务）
- **核心方法**：
  - `createTransferTask()`：创建任务，写入 `ft_transfer_task` 表。
  - `recordChunkAck()`：处理 `FILE_CHUNK_ACK`，更新 `ft_transfer_chunk` 状态，并检查是否 `FINISHED`。
  - `recordServerCacheDownloadAck()`：处理 `SERVER_CACHE_DOWNLOAD_ACK`，同样收敛任务状态。
- **状态机**：`CREATED` → `ACCEPTED` → `TRANSFERRING` → `READY` → `DOWNLOADING` → `FINISHED`/`FAILED`

### ▶️ SERVER_CACHE 传输全流程（从源到目标）
1. **源客户端**：`FaTcpClient` 发送 `TRANSFER_CREATE_REQ(mode=SERVER_CACHE)` → `FaTcpServer` → `FaTransferTaskService.createTransferTask()`
2. **源客户端**：`FaTcpClient` 发送 `SERVER_CACHE_UPLOAD_CHUNK` → `FaTcpServer` → `FaTransferTaskService.handleServerCacheUploadChunk()` → 写入 `ft_server_cache_file`
3. **目标客户端**：`FaTcpClient` 发送 `SERVER_CACHE_DOWNLOAD_REQ` → `FaTcpServer` → `FaTransferTaskService.prepareRepoDownloadTransfer()`
4. **服务端**：`FaTransferTaskService.sendServerCacheDownloadChunk()` → 发送 `SERVER_CACHE_DOWNLOAD_CHUNK`
5. **目标客户端**：`FaTcpClient` 收到分块 → 写入临时文件 → 发送 `SERVER_CACHE_DOWNLOAD_ACK`
6. **服务端**：`FaTransferTaskService.recordServerCacheDownloadAck()` → 任务状态变为 `FINISHED`

---

## 🛠️ 六、构建与调试指南

### ✅ 快速构建（Windows + Qt 5.12 MinGW）
```bash
# 1. 清理旧构建
cd build && rm -rf *

# 2. 一键构建（使用 CMakeLists.txt 中硬编码的路径）
cmake -S .. -B . && cmake --build . --target FileAutoCommon && cmake --build . --target FileAutoServer && cmake --build . --target FileAutoClient
```

### ✅ 加日志（快速定位问题）
- **Server 日志**：在 `FaTcpServer.cpp` 或 `FaTransferTaskService.cpp` 中添加 `FaLogger::info("xxx");`
- **Client 日志**：在 `FaTcpClient.cpp` 中添加 `qDebug() << "xxx";`
- **日志位置**：`FileAutoServer/bin/stdout.log`, `FileAutoClient/bin/stdout.log`

### ❗ 常见错误码速查
| 错误码 | 含义 | 常见原因 |
|--------|------|----------|
| `1403` | Access Denied | 仓库/目录无权限（检查 `ft_repo_access_log`, `ft_browse_log`） |
| `1404` | Permission Denied | 节点无 `browse`/`upload`/`download` 能力（检查 `capabilities_json` 字段） |
| `1305` | Chunk Mismatch | 分块 SHA256 校验失败（检查源文件、网络传输、ACK 逻辑） |
| `FA_NODE_OFFLINE` | 节点离线 | 目标节点未注册或心跳超时（检查 `ft_node_session.is_active`） |

### ✅ 验证脚本使用（推荐）
- **功能回归**：`scripts/verify_phase11_server_cache_binary.ps1`（SERVER_CACHE 二进制传输）
- **ACK 重试**：`scripts/verify_phase10_ack_retry.ps1`（模拟 ACK 丢失）
- **权限验证**：`scripts/verify_phase11_permission_matrix.ps1`（测试 browse/upload/download 拒绝）

> 📌 记住：`progress.md` 是你的最佳朋友——所有验证脚本的执行结果、参数、审计断言都在那里。遇到问题，先翻 `progress.md`！