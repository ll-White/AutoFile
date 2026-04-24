<!-- FILEAUTO_PROGRESS_SINGLE_SOURCE_START -->

# FileAuto 阶段任务与进度统一记录

说明：
- 本文件是后续阶段任务与完成进度的唯一记录文件。
- 不再单独维护阶段进度文件；后续每次完成任务后，直接在本文件末尾继续追加记录。
- `phase_tasks.md` 可作为原始参考，但执行与交接时优先查看本文件。

## 阶段状态输出规范

每次开始阶段任务时先说明：

```text
当前阶段：Phase X - 阶段名称
本次任务：本轮准备完成的内容
```

完成后记录：

```text
本次完成：
- ...

未完成：
- ...

下一阶段建议：
- ...
```

同一阶段的细分迭代可以使用 `Phase 2.1`、`Phase 2.2`、`Phase 3.1` 等，但必须说明它属于哪个总阶段。

## 阶段任务清单

### Phase 1 - 基础工程与双项目骨架

目标：建立 `FileAutoServer` 与 `FileAutoClient` 两个独立程序的工程基础，完成公共模块与数据库初始化能力。

必做内容：
- 创建根 CMake 工程。
- 创建 `common` 公共模块。
- 创建 `FileAutoServer` 控制台程序。
- 创建 `FileAutoClient` 控制台程序。
- 服务端接入 MySQL。
- 使用固定参数连接本地 MySQL：host=`127.0.0.1`，port=`3306`，user=`root`，password=`123123`。
- 服务端启动时自动创建数据库 `FileAuto`。
- 自动读取并执行 `database.sql` 中建表脚本。
- 建立基础日志模块。
- 建立协议基础结构：`MessageHeader`、`MessageEnvelope`、`RequestId` 工具、JSON 序列化/反序列化工具。
- 建立基础 TCP 服务端与 TCP 客户端连接骨架。

验收标准：
- 双程序都可编译。
- 服务端启动无崩溃。
- 服务端成功连接 MySQL。
- `FileAuto` 数据库自动创建成功。
- 核心表自动创建成功。
- 客户端可启动并尝试连接服务端。

暂不做：完整业务逻辑、目录浏览、文件传输、仓库功能、UI。

### Phase 2 - 节点注册、心跳、在线状态维护

目标：实现客户端接入服务端后的最基础会话能力。

必做内容：
- 实现 `NODE_REGISTER_REQ / NODE_REGISTER_RSP`。
- 实现 `NODE_HEARTBEAT_REQ / NODE_HEARTBEAT_RSP`。
- 服务端生成 `session_id`。
- 服务端维护连接与节点映射。
- 服务端更新节点在线状态。
- 将节点基础信息写入数据库。
- 心跳写入心跳日志表。
- 实现基础在线节点列表查询：`NODE_LIST_REQ / NODE_LIST_RSP`。

验收标准：
- 客户端连接后自动注册成功。
- 服务端返回 session_id。
- 客户端能定时发送心跳。
- 服务端在线节点表能更新。
- 数据库里能看到节点和心跳记录。

暂不做：多级子节点汇总、文件浏览、文件传输。

### Phase 3 - 多级节点模型与父子节点汇总

目标：支持一级客户端上报二级/三级节点信息，云端形成完整逻辑节点树。

必做内容：
- 定义父节点、根网关、路由路径字段。
- 实现子节点摘要上报接口。
- 服务端维护节点树。
- 实现节点树查询接口。
- 节点离线时可正确传播状态。

验收标准：
- 一级客户端可汇总子节点信息。
- 服务端可查询完整树形节点关系。
- 节点离线状态可正确更新。

### Phase 4 - 远程目录浏览协议

目标：把“文件浏览”独立成控制命令交互，不和文件传输混淆。

必做内容：
- 实现盘符/根目录查询。
- 实现目录列表查询。
- 实现文件属性查询。
- 定义并实现 `BROWSE_ROOT_REQ / RSP`、`BROWSE_LIST_REQ / RSP`、`BROWSE_STAT_REQ / RSP`。
- 支持路由到目标节点处理并返回。
- 写入浏览日志表。

