
# Codex 开发说明文档：分层节点文件传输与仓库共享系统

## 1. 项目目标

开发一套 **分层节点文件传输系统**，核心特点如下：

1. 存在一个部署在公网云服务器上的中心服务端。
2. 多个一级客户端可直接连接云服务端。
3. 一级客户端所在局域网内，可能存在无法连接公网的二级、三级等子客户端。
4. 子客户端通过父节点向上汇报在线状态、能力信息、仓库信息。
5. 任意节点（一级、二级、三级）都可能访问其逻辑可达的其他节点，执行：
   - 在线节点查看
   - 目录浏览
   - 文件下载
   - 文件上传
   - 文件转发
6. 文件传输支持三种模式：
   - 直连模式
   - 路由中转模式
   - 服务端暂存模式
7. 任意节点可将本地某个目录标记为“仓库”，云端维护仓库列表；其他节点可以浏览并下载仓库内容。
8. 云服务器本地使用 MySQL 存储元数据，不把云服务器作为大容量长期存储。
9. 系统需要具备断线重连、心跳保活、传输任务跟踪、权限控制、断点续传基础能力。
10. 服务端的数据库先用本地的数据库，127.0.0.1 账号root 密码123123 库名FileAuto，没有就需要你创建。
11. 本地的Qt路径 D:\Qt\Qt5.12.0\5.12.0\mingw73_64
12. 整体代码需适合后续持续迭代，不要求一次开发到极致，但要求分阶段可交付。
13. 每完成一次作业后，都要重新阅读本文件，然后将进度写入到progress.md文件中，方便下次继续使用
---

## 2. 总体架构设计

## 2.1 逻辑角色

### 2.1.1 云中心服务端（Cloud Hub Server）
职责：

- 节点注册与鉴权
- 节点心跳接收与在线状态维护
- 维护全局节点树
- 维护节点能力信息
- 维护仓库列表
- 转发控制命令
- 必要时转发数据流
- 必要时暂存文件
- 维护文件传输任务
- 持久化元数据到 MySQL

### 2.1.2 一级客户端（Level-1 Edge Client）
职责：

- 主动连接云中心服务端
- 作为本地局域网的边缘网关节点
- 接收下级子客户端注册、心跳、命令与文件流
- 代替下级节点向云端汇总状态
- 可以参与中转文件流
- 提供自身文件浏览、文件传输、仓库共享能力

### 2.1.3 二级/三级/...子客户端（Sub Client）
职责：

- 连接父节点
- 向父节点注册并周期性发送心跳
- 执行远程目录浏览请求
- 执行文件上传/下载请求
- 可将本地目录标记为仓库
- 其元数据通过父节点逐级汇总至云端

---

## 2.2 拓扑结构

```text
                       ┌────────────────────┐
                       │   Cloud HubServer  │
                       │ 注册/心跳/路由/仓库 │
                       └─────────┬──────────┘
                                 │
         ┌───────────────────────┼───────────────────────┐
         │                       │                       │
         │                       │                       │
┌────────▼────────┐    ┌────────▼────────┐    ┌────────▼────────┐
│ Level1 Client A │    │ Level1 Client B │    │ Level1 Client C │
│ 本地网关/中转站   │    │ 本地网关/中转站   │    │ 本地网关/中转站   │
└───────┬─────────┘    └────────┬───────┘    └─────────────────┘
        │                       │
   ┌────┴────┐             ┌────┴────┐
   │         │             │         │
┌──▼───┐  ┌──▼───┐      ┌──▼───┐  ┌──▼────────┐
│L2 A1 │  │L2 A2 │      │L2 B1 │  │L2 B2      │
└──┬───┘  └──────┘      └──────┘  └────┬──────┘
   │                                   │
┌──▼─────┐                         ┌───▼─────┐
│L3 A1-1 │                         │L3 B2-1  │
└────────┘                         └─────────┘
```

---

## 2.3 设计原则

1. **控制面与数据面分离**
   - 控制面：注册、心跳、目录浏览、任务调度、传输协商
   - 数据面：实际文件块传输

2. **节点统一抽象**
   - 一级、二级、三级节点都抽象成 Node，只是连接关系不同

3. **优先直连，其次中转，最后暂存**
   - 按成本和效率排序

4. **目录浏览与文件传输协议分离**
   - 浏览是命令交互
   - 传输是任务 + 分块流

5. **多级链路路由显式化**
   - 每个节点记录 parent_node_id、root_gateway_id、route_path

6. **消息统一封装**
   - 所有命令消息统一外层协议头
   - 负载使用 JSON
   - 文件块为二进制帧

---

## 3. 节点模型设计

## 3.1 节点身份

每个节点必须具备：

- `node_id`：系统唯一节点ID（UUID）
- `node_name`：节点显示名称
- `node_type`：cloud / edge / sub
- `parent_node_id`：父节点ID，一级节点为空或指向 cloud
- `root_gateway_id`：所属顶层一级网关ID
- `route_path`：从云端到该节点的逻辑路径，如 `cloud/A/A1/A1-1`
- `os_type`：windows/linux
- `client_version`
- `lan_ip`
- `wan_ip`
- `listen_port`
- `nat_type`（后期可扩展）
- `capabilities`：能力位，例如 browse / upload / download / relay / repo

---

## 3.2 节点状态

- online
- offline
- suspect_offline
- disabled

