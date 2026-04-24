# protocol.md

# 分层节点文件传输与仓库共享系统通信协议说明

版本：v1.0  
适用范围：Cloud Hub Server / Level-1 Edge Client / Sub Client  
协议目标：统一定义控制面消息、数据面消息、目录浏览交互、文件传输协商、中转路由、仓库操作与错误处理。

---

# 1. 协议总览

本系统协议分为两层：

1. **控制面协议（Control Plane）**
   - 使用长连接 TCP
   - 消息体使用 JSON
   - 用于注册、登录、心跳、节点列表、目录浏览、仓库管理、传输任务协商、状态通知

2. **数据面协议（Data Plane）**
   - 初版建议复用同一条 TCP 连接
   - 使用二进制帧传输文件块
   - 后续可扩展为独立数据连接

设计原则：

- 控制面与数据面分离
- 所有节点都抽象为统一 Node
- 所有命令均支持 request/response
- 多级路由必须显式记录 route_path
- 文件浏览与文件传输严格分离
- 协议字段稳定、易于序列化、易于记录日志

---

# 2. 连接模型

## 2.1 节点连接关系

- 一级客户端连接云服务端
- 二级/三级子客户端连接其父节点
- 父节点将子节点摘要汇总上报给云端
- 云端维护完整逻辑节点树

## 2.2 会话模型

每条控制连接对应一个 session：

- `session_id`：服务端生成的会话标识
- `node_id`：节点唯一ID
- `parent_node_id`：父节点ID
- `root_gateway_id`：顶层一级网关ID
- `route_path`：云端到目标节点的逻辑路径

## 2.3 传输模式

- `DIRECT`：源节点直连目标节点
- `RELAY`：通过路由链中转
- `SERVER_CACHE`：上传至云端暂存后再下载

---

# 3. 帧格式定义

## 3.1 文本命令帧

控制面消息统一使用 JSON：

```json
{
  "header": {
    "version": 1,
    "msg_type": "CMD",
    "cmd": "NODE_REGISTER_REQ",
    "request_id": "2f0f5907-0779-4f36-8a37-948dca116111",
    "session_id": "",
    "from_node_id": "node-edge-a",
    "to_node_id": "cloud",
    "route_path": ["node-edge-a", "cloud"],
    "timestamp": 1710000000,
    "need_ack": true
  },
  "body": {}
}
```

### 3.1.1 header 字段说明

| 字段 | 类型 | 必填 | 说明 |
|---|---|---:|---|
| version | int | 是 | 协议版本，初版固定为 1 |
| msg_type | string | 是 | `CMD` / `BIN` / `EVENT` |
| cmd | string | 是 | 命令字 |
| request_id | string | 是 | 请求唯一ID，UUID |
| session_id | string | 否 | 登录成功后分配 |
| from_node_id | string | 是 | 发起节点ID |
| to_node_id | string | 是 | 目标节点ID |
| route_path | array | 否 | 当前路由路径 |
| timestamp | long | 是 | Unix 时间戳（秒） |
| need_ack | bool | 否 | 是否需要应答 |

## 3.2 二进制数据帧

用于文件块传输。

### 3.2.1 逻辑结构

```text
+----------------+----------------+----------------+----------------+
| Magic(4)       | Version(2)     | FrameType(2)   | HeaderLen(4)   |
+----------------+----------------+----------------+----------------+
| PayloadLen(8)                                                  |
+----------------------------------------------------------------+
| HeaderJson(HeaderLen bytes)                                    |
+----------------------------------------------------------------+
| Payload(PayloadLen bytes)                                      |
+----------------------------------------------------------------+
```

### 3.2.2 固定头字段

