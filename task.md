# FileAuto 项目说明

## 1. 项目定位

FileAuto 是一套基于中心云服务端、边缘客户端和多级节点模型的文件传输与仓库共享系统。

系统通过云中心服务端统一管理节点、会话、权限、仓库、传输任务、分块状态和审计记录；客户端主动连接服务端，提供目录浏览、仓库共享、文件分块传输、断点续传和 SERVER_CACHE 暂存传输能力。

本文档只记录稳定功能、架构边界、协议边界、配置方式和维护规则，不再记录开发阶段目标、进度流水或临时调试日志。

---

## 2. 工程结构

仓库采用三层结构：

- `common`：公共模块，包含日志、配置读取、请求 ID、JSON 工具、协议类型和二进制帧编解码。
- `FileAutoServer`：云中心服务端，负责 TCP 连接管理、节点注册、仓库服务、传输任务服务、权限校验和审计落库。
- `FileAutoClient`：客户端程序，负责主动连接服务端、注册心跳、目录浏览响应、仓库操作、文件分块发送和接收。

根目录保留：

- `CMakeLists.txt`：CMake 聚合构建入口。
- `FileAuto.pro`：qmake 聚合工程入口。
- `AGENTS.md`：维护规则。
- `task.md`：项目稳定说明。
- `database.sql`：唯一数据库结构脚本。

`FileAutoServer` 和 `FileAutoClient` 各自保留 `src`、`bin`、`include`、`lib` 目录；业务源码统一放在各自 `src` 目录下。

---

## 3. 运行角色

### 3.1 云中心服务端

服务端是系统控制中心，主要职责：

- 接收客户端 TCP 长连接。
- 完成节点注册、鉴权、会话绑定和心跳维护。
- 管理在线节点、节点树、父子关系、根网关和路由信息。
- 转发目录浏览、仓库浏览、传输协商和任务状态通知。
- 维护仓库注册信息、仓库访问范围和仓库访问审计。
- 维护传输任务、分块状态、ACK、重试、失败收敛和断点恢复信息。
- 在 `RELAY` 模式下转发文件分块。
- 在 `SERVER_CACHE` 模式下保存临时缓存文件并支持目标节点下载。
- 持久化元数据到 MySQL。

### 3.2 客户端

客户端是边缘节点或父节点程序，主要职责：

- 主动连接云中心服务端。
- 完成注册、鉴权、心跳和断线重连。
- 上报节点身份、节点能力、协议能力和允许浏览根目录。
- 响应服务端转发的目录浏览请求。
- 注册、禁用、浏览和下载仓库内容。
- 按分块读取本地文件，发送文件分块。
- 按偏移写入临时文件，完成后收敛为目标文件。
- 发送和接收二进制 ACK，支持断点续传和重试。

---

## 4. 核心功能

### 4.1 节点与会话

- 节点通过 `NODE_REGISTER_REQ` 注册。
- 服务端返回 `node_id`、`session_id` 和协议协商结果。
- 客户端通过 `NODE_HEARTBEAT_REQ` 保持在线状态。
- 服务端维护节点会话、在线状态、节点树和节点能力。
- 注册请求支持预共享 token 鉴权，审计日志中会对 token 脱敏。

### 4.2 目录浏览

- 目录浏览与文件传输是独立能力。
- 支持根目录查询、目录列表查询和文件属性查询。
- 客户端注册时上报允许浏览根目录。
- 服务端转发浏览请求前校验发起节点能力、目标节点能力和目标路径边界。
- 路径必须规范化，禁止通过 `..` 等方式绕过根目录限制。
- 浏览行为写入审计日志。

### 4.3 仓库共享

- 任意具备仓库能力的节点可注册本地目录为仓库。
- 支持仓库注册、禁用、列表查询、目录浏览和文件下载。
- 仓库访问范围支持：
  - `ALL`
  - `OWNER`
  - `TENANT` / `SAME_TENANT`
  - `ROOT_GATEWAY` / `SAME_ROOT_GATEWAY` / `GATEWAY`
  - `WHITELIST`