### 状态建议
- 心跳超时 3 个周期：`suspect_offline`
- 心跳超时 6 个周期：`offline`

---

## 4. 通信架构与链路

## 4.1 两类连接

### 4.1.1 控制连接（Control Channel）
用途：

- 注册
- 鉴权
- 心跳
- 节点列表同步
- 目录浏览请求/响应
- 文件任务创建
- 传输协商
- 仓库管理
- 错误响应

建议：
- 长连接 TCP
- 可选 TLS
- JSON 协议

### 4.1.2 数据连接（Data Channel）
用途：

- 文件上传/下载数据块
- 中转数据块
- 断点续传

建议：
- 可复用 TCP 长连接上的二进制帧
- 或单独建立数据子连接
- 初版建议先走“单 TCP 连接 + 帧类型区分”

---

## 4.2 传输路径模式

### 模式 A：直连
A 直接连接 B，传输文件。

适用：
- 双方网络可达
- 权限允许
- 目标节点支持 direct

### 模式 B：路由中转
A -> 中转链路 -> B

例如：
- A -> Cloud -> B
- A -> GatewayA -> Cloud -> GatewayB -> B
- A -> Parent1 -> Parent2 -> Target

### 模式 C：服务端暂存
A 上传至 Cloud 临时文件区，B 再下载。

适用：
- 双方不同步在线
- 大文件离线投递
- 中转链路不稳定
- 特定策略要求

---

## 5. 统一消息封装协议

## 5.1 外层帧格式

建议采用：

### 5.1.1 文本命令帧
```json
{
  "header": {
    "version": 1,
    "msg_type": "CMD",
    "cmd": "NODE_REGISTER",
    "request_id": "uuid",
    "session_id": "string",
    "from_node_id": "nodeA",
    "to_node_id": "cloud",
    "route_path": ["nodeA", "cloud"],
    "timestamp": 1710000000,
    "need_ack": true
  },
  "body": {
  }
}
```

### 5.1.2 二进制数据帧逻辑结构
建议内部结构：

- Magic(4)
- Version(2)
- FrameType(2)
- HeaderLength(4)
- PayloadLength(8)
- HeaderJson(bytes)
- Payload(bytes)

其中 HeaderJson 示例：

```json
{
  "msg_type": "DATA",
  "cmd": "FILE_CHUNK",
  "request_id": "uuid",
  "task_id": "uuid",
  "transfer_id": "uuid",
  "chunk_index": 12,
  "offset": 12582912,
  "is_last_chunk": false,
  "from_node_id": "A",
  "to_node_id": "B",
  "relay_path": ["A", "cloud", "B"]
}
```

---

## 5.2 通用字段说明

### header.version
协议版本号

### header.msg_type
- `CMD`：命令/控制消息
- `ACK`：确认消息
- `DATA`：数据帧
- `EVENT`：事件通知
- `ERROR`：错误消息

### header.cmd
命令字，例如：
- NODE_REGISTER
- HEARTBEAT
- LIST_ONLINE_NODES
- BROWSE_DIR_REQ
- FILE_TRANSFER_CREATE
- FILE_CHUNK
- REPO_CREATE

### header.request_id
本次请求唯一ID，用于响应匹配

### header.session_id
当前连接会话ID

### header.route_path
逻辑路径，用于多级路由和问题追踪

---

## 6. 命令协议设计

## 6.1 注册与鉴权

### 6.1.1 NODE_REGISTER
节点连接成功后首先发送注册消息。

请求：
```json
{
  "header": {
    "version": 1,
    "msg_type": "CMD",
    "cmd": "NODE_REGISTER",
    "request_id": "req-001",
    "from_node_id": "temp-or-node-id",
    "to_node_id": "cloud",
    "timestamp": 1710000000,
    "need_ack": true
  },
  "body": {
    "node_id": "optional-uuid",
    "node_name": "Client-A",
    "node_type": "edge",
    "parent_node_id": "",
    "root_gateway_id": "",
    "os_type": "windows",
    "client_version": "0.1.0",
    "lan_ip": "192.168.1.10",
    "wan_ip": "",
    "listen_port": 39001,
    "capabilities": ["browse", "upload", "download", "relay", "repo"],
    "auth": {
      "tenant_code": "default",
      "token": "pre_shared_token"
    }
  }
}
```

响应：
```json
{
  "header": {
    "version": 1,
    "msg_type": "ACK",
    "cmd": "NODE_REGISTER_ACK",
    "request_id": "req-001",
    "from_node_id": "cloud",
    "to_node_id": "node-uuid",
    "timestamp": 1710000001,
    "need_ack": false
  },
  "body": {
    "result": "ok",
    "node_id": "assigned-node-id",
    "session_id": "session-uuid",
    "heartbeat_interval_sec": 3,
    "server_time": 1710000001
  }
}
```

---

## 6.2 心跳与节点树汇总

### 6.2.1 HEARTBEAT
一级节点发给云端；子节点发给父节点。