| 字段 | 类型 | 说明 |
|---|---|---|
| Magic | uint32 | 固定魔数，建议 `0x46544631` (`FTF1`) |
| Version | uint16 | 协议版本 |
| FrameType | uint16 | `1=FILE_CHUNK`, `2=FILE_CHUNK_ACK`, `3=FILE_STREAM_END`, `4=FILE_STREAM_ERROR` |
| HeaderLen | uint32 | Header JSON 字节长度 |
| PayloadLen | uint64 | 负载字节长度 |

### 3.2.3 HeaderJson 推荐内容

```json
{
  "request_id": "uuid",
  "transfer_id": "tr_20260422_000001",
  "file_id": "uuid",
  "from_node_id": "nodeA",
  "to_node_id": "nodeB",
  "relay_chain": ["nodeA", "cloud", "nodeB"],
  "chunk_index": 12,
  "chunk_offset": 12582912,
  "chunk_size": 1048576,
  "file_size": 987654321,
  "checksum_type": "sha256",
  "chunk_checksum": "hexstring"
}
```

---

# 4. 通用字段定义

## 4.1 Node 基础字段

| 字段 | 类型 | 说明 |
|---|---|---|
| node_id | string | 节点唯一ID，建议 UUID 或预生成设备指纹ID |
| node_name | string | 节点显示名称 |
| node_type | string | `cloud` / `edge` / `sub` |
| parent_node_id | string | 父节点ID，一级节点可为空或固定为 `cloud` |
| root_gateway_id | string | 所属顶层一级网关ID |
| route_path | string/array | 逻辑路径，如 `cloud/edgeA/subA1` |
| os_type | string | `windows` / `linux` |
| client_version | string | 客户端版本号 |
| lan_ip | string | 局域网 IP |
| wan_ip | string | 公网 IP |
| listen_port | int | 服务监听端口 |
| capabilities | array | 支持能力，如 browse/upload/download/relay/repo |
| node_status | string | `online` / `offline` / `suspect_offline` / `disabled` |

## 4.2 FileEntry 字段

| 字段 | 类型 | 说明 |
|---|---|---|
| entry_name | string | 文件或目录名称 |
| entry_path | string | 节点内逻辑路径 |
| entry_type | string | `file` / `dir` / `drive` |
| size | long | 文件大小，目录可为 0 |
| modify_time | string | ISO 时间字符串 |
| can_read | bool | 可读 |
| can_write | bool | 可写 |
| hidden | bool | 是否隐藏 |

## 4.3 TransferTask 字段

| 字段 | 类型 | 说明 |
|---|---|---|
| transfer_id | string | 传输任务唯一ID |
| transfer_mode | string | `DIRECT` / `RELAY` / `SERVER_CACHE` |
| direction | string | `UPLOAD` / `DOWNLOAD` / `SYNC_PUSH` |
| source_node_id | string | 源节点 |
| target_node_id | string | 目标节点 |
| relay_path | array | 中转路径 |
| file_name | string | 文件名 |
| source_path | string | 源路径 |
| target_path | string | 目标路径 |
| file_size | long | 文件大小 |
| chunk_size | int | 分块大小 |
| checksum_type | string | `md5` / `sha256` |
| file_checksum | string | 全文件校验值 |
| task_status | string | 任务状态 |

---

# 5. 控制面命令定义

统一命名规范：

- 请求：`XXX_REQ`
- 响应：`XXX_RSP`
- 通知：`XXX_NOTIFY`
- 事件：`XXX_EVENT`

## 5.1 注册与鉴权

### 5.1.1 NODE_REGISTER_REQ

用途：节点首次接入或重连时注册。

#### body

```json
{
  "auth": {
    "auth_type": "token",
    "token": "pre_shared_token_or_temp_token"
  },
  "node": {
    "node_id": "node-edge-a",
    "node_name": "设计部网关A",
    "node_type": "edge",
    "parent_node_id": "cloud",
    "root_gateway_id": "node-edge-a",
    "route_path": "cloud/node-edge-a",
    "os_type": "windows",
    "client_version": "0.1.0",
    "lan_ip": "192.168.1.10",
    "wan_ip": "1.2.3.4",
    "listen_port": 29301,
    "capabilities": ["browse", "upload", "download", "relay", "repo"]
  }
}
```