验收标准：
- 可列出目标节点目录。
- 可查看文件和目录基础属性。
- 多级节点路由场景下命令可达。

### Phase 5 - 仓库注册与仓库浏览

目标：允许节点把本地目录注册为仓库，并让其他节点查询仓库列表。

必做内容：
- 实现仓库注册。
- 实现仓库删除/禁用。
- 实现仓库列表查询。
- 实现仓库目录浏览。
- 定义命令：`REPO_REGISTER_REQ / RSP`、`REPO_LIST_REQ / RSP`、`REPO_BROWSE_REQ / RSP`。

验收标准：
- 节点可注册仓库。
- 服务端数据库可查询仓库信息。
- 其他节点可读取仓库列表并浏览目录。

### Phase 6 - 文件传输任务创建与协商

目标：先实现传输任务层，不直接一开始做复杂文件流。

必做内容：
- 实现创建传输任务。
- 实现任务接受/拒绝。
- 实现任务状态流转。
- 定义命令：`TRANSFER_CREATE_REQ / RSP`、`TRANSFER_ACCEPT_REQ / RSP`、`TRANSFER_STATUS_NOTIFY`。
- 服务端写入 `ft_transfer_task`。

验收标准：
- 能创建传输任务。
- 目标方可接受/拒绝。
- 服务端能维护任务状态。

### Phase 7 - 文件分块传输（基础版）

目标：实现最小可用的文件块传输能力。

必做内容：
- 文件分块读取。
- 二进制数据帧发送。
- 分块确认 ACK。
- 失败重试基础逻辑。
- 更新块状态表与任务进度。

验收标准：
- 小文件可稳定传输。
- 分块状态可记录。
- 失败可有限重试。

### Phase 8 - RELAY 中转模式

目标：实现经服务端或上级节点中转的传输路径。

必做内容：
- 定义 relay_path。
- 中间节点具备转发能力。
- 服务端可选择中转模式。
- 中转链路中任务状态可追踪。

验收标准：
- A 无法直连 B 时可通过中转完成传输。
- 状态日志完整。

### Phase 9 - SERVER_CACHE 暂存模式

目标：实现先上传云端，再由目标方下载的离线投递模式。

必做内容：
- 服务端缓存文件记录。
- 上传后标记 READY。
- 目标方下载。
- 超时过期清理。

验收标准：
- 文件可暂存并再次下载。
- 过期任务可清理。

### Phase 10 - 断点续传与稳定性增强

目标：补足工程可用性。

必做内容：
- 断点续传。
- 传输恢复。
- 心跳超时处理。
- 掉线重连。
- 更完整日志。
- 基础权限控制。

验收标准：
- 传输中断后可恢复。
- 节点异常掉线后系统状态正确。
- 基础权限生效。

## 开发顺序要求

- 严格按 Phase 1 到 Phase 10 顺序推进。
- 没有明确说“继续下一阶段”之前，不跨阶段写大量后续代码。
- 后续如需新增 Phase 11 或细化 Phase 10.x，直接追加到本文件的“阶段任务清单”或末尾进度记录中。

<!-- FILEAUTO_PROGRESS_APPEND_BELOW -->

---

## 2026-04-24 18:28 - Phase 1 完成记录

当前阶段：Phase 1 - 基础工程与双项目骨架

本次完成：
- 创建根 CMake 工程，包含 `common`、`FileAutoServer`、`FileAutoClient` 三个子工程。
- `common` 已提供基础日志、协议头/信封结构、请求 ID、JSON 序列化/反序列化工具。
- `FileAutoServer` 已提供控制台入口、MySQL 初始化器、基础 TCP 服务端和客户端连接封装。
- `FileAutoClient` 已提供控制台入口、基础 TCP 客户端和自动重连骨架。
- 服务端启动时固定连接 `127.0.0.1:3306`，账号 `root`，密码 `123123`，自动创建并使用数据库 `FileAuto`。
- 服务端会读取根目录或程序目录下的 `database.sql`，跳过脚本内示例库名并执行建表语句。
- 为兼容本机 MySQL 5.7，初始化器运行时将 `utf8mb4_0900_ai_ci` 替换为 `utf8mb4_unicode_ci`，不修改原始 SQL 文件。