请求：
```json
{
  "header": {
    "version": 1,
    "msg_type": "CMD",
    "cmd": "HEARTBEAT",
    "request_id": "hb-001",
    "from_node_id": "node-A",
    "to_node_id": "cloud",
    "timestamp": 1710000010,
    "need_ack": false
  },
  "body": {
    "node_status": "online",
    "cpu": 12.5,
    "memory": 48.3,
    "current_tasks": 2,
    "shared_repo_count": 1,
    "child_nodes": [
      {
        "node_id": "A1",
        "node_name": "A1-PC",
        "node_type": "sub",
        "parent_node_id": "A",
        "status": "online",
        "listen_port": 39100,
        "capabilities": ["browse", "upload", "download"]
      },
      {
        "node_id": "A2",
        "node_name": "A2-PC",
        "node_type": "sub",
        "parent_node_id": "A",
        "status": "online",
        "listen_port": 39101,
        "capabilities": ["browse", "download"]
      }
    ]
  }
}
```

说明：
- 初版允许心跳里带子节点摘要
- 后续优化为“增量节点变更事件 + 轻量心跳”

---

## 6.3 获取在线节点列表

### 6.3.1 LIST_ONLINE_NODES_REQ

请求：
```json
{
  "header": {
    "version": 1,
    "msg_type": "CMD",
    "cmd": "LIST_ONLINE_NODES_REQ",
    "request_id": "req-list-001",
    "from_node_id": "node-A",
    "to_node_id": "cloud",
    "timestamp": 1710000020,
    "need_ack": true
  },
  "body": {
    "include_offline": false,
    "include_children": true,
    "filter_keyword": "",
    "page_no": 1,
    "page_size": 100
  }
}
```

响应：
```json
{
  "header": {
    "version": 1,
    "msg_type": "ACK",
    "cmd": "LIST_ONLINE_NODES_ACK",
    "request_id": "req-list-001",
    "from_node_id": "cloud",
    "to_node_id": "node-A",
    "timestamp": 1710000021,
    "need_ack": false
  },
  "body": {
    "total": 3,
    "nodes": [
      {
        "node_id": "node-A",
        "node_name": "Client-A",
        "node_type": "edge",
        "parent_node_id": "",
        "root_gateway_id": "node-A",
        "route_path": ["cloud", "node-A"],
        "status": "online",
        "capabilities": ["browse", "upload", "download", "relay", "repo"]
      },
      {
        "node_id": "node-B1",
        "node_name": "B1-PC",
        "node_type": "sub",
        "parent_node_id": "node-B",
        "root_gateway_id": "node-B",
        "route_path": ["cloud", "node-B", "node-B1"],
        "status": "online",
        "capabilities": ["browse", "download"]
      }
    ]
  }
}
```

---

## 6.4 目录浏览协议

目录浏览与文件传输分开设计。

### 6.4.1 BROWSE_DIR_REQ
请求浏览目标节点上的某一路径。

请求：
```json
{
  "header": {
    "version": 1,
    "msg_type": "CMD",
    "cmd": "BROWSE_DIR_REQ",
    "request_id": "browse-001",
    "from_node_id": "node-A",
    "to_node_id": "node-B1",
    "route_path": ["node-A", "cloud", "node-B", "node-B1"],
    "timestamp": 1710000030,
    "need_ack": true
  },
  "body": {
    "path": "D:/share",
    "list_mode": "normal",
    "show_hidden": false,
    "include_files": true,
    "include_dirs": true,
    "page_no": 1,
    "page_size": 200
  }
}
```

响应：
```json
{
  "header": {
    "version": 1,
    "msg_type": "ACK",
    "cmd": "BROWSE_DIR_ACK",
    "request_id": "browse-001",
    "from_node_id": "node-B1",
    "to_node_id": "node-A",
    "route_path": ["node-B1", "node-B", "cloud", "node-A"],
    "timestamp": 1710000031,
    "need_ack": false
  },
  "body": {
    "path": "D:/share",
    "exists": true,
    "total": 3,
    "items": [
      {
        "name": "docs",
        "full_path": "D:/share/docs",
        "is_dir": true,
        "size": 0,
        "modify_time": "2026-04-22 12:00:00"
      },
      {
        "name": "readme.txt",
        "full_path": "D:/share/readme.txt",
        "is_dir": false,
        "size": 1024,
        "modify_time": "2026-04-22 11:00:00",
        "hash": ""
      }
    ]
  }
}
```

### 6.4.2 LIST_ROOTS_REQ
获取目标节点可浏览的根目录，例如盘符、共享根、仓库根。

### 6.4.3 MAKE_DIR_REQ
远程新建目录（后期功能，可先不做）

### 6.4.4 DELETE_FILE_REQ
远程删除文件（建议后期再做）

### 6.4.5 RENAME_FILE_REQ
远程重命名（后期）

> 初版先实现：`LIST_ROOTS_REQ`、`BROWSE_DIR_REQ`

---

## 6.5 文件传输任务协商

## 6.5.1 FILE_TRANSFER_CREATE_REQ

传文件前必须先创建任务。

请求：
```json
{
  "header": {
    "version": 1,
    "msg_type": "CMD",
    "cmd": "FILE_TRANSFER_CREATE_REQ",
    "request_id": "ft-001",
    "from_node_id": "node-A",
    "to_node_id": "cloud",
    "timestamp": 1710000040,
    "need_ack": true
  },
  "body": {
    "source_node_id": "node-A",
    "target_node_id": "node-B1",
    "transfer_mode": "auto",
    "direction": "upload_to_target",
    "file_name": "test.zip",
    "source_path": "D:/data/test.zip",
    "target_path": "E:/recv/test.zip",
    "file_size": 104857600,
    "file_hash": "",
    "overwrite_policy": "ask",
    "prefer_route": [],
    "allow_server_cache": true
  }
}
```