### 5.1.2 NODE_REGISTER_RSP

```json
{
  "result": 0,
  "message": "ok",
  "session": {
    "session_id": "sess_xxx",
    "heartbeat_interval_sec": 3,
    "heartbeat_timeout_sec": 10,
    "server_time": 1710000000
  },
  "node": {
    "node_id": "node-edge-a",
    "accepted": true,
    "status": "online"
  }
}
```

## 5.2 心跳与子节点汇总

### 5.2.1 NODE_HEARTBEAT_REQ

用途：节点保活；父节点可同时汇总下级节点摘要。

```json
{
  "node_id": "node-edge-a",
  "session_id": "sess_xxx",
  "load": {
    "cpu": 20,
    "memory": 42,
    "disk_free_mb": 123456,
    "uploading_tasks": 1,
    "downloading_tasks": 2
  },
  "children": [
    {
      "node_id": "node-sub-a1",
      "node_name": "工位A1",
      "parent_node_id": "node-edge-a",
      "root_gateway_id": "node-edge-a",
      "route_path": "cloud/node-edge-a/node-sub-a1",
      "node_type": "sub",
      "status": "online",
      "lan_ip": "10.0.0.21",
      "listen_port": 29301,
      "capabilities": ["browse", "upload", "download"]
    }
  ]
}
```

### 5.2.2 NODE_HEARTBEAT_RSP

```json
{
  "result": 0,
  "message": "ok",
  "server_time": 1710000003,
  "commands": [
    {
      "cmd": "PULL_ONLINE_NODE_LIST_NOTIFY"
    }
  ]
}
```

## 5.3 在线节点列表

### 5.3.1 ONLINE_NODE_LIST_REQ

```json
{
  "filter": {
    "only_online": true,
    "node_name_like": "",
    "capability": "browse"
  },
  "page": {
    "page_no": 1,
    "page_size": 200
  }
}
```

### 5.3.2 ONLINE_NODE_LIST_RSP

```json
{
  "result": 0,
  "message": "ok",
  "total": 3,
  "nodes": [
    {
      "node_id": "node-edge-a",
      "node_name": "设计部网关A",
      "node_type": "edge",
      "parent_node_id": "cloud",
      "root_gateway_id": "node-edge-a",
      "route_path": "cloud/node-edge-a",
      "status": "online",
      "capabilities": ["browse", "upload", "download", "relay", "repo"]
    },
    {
      "node_id": "node-sub-a1",
      "node_name": "工位A1",
      "node_type": "sub",
      "parent_node_id": "node-edge-a",
      "root_gateway_id": "node-edge-a",
      "route_path": "cloud/node-edge-a/node-sub-a1",
      "status": "online",
      "capabilities": ["browse", "download"]
    }
  ]
}
```

## 5.4 节点列表变更通知

### 5.4.1 ONLINE_NODE_CHANGED_NOTIFY

```json
{
  "change_type": "upsert",
  "node": {
    "node_id": "node-sub-a1",
    "node_name": "工位A1",
    "status": "online"
  }
}
```

---

# 6. 目录浏览协议

目录浏览只属于控制面命令，不走数据面。

## 6.1 获取逻辑根列表

### 6.1.1 BROWSE_ROOTS_REQ

```json
{
  "target_node_id": "node-sub-a1"
}
```

### 6.1.2 BROWSE_ROOTS_RSP

```json
{
  "result": 0,
  "message": "ok",
  "target_node_id": "node-sub-a1",
  "entries": [
    {
      "entry_name": "C:",
      "entry_path": "C:/",
      "entry_type": "drive",
      "size": 0,
      "modify_time": "",
      "can_read": true,
      "can_write": true,
      "hidden": false
    },
    {
      "entry_name": "D:",
      "entry_path": "D:/",
      "entry_type": "drive",
      "size": 0,
      "modify_time": "",
      "can_read": true,
      "can_write": true,
      "hidden": false
    }
  ]
}
```