验证结果：
- `cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="D:/Qt/Qt5.12.0/5.12.0/mingw73_64"` 配置通过。
- `cmake --build build -- -j4` 编译通过，生成 `FileAutoServer.exe` 与 `FileAutoClient.exe`。
- 加入 `D:\mysql-5.7.19-winx64\lib` 到 PATH 后，服务端可成功加载 QMYSQL、创建/连接 `FileAuto`、初始化 24 条 SQL 语句并监听 29300。
- 客户端可连接服务端，服务端可记录连接和断开。

未完成：
- Phase 2 的 `NODE_REGISTER_REQ / NODE_REGISTER_RSP`、心跳、在线节点列表和数据库写入尚未实现。

下一阶段建议：
- 进入 Phase 2 - 节点注册、心跳、在线状态维护。

## 2026-04-24 18:38 - Phase 2 完成记录

当前阶段：Phase 2 - 节点注册、心跳、在线状态维护

本次完成：
- 服务端新增 `FaNodeRegistryService`，负责节点注册、会话生成、心跳写入、在线节点列表查询和断开离线处理。
- 实现 `NODE_REGISTER_REQ / NODE_REGISTER_RSP`。
- 实现 `NODE_HEARTBEAT_REQ / NODE_HEARTBEAT_RSP`。
- 实现 `ONLINE_NODE_LIST_REQ / ONLINE_NODE_LIST_RSP`，同时预留兼容 `NODE_LIST_REQ / NODE_LIST_RSP`。
- 服务端维护 `node_id -> connection` 与 `session_id -> connection` 映射。
- 注册成功后写入/更新 `ft_node`，创建 `ft_node_session` 活跃会话。
- 心跳写入 `ft_node_heartbeat_log`，同时更新 `ft_node.last_heartbeat_at`、`last_online_at` 和在线状态。
- 连接断开时关闭会话，并在无其他活跃会话时把节点标记为 `offline`。
- 客户端连接成功后自动注册，注册成功后立即心跳、拉取在线节点列表，并按服务端返回间隔定时心跳。

验证结果：
- `cmake --build build -- -j4` 编译通过。
- 端到端验证通过：服务端启动并监听 29300，客户端自动注册成功，收到 `session_id`。
- 客户端收到 `NODE_HEARTBEAT_RSP`，并持续每 3 秒发送心跳。
- 客户端收到 `ONLINE_NODE_LIST_RSP`，在线节点数返回 2（cloud + edge 客户端）。
- 数据库验证：`ft_node` 包含 cloud 和 edge 节点；`ft_node_heartbeat_log` 写入心跳记录；客户端断开后 edge 节点状态更新为 `offline`。

未完成：
- 多级子节点汇总、节点树查询和离线状态传播尚未实现，属于 Phase 3。
- 当前客户端负载信息先填 0，真实 CPU/内存/磁盘采集后续可补。

下一阶段建议：
- 进入 Phase 3 - 多级节点模型与父子节点汇总。

## 2026-04-24 18:44 - Phase 3 完成记录

当前阶段：Phase 3 - 多级节点模型与父子节点汇总

本次完成：
- 服务端心跳处理支持 `children` 子节点摘要数组。
- 子节点摘要会写入/更新 `ft_node`，维护 `parent_node_id`、`root_gateway_id`、`route_path` 和能力 JSON。
- 新增 `NODE_TREE_REQ / NODE_TREE_RSP`，可查询当前云端维护的节点树基础数据。
- 在线节点列表会包含子节点，仍严格只返回 `node_status='online'` 的节点。
- 父节点断开时，服务端关闭会话并把同 root gateway 下的子节点一并标记为 `offline`。
- 客户端新增 `--demo-children` 验证参数，用于模拟一级客户端汇总两个本地子节点；默认不启用，不污染普通运行。