`transfer_mode`：
- `auto`
- `direct`
- `relay`
- `server_cache`

服务端响应：
```json
{
  "header": {
    "version": 1,
    "msg_type": "ACK",
    "cmd": "FILE_TRANSFER_CREATE_ACK",
    "request_id": "ft-001",
    "from_node_id": "cloud",
    "to_node_id": "node-A",
    "timestamp": 1710000041,
    "need_ack": false
  },
  "body": {
    "result": "ok",
    "task_id": "task-uuid",
    "transfer_id": "transfer-uuid",
    "selected_mode": "relay",
    "route_path": ["node-A", "cloud", "node-B", "node-B1"],
    "chunk_size": 1048576,
    "resume_supported": true,
    "server_cache_token": ""
  }
}
```

---

## 6.5.2 FILE_TRANSFER_ACCEPT_REQ
目标端收到创建通知后确认是否接受。

可由服务端转发到目标节点：

```json
{
  "header": {
    "version": 1,
    "msg_type": "CMD",
    "cmd": "FILE_TRANSFER_ACCEPT_REQ",
    "request_id": "ft-accept-001",
    "from_node_id": "cloud",
    "to_node_id": "node-B1",
    "timestamp": 1710000042,
    "need_ack": true
  },
  "body": {
    "task_id": "task-uuid",
    "transfer_id": "transfer-uuid",
    "source_node_id": "node-A",
    "target_path": "E:/recv/test.zip",
    "file_name": "test.zip",
    "file_size": 104857600,
    "overwrite_policy": "ask"
  }
}
```

目标响应：
```json
{
  "header": {
    "version": 1,
    "msg_type": "ACK",
    "cmd": "FILE_TRANSFER_ACCEPT_ACK",
    "request_id": "ft-accept-001",
    "from_node_id": "node-B1",
    "to_node_id": "cloud",
    "timestamp": 1710000043,
    "need_ack": false
  },
  "body": {
    "result": "accepted",
    "task_id": "task-uuid",
    "resume_offset": 0
  }
}
```

---

## 6.6 数据分块传输协议

## 6.6.1 FILE_CHUNK
实际数据包。

头部示例：
```json
{
  "msg_type": "DATA",
  "cmd": "FILE_CHUNK",
  "request_id": "chunk-001",
  "task_id": "task-uuid",
  "transfer_id": "transfer-uuid",
  "from_node_id": "node-A",
  "to_node_id": "node-B1",
  "chunk_index": 0,
  "offset": 0,
  "chunk_size": 1048576,
  "payload_hash": "",
  "is_last_chunk": false,
  "route_path": ["node-A", "cloud", "node-B", "node-B1"]
}
```

Payload 为二进制块。

---

## 6.6.2 FILE_CHUNK_ACK
目标端或中继端对分块确认。

```json
{
  "header": {
    "version": 1,
    "msg_type": "ACK",
    "cmd": "FILE_CHUNK_ACK",
    "request_id": "chunk-001",
    "from_node_id": "node-B1",
    "to_node_id": "node-A",
    "timestamp": 1710000044,
    "need_ack": false
  },
  "body": {
    "task_id": "task-uuid",
    "transfer_id": "transfer-uuid",
    "chunk_index": 0,
    "offset": 0,
    "result": "ok"
  }
}
```

---

## 6.6.3 FILE_TRANSFER_FINISH
传输完成通知。

---

## 6.6.4 FILE_TRANSFER_ERROR
传输失败通知。

---

## 6.6.5 FILE_TRANSFER_PAUSE / RESUME / CANCEL
后续扩展，建议保留接口定义。

---

## 6.7 仓库协议

仓库是“共享目录注册信息”，不是必须将文件复制到云端。

### 6.7.1 REPO_CREATE_REQ
```json
{
  "header": {
    "version": 1,
    "msg_type": "CMD",
    "cmd": "REPO_CREATE_REQ",
    "request_id": "repo-001",
    "from_node_id": "node-A",
    "to_node_id": "cloud",
    "timestamp": 1710000050,
    "need_ack": true
  },
  "body": {
    "repo_name": "公共资料库",
    "owner_node_id": "node-A",
    "local_path": "D:/repo/public",
    "description": "项目公共资料",
    "access_scope": "all_nodes",
    "is_public": true
  }
}
```

### 6.7.2 REPO_LIST_REQ
获取仓库列表。

### 6.7.3 REPO_BROWSE_REQ
浏览仓库目录，本质上是浏览 owner_node_id 对应路径。

### 6.7.4 REPO_DOWNLOAD_REQ
从仓库下载文件，本质上是创建文件传输任务。

---

## 7. 路由与可达性策略

## 7.1 路由记录
服务端需维护每个节点的：

- `parent_node_id`
- `root_gateway_id`
- `route_path`
- `is_direct_reachable`
- `relay_capable`

## 7.2 路由策略
### 初版建议
1. 如果目标节点是同一父节点下的兄弟节点，并且父节点支持中转，则走父节点
2. 如果源和目标都能连云端，则优先 direct 或 cloud relay
3. 如果目标是子节点，则走其父链
4. 如果无法建立实时链路且允许缓存，则走 server_cache