## 6.2 获取目录列表

### 6.2.1 BROWSE_LIST_REQ

```json
{
  "target_node_id": "node-sub-a1",
  "path": "D:/资料",
  "show_hidden": false,
  "page": {
    "page_no": 1,
    "page_size": 500
  }
}
```

### 6.2.2 BROWSE_LIST_RSP

```json
{
  "result": 0,
  "message": "ok",
  "target_node_id": "node-sub-a1",
  "path": "D:/资料",
  "entries": [
    {
      "entry_name": "文档",
      "entry_path": "D:/资料/文档",
      "entry_type": "dir",
      "size": 0,
      "modify_time": "2026-04-22T12:00:00",
      "can_read": true,
      "can_write": true,
      "hidden": false
    },
    {
      "entry_name": "readme.txt",
      "entry_path": "D:/资料/readme.txt",
      "entry_type": "file",
      "size": 1024,
      "modify_time": "2026-04-22T12:01:00",
      "can_read": true,
      "can_write": true,
      "hidden": false
    }
  ]
}
```

## 6.3 创建目录

### 6.3.1 BROWSE_MKDIR_REQ

```json
{
  "target_node_id": "node-sub-a1",
  "parent_path": "D:/资料",
  "dir_name": "新目录"
}
```

### 6.3.2 BROWSE_MKDIR_RSP

```json
{
  "result": 0,
  "message": "mkdir success",
  "full_path": "D:/资料/新目录"
}
```

## 6.4 删除文件或目录

### 6.4.1 BROWSE_DELETE_REQ

```json
{
  "target_node_id": "node-sub-a1",
  "path": "D:/资料/old.txt",
  "recursive": false
}
```

### 6.4.2 BROWSE_DELETE_RSP

```json
{
  "result": 0,
  "message": "delete success"
}
```

## 6.5 文件/目录重命名

### 6.5.1 BROWSE_RENAME_REQ

```json
{
  "target_node_id": "node-sub-a1",
  "path": "D:/资料/old.txt",
  "new_name": "new.txt"
}
```

### 6.5.2 BROWSE_RENAME_RSP

```json
{
  "result": 0,
  "message": "rename success",
  "new_path": "D:/资料/new.txt"
}
```

## 6.6 获取文件信息

### 6.6.1 BROWSE_STAT_REQ

```json
{
  "target_node_id": "node-sub-a1",
  "path": "D:/资料/readme.txt"
}
```

### 6.6.2 BROWSE_STAT_RSP

```json
{
  "result": 0,
  "message": "ok",
  "entry": {
    "entry_name": "readme.txt",
    "entry_path": "D:/资料/readme.txt",
    "entry_type": "file",
    "size": 1024,
    "modify_time": "2026-04-22T12:01:00",
    "can_read": true,
    "can_write": true,
    "hidden": false
  }
}
```

---

# 7. 文件传输协商协议

## 7.1 创建文件传输任务

### 7.1.1 FILE_TRANSFER_CREATE_REQ

由发起节点创建传输任务。可用于上传、下载、转发、仓库下载。

```json
{
  "transfer_mode_preference": ["DIRECT", "RELAY", "SERVER_CACHE"],
  "direction": "UPLOAD",
  "source_node_id": "nodeA",
  "target_node_id": "nodeB",
  "source_path": "D:/资料/readme.txt",
  "target_path": "E:/接收/readme.txt",
  "file_name": "readme.txt",
  "file_size": 1024,
  "chunk_size": 1048576,
  "checksum_type": "sha256",
  "file_checksum": "abcdef123456",
  "overwrite_policy": "rename",
  "resume_supported": true,
  "repo_id": null
}
```