验证结果：
- `cmake --build build -- -j4` 编译通过。
- 使用 `FileAutoClient 127.0.0.1 29300 --demo-children` 验证通过。
- 运行中数据库 `ft_node` 形成 `cloud -> edge -> sub` 路由结构，包含 1 个 edge 和 2 个 sub 节点。
- 客户端收到 `ONLINE_NODE_LIST_RSP`，在线节点数返回 4（cloud + edge + 2 个 sub）。
- 客户端收到 `NODE_TREE_RSP`，节点树数据总数返回 4。
- 客户端断开后，edge 和两个 sub 节点均更新为 `offline`，cloud 保持 `online`。

未完成：
- 真实子客户端程序和一级客户端本地监听还未实现；当前 Phase 3 以心跳摘要和演示参数完成云端节点树能力验证。
- 节点树响应目前返回扁平节点数组，前端或后续服务可按 `parent_node_id`/`route_path` 组装树。

下一阶段建议：
- 进入 Phase 4 - 远程目录浏览协议。

## 2026-04-24 18:50 - Phase 4 完成记录

当前阶段：Phase 4 - 远程目录浏览协议

本次完成：
- 协议常量新增 `BROWSE_ROOTS_REQ / BROWSE_ROOTS_RSP`、`BROWSE_LIST_REQ / BROWSE_LIST_RSP`、`BROWSE_STAT_REQ / BROWSE_STAT_RSP`。
- 服务端 TCP 层新增浏览请求转发与响应匹配逻辑，按 `target_node_id` 路由到已连接目标节点。
- 服务端保存待处理浏览请求，并在目标节点返回响应后转回发起节点。
- 服务端把浏览结果写入 `ft_browse_log`。
- 客户端实现本机浏览处理：
  - 根目录/盘符列表
  - 目录内容列表
  - 文件或目录属性查询
- 客户端注册成功后会自动发起一次针对自身的 `BROWSE_ROOTS_REQ`，用于验证控制面浏览闭环。

验证结果：
- `cmake --build build -- -j4` 编译通过。
- 端到端验证通过：客户端注册、心跳、在线列表、节点树均正常。
- 客户端发出 `BROWSE_ROOTS_REQ`，服务端转发给目标客户端，目标客户端返回 `BROWSE_ROOTS_RSP`。
- 客户端收到浏览响应，`result=0`，本机返回 3 个根目录/盘符。
- 数据库 `ft_browse_log` 成功写入本次浏览记录，`browse_cmd=BROWSE_ROOTS_REQ`，`result_code=0`。

未完成：
- 浏览请求目前只路由到已直接连接云端的节点；对子节点的多跳命令转发属于后续中转阶段。
- 目录分页参数暂未裁剪结果集，当前先返回目标目录完整列表。
- 远程 mkdir/delete/rename 暂未实现；按 `phase_tasks.md` 当前阶段只要求 roots/list/stat。

下一阶段建议：
- 进入 Phase 5 - 仓库注册与仓库浏览。

## 2026-04-24 18:59 - Phase 5 完成记录

当前阶段：Phase 5 - 仓库注册与仓库浏览

本次完成：
- 协议常量新增：
  - `REPO_REGISTER_REQ / REPO_REGISTER_RSP`
  - `REPO_DISABLE_REQ / REPO_DISABLE_RSP`
  - `REPO_LIST_REQ / REPO_LIST_RSP`
  - `REPO_BROWSE_REQ / REPO_BROWSE_RSP`
- 服务端新增 `FaRepoService`，独立负责仓库注册、禁用、列表查询、仓库查找和仓库访问日志。
- `REPO_REGISTER_REQ` 会写入 `ft_repo`，保存 repo_id、owner_node_id、share_path、访问范围等信息。
- `REPO_LIST_REQ` 会查询在线 owner 节点的启用仓库，并返回 owner 节点显示名。
- `REPO_BROWSE_REQ` 会先查询仓库元数据，再复用 Phase 4 的目录浏览能力，把仓库逻辑路径映射到 owner 节点真实 share_path，转发 `BROWSE_LIST_REQ`，最后包装成 `REPO_BROWSE_RSP` 返回发起方。
- `REPO_DISABLE_REQ` 将仓库状态更新为 `disabled`，作为当前阶段的删除/禁用能力。
- 仓库注册、浏览、禁用都会写入 `ft_repo_access_log`。
- 客户端注册成功后会自动注册一个演示仓库，路径为当前工作目录；随后查询仓库列表、浏览仓库根目录，浏览成功后发送禁用仓库请求。