### 自动模式决策伪代码
```text
if direct_reachable(source, target):
    use direct
else if relay_path_exists(source, target):
    use relay
else if allow_server_cache:
    use server_cache
else:
    fail
```

---

## 8. 断点续传设计

每个文件传输任务记录：

- task_id
- transfer_id
- file_name
- file_size
- file_hash
- chunk_size
- current_offset
- completed_chunks
- state

恢复时：
- 目标端返回已写入偏移量 `resume_offset`
- 源端从该偏移继续发送

初版可先做“按连续 offset 续传”，不必先做复杂块位图。

---

## 9. MySQL 数据表设计

以下为建议表结构。

## 9.1 节点表 `ft_node`
```sql
CREATE TABLE ft_node (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    node_id VARCHAR(64) NOT NULL UNIQUE,
    node_name VARCHAR(128) NOT NULL,
    node_type VARCHAR(32) NOT NULL,
    parent_node_id VARCHAR(64) DEFAULT NULL,
    root_gateway_id VARCHAR(64) DEFAULT NULL,
    route_path VARCHAR(512) DEFAULT NULL,
    tenant_code VARCHAR(64) DEFAULT 'default',
    os_type VARCHAR(32) DEFAULT NULL,
    client_version VARCHAR(32) DEFAULT NULL,
    lan_ip VARCHAR(64) DEFAULT NULL,
    wan_ip VARCHAR(64) DEFAULT NULL,
    listen_port INT DEFAULT NULL,
    status VARCHAR(32) DEFAULT 'offline',
    last_heartbeat_time DATETIME DEFAULT NULL,
    capabilities_json JSON DEFAULT NULL,
    remarks VARCHAR(255) DEFAULT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    INDEX idx_parent_node_id(parent_node_id),
    INDEX idx_root_gateway_id(root_gateway_id),
    INDEX idx_status(status)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
```

## 9.2 节点会话表 `ft_node_session`
```sql
CREATE TABLE ft_node_session (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    session_id VARCHAR(64) NOT NULL UNIQUE,
    node_id VARCHAR(64) NOT NULL,
    connect_time DATETIME NOT NULL,
    disconnect_time DATETIME DEFAULT NULL,
    remote_ip VARCHAR(64) DEFAULT NULL,
    remote_port INT DEFAULT NULL,
    is_online TINYINT NOT NULL DEFAULT 1,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    INDEX idx_node_id(node_id),
    INDEX idx_is_online(is_online)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
```

## 9.3 节点心跳历史表 `ft_node_heartbeat_log`
```sql
CREATE TABLE ft_node_heartbeat_log (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    node_id VARCHAR(64) NOT NULL,
    session_id VARCHAR(64) DEFAULT NULL,
    cpu_usage DECIMAL(8,2) DEFAULT NULL,
    memory_usage DECIMAL(8,2) DEFAULT NULL,
    current_tasks INT DEFAULT 0,
    child_count INT DEFAULT 0,
    heartbeat_time DATETIME NOT NULL,
    raw_json JSON DEFAULT NULL,
    INDEX idx_node_id(node_id),
    INDEX idx_heartbeat_time(heartbeat_time)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
```

## 9.4 仓库表 `ft_repo`
```sql
CREATE TABLE ft_repo (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    repo_id VARCHAR(64) NOT NULL UNIQUE,
    repo_name VARCHAR(128) NOT NULL,
    owner_node_id VARCHAR(64) NOT NULL,
    local_path VARCHAR(512) NOT NULL,
    description VARCHAR(255) DEFAULT NULL,
    access_scope VARCHAR(64) DEFAULT 'all_nodes',
    is_public TINYINT NOT NULL DEFAULT 1,
    status VARCHAR(32) NOT NULL DEFAULT 'online',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    INDEX idx_owner_node_id(owner_node_id),
    INDEX idx_status(status)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
```

## 9.5 文件传输任务表 `ft_transfer_task`
```sql
CREATE TABLE ft_transfer_task (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    task_id VARCHAR(64) NOT NULL UNIQUE,
    transfer_id VARCHAR(64) NOT NULL UNIQUE,
    source_node_id VARCHAR(64) NOT NULL,
    target_node_id VARCHAR(64) NOT NULL,
    selected_mode VARCHAR(32) NOT NULL,
    route_path VARCHAR(1024) DEFAULT NULL,
    file_name VARCHAR(255) NOT NULL,
    source_path VARCHAR(512) DEFAULT NULL,
    target_path VARCHAR(512) DEFAULT NULL,
    file_size BIGINT NOT NULL DEFAULT 0,
    file_hash VARCHAR(128) DEFAULT NULL,
    chunk_size INT NOT NULL DEFAULT 1048576,
    resume_offset BIGINT NOT NULL DEFAULT 0,
    transferred_bytes BIGINT NOT NULL DEFAULT 0,
    state VARCHAR(32) NOT NULL DEFAULT 'created',
    error_code VARCHAR(64) DEFAULT NULL,
    error_message VARCHAR(255) DEFAULT NULL,
    created_by_node_id VARCHAR(64) DEFAULT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    accepted_at DATETIME DEFAULT NULL,
    started_at DATETIME DEFAULT NULL,
    finished_at DATETIME DEFAULT NULL,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    INDEX idx_source_node_id(source_node_id),
    INDEX idx_target_node_id(target_node_id),
    INDEX idx_state(state),
    INDEX idx_created_at(created_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
```