### 7.1.2 FILE_TRANSFER_CREATE_RSP

```json
{
  "result": 0,
  "message": "ok",
  "transfer": {
    "transfer_id": "tr_20260422_000001",
    "transfer_mode": "RELAY",
    "direction": "UPLOAD",
    "source_node_id": "nodeA",
    "target_node_id": "nodeB",
    "relay_path": ["nodeA", "cloud", "nodeB"],
    "task_status": "PENDING_ACCEPT",
    "chunk_size": 1048576,
    "resume_from_chunk": 0,
    "server_cache_token": "",
    "expire_time": "2026-04-22T18:00:00"
  }
}
```

## 7.2 目标节点确认接收

### 7.2.1 FILE_TRANSFER_ACCEPT_REQ

```json
{
  "transfer_id": "tr_20260422_000001",
  "accept": true,
  "target_path": "E:/接收/readme.txt",
  "overwrite_policy": "rename"
}
```

### 7.2.2 FILE_TRANSFER_ACCEPT_RSP

```json
{
  "result": 0,
  "message": "accepted",
  "transfer_id": "tr_20260422_000001",
  "task_status": "READY"
}
```

## 7.3 任务状态通知

### 7.3.1 FILE_TRANSFER_STATUS_NOTIFY

```json
{
  "transfer_id": "tr_20260422_000001",
  "task_status": "TRANSFERRING",
  "progress": {
    "total_bytes": 1024,
    "sent_bytes": 512,
    "acked_bytes": 512,
    "percent": 50.0,
    "speed_bps": 1048576
  }
}
```

### 7.3.2 任务状态枚举

- `PENDING_ACCEPT`
- `READY`
- `TRANSFERRING`
- `PAUSED`
- `FINISHED`
- `FAILED`
- `CANCELED`
- `EXPIRED`

## 7.4 暂停、恢复、取消

### 7.4.1 FILE_TRANSFER_PAUSE_REQ

```json
{
  "transfer_id": "tr_20260422_000001"
}
```

### 7.4.2 FILE_TRANSFER_RESUME_REQ

```json
{
  "transfer_id": "tr_20260422_000001"
}
```

### 7.4.3 FILE_TRANSFER_CANCEL_REQ

```json
{
  "transfer_id": "tr_20260422_000001",
  "reason": "user cancel"
}
```

### 7.4.4 FILE_TRANSFER_COMMON_RSP

```json
{
  "result": 0,
  "message": "ok",
  "transfer_id": "tr_20260422_000001"
}
```

---

# 8. 数据面分块协议

## 8.1 FILE_CHUNK

用途：发送文件块。

### HeaderJson

```json
{
  "request_id": "uuid",
  "transfer_id": "tr_20260422_000001",
  "file_id": "file_uuid",
  "from_node_id": "nodeA",
  "to_node_id": "nodeB",
  "relay_chain": ["nodeA", "cloud", "nodeB"],
  "chunk_index": 0,
  "chunk_offset": 0,
  "chunk_size": 1048576,
  "file_size": 987654321,
  "is_last_chunk": false,
  "checksum_type": "sha256",
  "chunk_checksum": "hexstring"
}
```

### Payload

- 文件块二进制内容

## 8.2 FILE_CHUNK_ACK

用途：确认某个块已接收。

### HeaderJson

```json
{
  "request_id": "uuid",
  "transfer_id": "tr_20260422_000001",
  "chunk_index": 0,
  "chunk_offset": 0,
  "ack": true,
  "received_size": 1048576,
  "chunk_checksum_ok": true
}
```

## 8.3 FILE_STREAM_END

用途：发送方声明文件流结束。

### HeaderJson

```json
{
  "request_id": "uuid",
  "transfer_id": "tr_20260422_000001",
  "file_size": 987654321,
  "chunk_total": 943,
  "file_checksum": "abcdef123456",
  "checksum_type": "sha256"
}
```