验证结果：
- `cmake --build build -- -j4` 编译通过。
- 端到端验证通过：客户端注册、心跳、在线节点列表、节点树、普通目录浏览仍正常。
- 仓库验证通过：
  - 客户端收到 `REPO_REGISTER_RSP`，获得 repo_id。
  - 客户端收到 `REPO_LIST_RSP`，仓库列表数量为 1。
  - 客户端收到 owner 节点转发来的 `BROWSE_LIST_REQ`，随后收到 `REPO_BROWSE_RSP`，`result=0`，返回 10 个目录项。
  - 客户端收到 `REPO_DISABLE_RSP`，`result=0`。
- 数据库验证：
  - `ft_repo` 存在演示仓库记录，最终状态为 `disabled`。
  - `ft_repo_access_log` 写入 `REGISTER`、`BROWSE`、`DISABLE` 三条记录，结果码均为 0。

未完成：
- 仓库下载尚未实现；根据协议说明，仓库下载应在后续转化为文件传输任务。
- 仓库浏览当前只支持 owner 节点在线且直连云端的场景，多跳 owner 转发留到后续中转阶段。

下一阶段建议：
- 进入 Phase 6 - 文件传输任务创建与协商。

## 2026-04-24 19:04 - Phase 6 完成记录

当前阶段：Phase 6 - 文件传输任务创建与协商

本次完成：
- 协议常量新增：
  - `TRANSFER_CREATE_REQ / TRANSFER_CREATE_RSP`
  - `TRANSFER_ACCEPT_REQ / TRANSFER_ACCEPT_RSP`
  - `TRANSFER_STATUS_NOTIFY`
- 服务端新增 `FaTransferTaskService`，独立负责传输任务创建、目标接受响应处理、任务状态更新和状态通知生成。
- `TRANSFER_CREATE_REQ` 会创建 relay 模式任务，写入 `ft_transfer_task`，初始状态为 `PENDING_ACCEPT`。
- 服务端创建任务后会向目标节点转发 `TRANSFER_ACCEPT_REQ`。
- 客户端收到 `TRANSFER_ACCEPT_REQ` 后自动返回 `TRANSFER_ACCEPT_RSP`，当前演示流程默认接受。
- 服务端收到接受响应后更新任务状态为 `READY`，并向发起节点发送 `TRANSFER_STATUS_NOTIFY`。
- 客户端在仓库验证结束后自动创建一个自发自收演示任务，用于验证任务协商闭环。

验证结果：
- `cmake --build build -- -j4` 编译通过。
- 端到端验证通过：
  - 客户端发送 `TRANSFER_CREATE_REQ`。
  - 服务端写入 `ft_transfer_task`。
  - 客户端收到 `TRANSFER_ACCEPT_REQ` 并返回 `TRANSFER_ACCEPT_RSP`。
  - 客户端收到 `TRANSFER_CREATE_RSP`，任务状态为 `PENDING_ACCEPT`。
  - 客户端收到 `TRANSFER_STATUS_NOTIFY`，任务状态为 `READY`。
- 数据库验证：`ft_transfer_task` 中存在 `phase6-demo.txt` 演示任务，`transfer_mode=RELAY`，`direction=UPLOAD`，最终 `task_status=READY`。

未完成：
- Phase 7 的真实文件分块读取、发送、ACK 和块状态落库尚未实现。
- 当前任务协商只验证自发自收和目标在线场景；跨节点失败重试和更完整路由策略留到后续阶段。

下一阶段建议：
- 进入 Phase 7 - 文件分块传输（基础版）。

## 2026-04-24 19:16 - Phase 7 完成记录

当前阶段：Phase 7 - 文件分块传输（基础版）

本次完成：
- 协议常量新增：
  - `FILE_CHUNK`
  - `FILE_CHUNK_ACK`
  - `FILE_STREAM_END`（预留）