- 仓库访问失败和成功行为写入仓库访问审计日志。

### 4.4 文件传输

- 文件传输前必须先创建传输任务。
- 支持 `RELAY` 和 `SERVER_CACHE` 两种已落地传输模式。
- 文件正文通过二进制帧 payload 传输。
- 大文件按分块读取和写入，不允许一次性整体读入内存。
- 分块 ACK 支持超时重试和超过最大重试次数后的失败收敛。
- 支持断点续传、稀疏块恢复和断线重连后的任务恢复。
- 支持 checksum 校验失败收敛。
- 目标路径必须位于允许根目录内。

### 4.5 SERVER_CACHE

- 源节点将文件分块上传到服务端临时缓存。
- 服务端保存缓存文件元数据和临时文件。
- 目标节点发起缓存下载请求后，由服务端发送缓存分块。
- 支持缓存过期清理。
- 上传和下载分块均使用二进制 payload，旧 JSON/base64 接收路径仅用于兼容。

### 4.6 审计与统计

系统维护以下审计数据：

- 命令收发日志。
- 浏览日志。
- 仓库访问日志。
- 传输任务和分块状态。

辅助脚本可按时间窗口和节点前缀汇总审计数据，输出文本或 JSON。

---

## 5. 协议边界

### 5.1 文本命令帧

控制面使用一行 JSON 表示一个完整消息，结构包含：

- `header.version`
- `header.msg_type`
- `header.cmd`
- `header.request_id`
- `header.session_id`
- `header.from_node_id`
- `header.to_node_id`
- `header.route_path`
- `header.timestamp`
- `header.need_ack`
- `body`

消息类型：

- `CMD`
- `RSP`
- `EVENT`
- `BIN`

### 5.2 二进制数据帧

文件正文和数据面 ACK 使用二进制帧承载。

二进制帧结构：

- `Magic`
- `Version`
- `FrameType`
- `HeaderLength`
- `PayloadLength`
- `HeaderJson`
- `Payload`

帧类型包括：

- `FileChunk`
- `FileChunkAck`
- `FileStreamEnd`
- `FileStreamError`
- `ServerCacheUploadChunk`
- `ServerCacheDownloadChunk`

### 5.3 ACK 协议

- 客户端注册时上报 `binary_chunk_ack` 和 `legacy_json_chunk_ack` 能力。
- 服务端注册响应返回本会话使用的 `ack_transport`、`ack_protocol_version` 和 payload 格式。
- ACK v1 使用 `HeaderJson` 承载 ACK envelope，payload 为空。
- ACK v2 使用结构化二进制 payload 承载 ACK body。
- 旧 JSON ACK 仅作为兼容路径保留；服务端要求 ACK v2 时，旧 JSON ACK 新发送路径会被拒绝。

### 5.4 主要命令

节点与会话：

- `NODE_REGISTER_REQ / NODE_REGISTER_RSP`
- `NODE_HEARTBEAT_REQ / NODE_HEARTBEAT_RSP`
- `ONLINE_NODE_LIST_REQ / ONLINE_NODE_LIST_RSP`
- `NODE_TREE_REQ / NODE_TREE_RSP`

目录浏览：

- `BROWSE_ROOTS_REQ / BROWSE_ROOTS_RSP`
- `BROWSE_LIST_REQ / BROWSE_LIST_RSP`
- `BROWSE_STAT_REQ / BROWSE_STAT_RSP`

仓库：

- `REPO_REGISTER_REQ / REPO_REGISTER_RSP`
- `REPO_DISABLE_REQ / REPO_DISABLE_RSP`
- `REPO_LIST_REQ / REPO_LIST_RSP`
- `REPO_BROWSE_REQ / REPO_BROWSE_RSP`