## 9.6 文件传输块状态表 `ft_transfer_chunk`
```sql
CREATE TABLE ft_transfer_chunk (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    task_id VARCHAR(64) NOT NULL,
    chunk_index BIGINT NOT NULL,
    offset_bytes BIGINT NOT NULL,
    chunk_size INT NOT NULL,
    state VARCHAR(32) NOT NULL DEFAULT 'pending',
    checksum VARCHAR(128) DEFAULT NULL,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    UNIQUE KEY uk_task_chunk(task_id, chunk_index),
    INDEX idx_task_id(task_id),
    INDEX idx_state(state)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
```

## 9.7 命令日志表 `ft_command_log`
```sql
CREATE TABLE ft_command_log (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    request_id VARCHAR(64) NOT NULL,
    session_id VARCHAR(64) DEFAULT NULL,
    from_node_id VARCHAR(64) DEFAULT NULL,
    to_node_id VARCHAR(64) DEFAULT NULL,
    cmd VARCHAR(64) NOT NULL,
    msg_type VARCHAR(16) NOT NULL,
    result VARCHAR(32) DEFAULT NULL,
    error_code VARCHAR(64) DEFAULT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    raw_json JSON DEFAULT NULL,
    INDEX idx_request_id(request_id),
    INDEX idx_cmd(cmd),
    INDEX idx_created_at(created_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
```

## 9.8 文件暂存记录表 `ft_server_cache_file`
```sql
CREATE TABLE ft_server_cache_file (
    id BIGINT PRIMARY KEY AUTO_INCREMENT,
    cache_file_id VARCHAR(64) NOT NULL UNIQUE,
    task_id VARCHAR(64) NOT NULL,
    storage_path VARCHAR(512) NOT NULL,
    file_name VARCHAR(255) NOT NULL,
    file_size BIGINT NOT NULL DEFAULT 0,
    file_hash VARCHAR(128) DEFAULT NULL,
    state VARCHAR(32) NOT NULL DEFAULT 'stored',
    expire_time DATETIME DEFAULT NULL,
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    INDEX idx_task_id(task_id),
    INDEX idx_expire_time(expire_time)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
```

---

## 10. 服务端与客户端模块接口设计

以下是建议的代码模块划分。Codex 必须按模块逐步生成，不要一次写成巨大耦合代码。

## 10.1 云服务端模块

### 10.1.1 NodeConnectionManager
职责：
- 管理所有在线 socket/session
- 维护 node_id -> connection 映射
- 维护 session_id -> connection 映射

主要接口：
- `onClientConnected(socket)`
- `onClientDisconnected(sessionId)`
- `sendToNode(nodeId, packet)`
- `broadcast(packet)`

### 10.1.2 NodeRegistryService
职责：
- 节点注册
- 节点上线/离线
- 节点树更新
- 节点能力更新

主要接口：
- `registerNode(RegisterRequest)`
- `updateHeartbeat(HeartbeatRequest)`
- `markOffline(nodeId)`
- `listOnlineNodes(Filter)`

### 10.1.3 RouteService
职责：
- 生成 source -> target 路由
- 判断是否可直连
- 判断是否可中转
- 返回 route_path

主要接口：
- `resolveRoute(sourceNodeId, targetNodeId, mode)`
- `isDirectReachable(source, target)`
- `buildRelayPath(source, target)`

### 10.1.4 BrowseService
职责：
- 转发目录浏览请求
- 匹配响应
- 处理超时

主要接口：
- `browseDir(sourceNodeId, targetNodeId, path)`
- `listRoots(sourceNodeId, targetNodeId)`

### 10.1.5 TransferTaskService
职责：
- 创建任务
- 更新任务状态
- 记录分块进度
- 断点续传恢复

主要接口：
- `createTransferTask(CreateReq)`
- `acceptTransferTask(AcceptReq)`
- `updateChunkProgress(TaskId, ChunkInfo)`
- `finishTask(taskId)`
- `failTask(taskId, error)`

### 10.1.6 RelayService
职责：
- 中继 DATA 帧
- 控制流量
- 记录中继进度

主要接口：
- `relayPacket(packet)`
- `relayChunk(taskId, chunk)`

### 10.1.7 RepoService
职责：
- 仓库注册
- 仓库列表
- 仓库状态校验

主要接口：
- `createRepo(req)`
- `listRepos(filter)`
- `browseRepo(repoId, path)`

### 10.1.8 StorageService
职责：
- 服务端临时缓存文件
- 文件清理

主要接口：
- `saveTempChunk(taskId, chunk)`
- `mergeTempFile(taskId)`
- `removeExpiredCache()`

### 10.1.9 ProtocolCodec
职责：
- JSON 命令编解码
- 二进制帧编码/解码
- 粘包拆包处理

主要接口：
- `encodeCmd(packet)`
- `decodeCmd(bytes)`
- `encodeDataFrame(header, payload)`
- `decodeDataFrame(bytes)`

---

## 10.2 一级客户端模块

### 10.2.1 CloudClient
职责：
- 连接云服务端
- 注册
- 心跳
- 接收转发命令

接口：
- `connectToCloud()`
- `registerToCloud()`
- `sendHeartbeat()`
- `handleCloudPacket(packet)`

### 10.2.2 LocalSubServer
职责：
- 监听本地子客户端
- 子客户端注册
- 子客户端心跳
- 将子客户端信息上报云端