- 客户端在 Phase 6 任务进入 `READY` 后自动执行基础分块发送。
- 客户端创建 4KB 演示文件 `phase7-demo.txt`，按 1024 字节读取为 4 个 chunk；每次只读取一个块，不整文件读入内存。
- chunk 通过现有 JSON 信封携带 base64 payload 发送，服务端按 relay 模式转发到目标节点。
- 目标节点收到 `FILE_CHUNK` 后按 offset 写入 `phase7-demo.received.txt`，然后返回 `FILE_CHUNK_ACK`。
- 服务端在 `ft_transfer_chunk` 中记录块状态：
  - 收到 chunk 时写入/更新为 `SENT`
  - 收到 ACK 时更新为 `ACKED`
- 服务端更新 `ft_transfer_task.sent_bytes`、`acked_bytes`、`progress_bytes`；最后一个 chunk ACK 后任务状态更新为 `FINISHED`。

验证结果：
- `cmake --build build -- -j4` 编译通过。
- 端到端验证通过：
  - 客户端完成任务创建和接受后发送 4 个 `FILE_CHUNK`。
  - 服务端收到并 relay 4 个 chunk。
  - 目标端写入 4 个 chunk，并返回 4 个 `FILE_CHUNK_ACK`。
  - 客户端收到 4 个 ACK，日志显示 `acked=4/4`。
- 数据库验证：
  - `ft_transfer_task` 中 `phase7-demo.txt` 任务最终为 `FINISHED`。
  - `sent_bytes=4096`，`acked_bytes=4096`，`progress_bytes=4096`。
  - `ft_transfer_chunk` 中 chunk 0-3 均为 `ACKED`。
- 文件验证：
  - `phase7-demo.txt` 与 `phase7-demo.received.txt` 均为 4096 字节。
  - 两个文件 SHA256 一致。

未完成：
- 当前基础版 chunk payload 走 JSON/base64，尚未切换为真正二进制数据帧。
- 失败重试只具备状态表基础，还未实现超时重发调度。

下一阶段建议：
- 进入 Phase 8 - RELAY 中转模式。

## 2026-04-24 19:19 - Phase 8 完成记录

当前阶段：Phase 8 - RELAY 中转模式

本次完成：
- 客户端启动参数新增：
  - `--node-id=<node_id>`：允许同机启动多个逻辑节点。
  - `--target-node=<node_id>`：指定演示传输目标节点。
  - `--no-demo-transfer`：目标节点可只接收，不主动发起演示传输。
- Phase 7 的文件分块传输从自发自收扩展为双客户端跨节点 relay。
- 服务端按 `source -> cloud -> target` relay 路径转发：
  - `TRANSFER_ACCEPT_REQ`
  - `FILE_CHUNK`
  - `FILE_CHUNK_ACK`
- `ft_transfer_task.relay_path_json` 记录实际 relay 路径。
- 分块确认继续落入 `ft_transfer_chunk`，任务进度继续写入 `ft_transfer_task`。

验证结果：
- `cmake --build build -- -j4` 编译通过。
- 启动 3 个进程验证：
  - 服务端 `FileAutoServer`
  - 目标客户端 `FileAutoClient 127.0.0.1 29300 --node-id=edge-target --no-demo-transfer`
  - 源客户端 `FileAutoClient 127.0.0.1 29300 --node-id=edge-source --target-node=edge-target --demo-children`
- 端到端 relay 验证通过：
  - `edge-source` 创建任务，目标为 `edge-target`。
  - 服务端向 `edge-target` 转发 `TRANSFER_ACCEPT_REQ`。
  - `edge-source` 发送 4 个 `FILE_CHUNK`，服务端转发给 `edge-target`。
  - `edge-target` 写入文件并发送 4 个 `FILE_CHUNK_ACK`，服务端转回 `edge-source`。
- 数据库验证：
  - `ft_transfer_task.source_node_id=edge-source`
  - `target_node_id=edge-target`
  - `transfer_mode=RELAY`
  - `task_status=FINISHED`
  - `relay_path_json=["edge-source", "cloud", "edge-target"]`
  - `sent_bytes=4096`，`acked_bytes=4096`，`progress_bytes=4096`
  - `ft_transfer_chunk` 4 个块均为 `ACKED`