## 8.4 FILE_STREAM_ERROR

用途：数据流异常。

### HeaderJson

```json
{
  "request_id": "uuid",
  "transfer_id": "tr_20260422_000001",
  "error_code": 5003,
  "error_message": "chunk checksum mismatch"
}
```

---

# 9. 断点续传协议

## 9.1 查询续传点

### 9.1.1 FILE_TRANSFER_RESUME_QUERY_REQ

```json
{
  "transfer_id": "tr_20260422_000001"
}
```

### 9.1.2 FILE_TRANSFER_RESUME_QUERY_RSP

```json
{
  "result": 0,
  "message": "ok",
  "transfer_id": "tr_20260422_000001",
  "resume_from_chunk": 36,
  "resume_from_offset": 37748736,
  "received_chunk_indexes": [0,1,2,3,4,5]
}
```

说明：

- 初版建议采用“连续成功块”模式，仅返回最后连续块位置
- 后续可支持稀疏块集合续传

---

# 10. 仓库协议

仓库是目录共享的注册信息，不要求文件常驻云服务器。

## 10.1 仓库注册

### 10.1.1 REPO_REGISTER_REQ

```json
{
  "repo_name": "公共资料仓库",
  "owner_node_id": "node-edge-a",
  "share_path": "D:/共享资料",
  "is_public": true,
  "description": "设计部公共文件",
  "access_scope": "all_online_nodes"
}
```

### 10.1.2 REPO_REGISTER_RSP

```json
{
  "result": 0,
  "message": "ok",
  "repo_id": 1001,
  "repo_status": "enabled"
}
```

## 10.2 仓库列表查询

### 10.2.1 REPO_LIST_REQ

```json
{
  "only_online": true,
  "keyword": ""
}
```

### 10.2.2 REPO_LIST_RSP

```json
{
  "result": 0,
  "message": "ok",
  "repos": [
    {
      "repo_id": 1001,
      "repo_name": "公共资料仓库",
      "owner_node_id": "node-edge-a",
      "owner_node_name": "设计部网关A",
      "repo_status": "enabled",
      "is_public": true,
      "description": "设计部公共文件"
    }
  ]
}
```

## 10.3 浏览仓库目录

### 10.3.1 REPO_BROWSE_REQ

```json
{
  "repo_id": 1001,
  "path": "/",
  "page": {
    "page_no": 1,
    "page_size": 500
  }
}
```

### 10.3.2 REPO_BROWSE_RSP

```json
{
  "result": 0,
  "message": "ok",
  "repo_id": 1001,
  "path": "/",
  "entries": [
    {
      "entry_name": "说明文档",
      "entry_path": "/说明文档",
      "entry_type": "dir",
      "size": 0,
      "modify_time": "2026-04-22T12:00:00",
      "can_read": true,
      "can_write": false,
      "hidden": false
    }
  ]
}
```

## 10.4 仓库下载

仓库下载本质仍转化为 `FILE_TRANSFER_CREATE_REQ`，只是多携带 `repo_id` 与仓库内逻辑路径。

---

# 11. 路由协议与可达性策略

## 11.1 路由路径

`route_path` 推荐使用数组或 `/` 分隔字符串，表示逻辑链路：

- `cloud/node-edge-a/node-sub-a1`
- `["cloud", "node-edge-a", "node-sub-a1"]`

## 11.2 服务端选路结果

当发起文件传输或目录浏览时，服务端应根据：

- 目标节点是否在线
- 目标节点所属父链是否在线
- 双方是否支持 direct
- 是否允许 relay
- 是否允许 server_cache

返回一个可执行路由方案。

## 11.3 路由原则

1. 优先 DIRECT
2. 其次 RELAY
3. 最后 SERVER_CACHE
4. 若父链断裂则目标视为不可达
5. 某中间节点未开启 relay 能力时，不可选择经过该节点中转