接口：
- `startListen(port)`
- `onSubClientConnected()`
- `onSubHeartbeat()`
- `forwardSubCommand()`

### 10.2.3 LocalNodeManager
职责：
- 管理本地子节点清单
- 聚合状态
- 维护 parent-child 关系

### 10.2.4 FileBrowseAgent
职责：
- 提供本机目录浏览能力

接口：
- `listRoots()`
- `browseDir(path)`

### 10.2.5 FileTransferAgent
职责：
- 读取本地文件
- 写入本地文件
- 发送/接收文件块
- 断点续传

接口：
- `sendFile(taskInfo)`
- `receiveFile(taskInfo)`
- `readChunk(path, offset, size)`
- `writeChunk(path, offset, data)`

### 10.2.6 RepoAgent
职责：
- 本地仓库注册
- 仓库可用性检查

---

## 10.3 子客户端模块

与一级客户端类似，但不需要 LocalSubServer，主要具备：

- ParentClient
- HeartbeatService
- FileBrowseAgent
- FileTransferAgent
- RepoAgent

---

## 11. 权限与安全建议

初版可采用轻量方案：

1. 节点注册使用预共享 token
2. 云服务端维护 tenant_code
3. 仓库访问按：
   - all_nodes
   - same_root_gateway
   - whitelist
4. 文件浏览与传输由云端下发授权票据 `access_token`
5. 后续再升级 TLS、签名、防重放

---

## 12. 错误码建议

```text
0       SUCCESS
1001    INVALID_REQUEST
1002    AUTH_FAILED
1003    NODE_NOT_FOUND
1004    NODE_OFFLINE
1005    ROUTE_NOT_FOUND
1006    PERMISSION_DENIED
1007    PATH_NOT_FOUND
1008    FILE_ALREADY_EXISTS
1009    FILE_IO_ERROR
1010    TASK_NOT_FOUND
1011    TASK_STATE_INVALID
1012    CHUNK_MISMATCH
1013    STORAGE_NOT_ENOUGH
1014    TIMEOUT
1015    UNSUPPORTED_MODE
```

---

## 13. 分阶段开发要求（强制）

Codex 不要一次生成整套复杂系统，必须按阶段开发。

## 阶段 1：基础控制面
目标：
- 云服务端 TCP 长连接
- 一级客户端连接云端
- 注册 / 心跳 / 在线节点列表
- MySQL 节点表落库
- 简单协议编解码

交付：
- 能看到在线一级节点
- 节点断开后状态更新

## 阶段 2：多级子节点
目标：
- 一级客户端本地监听子客户端
- 子客户端注册父节点
- 父节点将子节点信息汇总上报云端
- 云端展示完整节点树

交付：
- 在线节点树含一级/二级/三级节点
- route_path 正确维护

## 阶段 3：目录浏览
目标：
- LIST_ROOTS_REQ
- BROWSE_DIR_REQ
- 云端转发目录请求
- 目标节点返回目录结果

交付：
- 任意逻辑可达节点能浏览目标节点目录

## 阶段 4：基础文件传输
目标：
- FILE_TRANSFER_CREATE_REQ
- relay 模式文件传输
- 分块上传/下载
- 简单断点续传

交付：
- A 到 B 可经云中继传文件

## 阶段 5：多级链路中转
目标：
- A -> Parent -> Cloud -> Parent -> B 的链路转发
- 中转统计
- 分块确认

## 阶段 6：仓库功能
目标：
- 仓库注册
- 仓库列表
- 仓库浏览
- 仓库下载

## 阶段 7：优化与安全
目标：
- 权限控制
- 传输限速
- 并发任务控制
- 缓存模式
- 日志与运维

---

## 14. 技术实现建议（给 Codex 的约束）

以下为建议技术栈，Codex 生成代码时必须遵守：

### 若使用 C++/Qt
- Qt 5.12 兼容
- 使用 `QTcpServer` / `QTcpSocket`
- JSON 使用 `QJsonDocument/QJsonObject`
- MySQL 使用 `QSqlDatabase/QSqlQuery`
- 文件 IO 使用 `QFile`
- 线程可用 `QThread` 或 `QtConcurrent`
- 协议编解码要单独封装类
- 禁止把业务逻辑直接塞进 socket 回调里
- 每个服务类职责单一

### 若使用 Node.js（若后续选 Node）
- 服务端使用 TypeScript + NestJS 或 Express + 模块化结构
- socket 层与 service 层分离
- MySQL 使用 Prisma 或 TypeORM
- 文件流使用 stream，不得整文件读入内存

> 当前更偏向按 C++/Qt 风格设计，因为后续客户端和局域网中转更适合原生程序。

---

## 15. 编码规范要求（给 Codex）

1. 先生成项目目录结构，再逐个模块实现
2. 每个类必须有清晰头文件/实现文件
3. 必须补充中文注释
4. 不要省略错误处理
5. 不要写“演示性质”的伪代码冒充正式代码
6. 每个阶段都应能编译通过
7. 每新增协议命令时，同步补充：
   - 协议枚举
   - 请求/响应结构体
   - 编解码逻辑
   - 服务处理逻辑
8. 所有 request/ack/error 必须带 request_id
9. 所有文件传输必须基于 task_id/transfer_id
10. 大文件不能一次读入内存

---

## 16. 推荐目录结构