- 文件验证：
  - `phase8-demo.edge-source.txt` 与 `phase8-demo.edge-target.received.txt` 均为 4096 字节。
  - 两个文件 SHA256 一致。

未完成：
- 多级父链 `A -> Parent -> Cloud -> Parent -> B` 还未实现；当前 Phase 8 已完成 cloud relay 双边在线场景。
- 中转流量统计目前通过任务字节进度体现，未单独拆 relay 统计表。

下一阶段建议：
- 进入 Phase 9 - SERVER_CACHE 暂存模式。

## 2026-04-24 23:15 - Phase 9 完成记录

当前阶段：Phase 9 - SERVER_CACHE 暂存模式

本次完成：
- 协议常量新增：
  - `SERVER_CACHE_UPLOAD_CHUNK / SERVER_CACHE_UPLOAD_ACK`
  - `SERVER_CACHE_DOWNLOAD_REQ / SERVER_CACHE_DOWNLOAD_CHUNK / SERVER_CACHE_DOWNLOAD_ACK`
- `TRANSFER_CREATE_REQ` 支持 `transfer_mode=SERVER_CACHE`，服务端创建任务时写入 `ft_transfer_task.transfer_mode=SERVER_CACHE`，并同步创建 `ft_server_cache_file` 暂存记录。
- 服务端暂存文件落盘到工作目录 `server_cache/`，上传分块按 `chunk_offset` 写入暂存文件，最后一块上传完成后把暂存记录标记为 `READY`。
- 服务端支持目标节点发起 `SERVER_CACHE_DOWNLOAD_REQ`，从暂存文件按分块读取并下发 `SERVER_CACHE_DOWNLOAD_CHUNK`。
- 客户端新增启动参数 `--cache-demo`，用于自动创建 SERVER_CACHE 演示任务、上传 4KB 演示文件、收到 READY 后再从云端暂存下载到 `.received.txt`。
- 客户端收到下载分块后按 offset 写入目标文件，并返回 `SERVER_CACHE_DOWNLOAD_ACK`。
- 服务端收到下载 ACK 后更新 `ft_transfer_chunk` 为 `ACKED`，并更新 `ft_transfer_task.sent_bytes / acked_bytes / progress_bytes`；最后一块 ACK 后任务状态为 `FINISHED`。
- 服务端传输服务启动时会扫描过期 `ft_server_cache_file` 记录，删除本地暂存文件，并将暂存记录/未完成任务标记为 `EXPIRED`，作为当前阶段的基础过期清理能力。

验证结果：
- `cmake --build build -- -j4` 编译通过。
- 启动服务端和客户端 `FileAutoClient 127.0.0.1 29300 --node-id=edge-cache --cache-demo` 完成端到端验证。
- 客户端完成：
  - 创建 `SERVER_CACHE` 任务。
  - 上传 4 个 `SERVER_CACHE_UPLOAD_CHUNK`。
  - 收到 4 个 `SERVER_CACHE_UPLOAD_ACK`，最后一个返回 `cache_status=READY`。
  - 发起 `SERVER_CACHE_DOWNLOAD_REQ`。
  - 收到并写入 4 个 `SERVER_CACHE_DOWNLOAD_CHUNK`。
  - 返回 4 个 `SERVER_CACHE_DOWNLOAD_ACK`。
- 数据库验证：
  - `ft_transfer_task.transfer_mode=SERVER_CACHE`
  - `task_status=FINISHED`
  - `sent_bytes=4096`
  - `acked_bytes=4096`
  - `progress_bytes=4096`
  - `ft_server_cache_file.cache_status=READY`
  - `ft_transfer_chunk` 中 chunk 0-3 均为 `ACKED`
- 文件验证：
  - `phase9-cache.edge-cache.txt` 与 `phase9-cache.edge-cache.received.txt` 均为 4096 字节。
  - 两个文件 SHA256 一致。