---

# 12. 错误码定义

| 错误码 | 含义 |
|---:|---|
| 0 | 成功 |
| 1001 | token 无效 |
| 1002 | session 无效 |
| 1003 | 节点未注册 |
| 1004 | 节点已禁用 |
| 1101 | 目标节点离线 |
| 1102 | 目标节点不可达 |
| 1103 | 路由不可用 |
| 1201 | 无目录浏览权限 |
| 1202 | 路径不存在 |
| 1203 | 路径类型错误 |
| 1204 | 创建目录失败 |
| 1205 | 删除失败 |
| 1206 | 重命名失败 |
| 1301 | 传输任务不存在 |
| 1302 | 传输任务状态非法 |
| 1303 | 文件已存在 |
| 1304 | 磁盘空间不足 |
| 1305 | 目标拒绝接收 |
| 1306 | 传输超时 |
| 1307 | 断点续传状态异常 |
| 1401 | 仓库不存在 |
| 1402 | 仓库不可用 |
| 1403 | 仓库无权限 |
| 1501 | 参数错误 |
| 1502 | 消息格式错误 |
| 1503 | 内部异常 |
| 1504 | 数据校验失败 |

错误响应通用格式：

```json
{
  "result": 1503,
  "message": "internal error"
}
```

---

# 13. 时序建议

## 13.1 节点上线时序

1. 节点建立 TCP 控制连接
2. 节点发送 `NODE_REGISTER_REQ`
3. 上级节点返回 `NODE_REGISTER_RSP`
4. 节点进入已登录状态
5. 周期发送 `NODE_HEARTBEAT_REQ`
6. 服务端向订阅者推送 `ONLINE_NODE_CHANGED_NOTIFY`

## 13.2 目录浏览时序

1. 用户选择目标节点
2. 客户端向云端发送 `BROWSE_ROOTS_REQ` 或 `BROWSE_LIST_REQ`
3. 云端判断路由并转发给目标节点或其父链
4. 目标节点返回目录列表
5. 云端原路回传给发起方

## 13.3 文件上传时序

1. 发起方发送 `FILE_TRANSFER_CREATE_REQ`
2. 云端选路并返回 `FILE_TRANSFER_CREATE_RSP`
3. 接收方确认 `FILE_TRANSFER_ACCEPT_REQ`
4. 状态切换为 `READY`
5. 发送方开始发送 `FILE_CHUNK`
6. 接收方返回 `FILE_CHUNK_ACK`
7. 发送方发送 `FILE_STREAM_END`
8. 服务端和接收方校验成功后通知 `FINISHED`

---

# 14. 初版实现约束

为了提高首版成功率，建议 Codex 按下面约束实现：

1. 先只实现 TCP 长连接
2. 控制面 JSON，数据面二进制帧
3. 初版不做真正 NAT 打洞
4. 直连仅用于逻辑可达且已知地址时
5. 多数跨层访问先通过父链/云端中转
6. 断点续传先实现“连续块续传”
7. 权限先做基础白名单或公共共享
8. 文件浏览先支持：盘符、目录列举、mkdir、rename、delete、stat
9. 文件传输先支持单文件，不先做整目录打包传输
10. 仓库先做“共享目录注册 + 浏览 + 下载”

---

# 15. 给 Codex 的落地要求

Codex 实现协议时必须满足：

1. 所有命令字做成常量或枚举
2. 所有消息体定义为明确的数据结构类
3. 控制面和数据面分模块
4. 每个请求必须有 request_id
5. 所有 response 必须带 result 和 message
6. 所有日志必须记录 request_id、node_id、transfer_id
7. 所有中转消息必须保留原始 from_node_id / to_node_id / route_path
8. 所有文件传输必须支持任务状态追踪
9. 所有数据库字段命名需与本协议一致
10. 不允许在代码里随意改字段名，必须与本文件对齐