```text
FileTransferSystem/
├─ docs/
│  ├─ codex.md
│  ├─ protocol.md
│  ├─ database.sql
│  └─ roadmap.md
├─ common/
│  ├─ protocol/
│  │  ├─ FtProtocolDef.h
│  │  ├─ FtProtocolCodec.h
│  │  └─ FtProtocolCodec.cpp
│  ├─ model/
│  │  ├─ FtNodeInfo.h
│  │  ├─ FtTransferTask.h
│  │  └─ FtRepoInfo.h
│  ├─ util/
│  └─ db/
├─ cloud_server/
│  ├─ main.cpp
│  ├─ network/
│  ├─ service/
│  ├─ repository/
│  └─ config/
├─ edge_client/
│  ├─ main.cpp
│  ├─ cloud/
│  ├─ localserver/
│  ├─ service/
│  └─ config/
├─ sub_client/
│  ├─ main.cpp
│  ├─ parent/
│  ├─ service/
│  └─ config/
└─ tests/
```

---

## 17. 第一轮就该让 Codex 产出的内容

第一轮不要让 Codex 直接做全部功能，而是先做下面这些：

1. 项目目录结构
2. 协议公共头文件
3. 节点注册/心跳 JSON 协议
4. 云服务端 TCP 基础框架
5. 一级客户端连接云端并注册
6. MySQL 节点表 SQL
7. 节点在线状态落库
8. 在线节点列表查询接口

---

## 18. 可直接给 Codex 的总提示词

下面这段可直接作为 Codex 的主任务说明：

```text
你现在要开发一个“分层节点文件传输系统”，请严格按模块化工程方式实现，不要一次性把所有逻辑写死在一个类里。系统包含一个部署在公网云服务器上的中心服务端、多个可以直接连接云端的一级客户端，以及多个通过一级客户端接入的二级/三级子客户端。

核心要求：
1. 一级客户端连接云服务端，完成注册、鉴权、心跳。
2. 子客户端连接父节点，父节点负责汇总子节点状态上报云端。
3. 云端维护全局节点树，支持查看所有在线节点。
4. 节点之间支持目录浏览和文件传输，这两个功能必须拆开设计。
5. 文件传输支持 direct / relay / server_cache 三种模式，但初版先实现 relay。
6. 文件传输必须先创建 transfer task，再按 chunk 分块传输，不允许整文件一次读入内存。
7. 任意节点可以把本地目录注册成 repo 仓库，云端维护仓库列表。
8. 元数据全部落地到 MySQL。
9. 所有协议消息必须包含 version、msg_type、cmd、request_id、from_node_id、to_node_id、timestamp 等字段。
10. 代码必须适配 Qt 5.12 / C++，类职责清晰，带中文注释。

开发方式要求：
- 先生成目录结构和公共协议模块
- 再实现云服务端基础注册/心跳/在线节点功能
- 再实现多级子节点
- 再实现目录浏览
- 再实现文件传输
- 再实现仓库能力
- 每一阶段都保证能编译通过
- 任何时候不要偷懒省略错误处理
- 每新增协议命令都同步补充协议枚举、数据结构、编解码和处理逻辑

先从第一阶段开始：
A. 创建项目基础目录结构
B. 创建公共协议头文件与 JSON 编解码类
C. 创建 MySQL 建表 SQL
D. 创建云服务端基础 TCP 框架
E. 创建一级客户端注册/心跳逻辑
F. 实现在线节点列表查询
完成后输出关键源码文件，不要跳到后续阶段。
```

---

## 19. 建议的 codex.md 使用方式

建议把本文件作为 `docs/codex.md` 主文档，然后在每次让 Codex 开发前，再补一段当前进度：

### 当前进度模板
```markdown
## 当前开发进度
- 已完成：
  - 公共协议定义
  - 节点注册
  - 心跳保活
- 当前目标：
  - 实现在线节点列表
- 当前约束：
  - 使用 Qt 5.12
  - 使用 MinGW 可编译
  - 所有新增类必须加中文注释
  - 不修改已确认稳定的 ProtocolCodec 接口
```

这样可以让 Codex 分阶段推进，而不是反复推翻重写。

---

## 20. 本轮输出要求总结（给 Codex）

本文件是总需求，不代表要一次做完。

### 永久规则
- 不做大而全一次性代码
- 不写伪代码冒充完成
- 不跳阶段
- 不省略协议定义
- 不省略数据库设计
- 不省略错误处理
- 不把目录浏览和文件传输混成一个命令

### 初版最低可交付目标
- 云服务端可启动
- 一级客户端可注册并发送心跳
- 云端 MySQL 可看到节点记录
- 客户端可请求在线节点列表

---

## 21. 后续可扩展方向

1. 节点权限分组
2. 传输限速
3. 文件 MD5/SHA256 校验
4. 服务端缓存过期清理
5. 任务优先级
6. UI 客户端（类 Xftp/ToDesk）
7. P2P 打洞（后期）
8. TLS 加密
9. 断点续传位图
10. 仓库索引缓存

---

## 22. 最终说明

本项目的本质不是简单上传下载，而是：

- 中心调度
- 多级节点接入
- 目录浏览
- 文件分块传输
- 链路中转
- 仓库共享

因此实现必须优先保证：

1. 协议统一
2. 节点树清晰
3. 路由明确
4. 数据结构稳定
5. 分阶段可落地

请严格以工程化方式推进。