传输任务：

- `TRANSFER_CREATE_REQ / TRANSFER_CREATE_RSP`
- `TRANSFER_ACCEPT_REQ / TRANSFER_ACCEPT_RSP`
- `TRANSFER_STATUS_NOTIFY`
- `FILE_TRANSFER_RESUME_QUERY_REQ / FILE_TRANSFER_RESUME_QUERY_RSP`

数据分块：

- `FILE_CHUNK`
- `FILE_CHUNK_ACK`
- `FILE_CHUNK_RETRY_NOTIFY`
- `FILE_STREAM_END`
- `SERVER_CACHE_UPLOAD_CHUNK`
- `SERVER_CACHE_UPLOAD_ACK`
- `SERVER_CACHE_DOWNLOAD_REQ`
- `SERVER_CACHE_DOWNLOAD_CHUNK`
- `SERVER_CACHE_DOWNLOAD_ACK`

---

## 6. 数据库

数据库结构以 `database.sql` 为唯一来源。

服务端使用 MySQL 保存：

- 节点基础信息。
- 节点会话。
- 节点心跳。
- 仓库注册信息。
- 传输任务。
- 分块状态。
- 命令审计。
- 浏览审计。
- 仓库访问审计。
- SERVER_CACHE 缓存文件元数据。

数据库初始化逻辑只按当前 `database.sql` 建表，不维护旧结构迁移。

---

## 7. 配置方式

运行参数支持命令行、环境变量和 JSON 配置文件组合。

常用配置：

- 服务端地址和端口。
- MySQL 连接信息。
- 注册鉴权 token。
- 节点能力列表。
- 浏览根目录。
- 传输分块大小。
- ACK 协议版本。
- 重试次数、ACK 超时和扫描周期。
- SERVER_CACHE 清理周期。

示例配置模板位于 `scripts/config` 目录。

不得把个人机器路径、数据库密码或临时测试参数写死到源码中。

---

## 8. 构建与运行

### 8.1 CMake 构建

```powershell
cmake --build build
```

构建目标：

- `FileAutoCommon`
- `FileAutoServer`
- `FileAutoClient`

### 8.2 qmake 工程

仓库保留 qmake 工程入口：

- `FileAuto.pro`
- `common/common.pro`
- `FileAutoServer/FileAutoServer.pro`
- `FileAutoClient/FileAutoClient.pro`

### 8.3 自动化脚本

`scripts` 目录保留回归验证和运维辅助脚本。脚本运行产物应限制在 `build` 目录或临时目录下，不应提交运行日志和临时文件。

---

## 9. 代码风格

- 类名前缀统一使用 `Fa`。
- 头文件使用 `#pragma once`。
- 一组主要类对应一组 `.h/.cpp` 文件。
- 自定义信号使用 `sigXxx`。
- 内部槽函数使用 `slotXxx`。
- 成员变量使用类型前缀：
  - 指针：`m_pXxx`
  - 字符串：`m_strXxx`
  - 整型：`m_nXxx`
  - 布尔：`m_bXxx`
  - 列表：`m_listXxx`
  - 映射：`m_mapXxx`
  - 集合：`m_setXxx`
- 注释使用中文 `//`。
- 头文件应说明类、函数和成员变量的主要功能。
- 优先使用 Qt 类型和 Qt API。
- 不为小需求引入复杂抽象或新依赖。

---

## 10. 维护规则

- 修改稳定功能、协议边界或架构边界时，同步更新本文档。
- 修改数据库表结构时，同步更新 `database.sql`。
- 普通 bug 修复、代码风格整理、构建修正和一次性验证不写入 Markdown 进度文档。
- 不再恢复阶段目标、进度流水或开发日志文档。
- 如果后续确实需要记录版本发布内容，应新增简短 `CHANGELOG.md`，只写面向发布的版本变化，不写开发过程日志。