未完成：
- 当前过期清理为服务启动时扫描清理，尚未加入运行中的周期定时清理器。
- 暂存下载当前使用 JSON/base64 分块，尚未切换为真实二进制数据帧。
- 当前演示为同一客户端自上传再下载，跨客户端离线投递策略、权限校验和长时间缓存配额留到后续阶段增强。

下一阶段建议：
- 进入 Phase 10 - 断点续传与稳定性增强。

## 2026-04-24 23:30 - Phase 10 完成记录

当前阶段：Phase 10 - 断点续传与稳定性增强

本次完成：
- 协议常量新增：
  - `FILE_TRANSFER_RESUME_QUERY_REQ`
  - `FILE_TRANSFER_RESUME_QUERY_RSP`
- 服务端 `FaTransferTaskService` 新增连续块断点查询能力：
  - 查询 `ft_transfer_chunk` 中已 `ACKED` 的块。
  - 按连续成功块计算 `resume_from_chunk` 和 `resume_from_offset`。
  - 返回 `received_chunk_indexes`，为后续稀疏块续传保留基础。
- 客户端新增启动参数 `--resume-demo`：
  - 任务 READY 后先只发送前 2 个 chunk。
  - 收到 2 个 ACK 后发起 `FILE_TRANSFER_RESUME_QUERY_REQ`。
  - 根据服务端返回续传点从 chunk 2 继续发送剩余块。
- 服务端新增心跳超时扫描：
  - `FaTcpServer` 启动后每 5 秒扫描一次。
  - `ft_node_session.last_active_at` 超过 10 秒未更新的 active session 会被关闭。
  - 对应节点及其子节点会标记为 `offline`。
- 服务端新增基础命令日志：
  - 收到命令后写入 `ft_command_log`。
  - 未绑定连接发送业务命令时追加写入拒绝结果。
- 服务端新增基础会话权限控制：
  - 除 `NODE_REGISTER_REQ` 外，连接必须已绑定节点。
  - 消息 `from_node_id` 必须等于连接绑定节点，否则返回 `result=1002`。

验证结果：
- `cmake --build build -- -j4` 编译通过。
- 断点续传演示通过：
  - 启动 `FileAutoClient 127.0.0.1 29300 --node-id=edge-resume --resume-demo`。
  - 客户端先发送 chunk 0 和 chunk 1。
  - 服务端返回续传点 `resume_from_chunk=2`、`resume_from_offset=2048`。
  - 客户端从 chunk 2 继续发送 chunk 2 和 chunk 3。
  - `ft_transfer_task.task_status=FINISHED`。
  - `sent_bytes=4096`、`acked_bytes=4096`、`progress_bytes=4096`。
  - `ft_transfer_chunk` 中 chunk 0-3 均为 `ACKED`。
  - `phase10-resume.edge-resume.txt` 与 `phase10-resume.edge-resume.received.txt` SHA256 一致。
- 心跳超时验证通过：
  - 手动插入过期 active session `sess_timeout`。
  - 服务端扫描后将 `ft_node_session.session_status` 更新为 `closed`，`close_reason=heartbeat timeout`。
  - 对应 `ft_node.node_status` 更新为 `offline`。
- 基础权限验证通过：
  - 未注册 TCP 连接发送 `ONLINE_NODE_LIST_REQ`。
  - 服务端返回 `result=1002`、`message=message node is not bound to connection`。
  - `ft_command_log` 写入 received 记录和 1002 拒绝记录。

未完成：
- 当前断点续传是“连续块续传”，尚未实现稀疏块补传、重试调度器和跨进程自动恢复未完成任务。
- 心跳超时扫描已实现，但还未做 suspect_offline 过渡状态和可配置超时参数。
- 命令日志当前记录请求和结果摘要，尚未统一补齐所有响应 JSON、耗时 cost_ms。
- 权限控制当前为节点会话绑定级别，仓库 ACL、任务级授权、临时 token 仍待后续增强。

下一阶段建议：
- `phase_tasks.md` 当前阶段列表已推进到 Phase 10；后续可以继续在 Phase 10 基础上做生产化增强，优先补重试调度、稀疏块续传、二进制帧和更细权限。
