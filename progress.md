# FileAuto 当前进度

## 当前阶段

Phase 11 - 权限、安全与生产化增强。

## 当前阶段已完成工作

- 已完成 Phase 1-9 主路径回归补齐与端到端验收：节点注册/心跳、节点树、目录浏览、仓库注册/列表/浏览/禁用、RELAY 传输、SERVER_CACHE 跨客户端下载。
- 数据库初始化已改为只按当前 `database.sql` 建表；已移除旧表兼容迁移、旧字段补列、旧字段回填和旧索引兼容逻辑。
- 本地 `FileAuto` 数据库已按当前脚本重建；后续端到端验收会按需留下 `ft_*` 审计记录。
- 调试产物规则已调整：`.err/.out`、demo 文件和临时缓存文件统一放在 `build` 下，调试结束后清理；当前无遗留调试文件。
- 服务端新增 `--cache-cleanup-sec`，支持配置 SERVER_CACHE 运行期过期清理周期。
- 已验证 SERVER_CACHE 过期清理：过期缓存记录会被标记为 `EXPIRED`，对应临时文件会删除。
- 已补齐 RELAY 与 SERVER_CACHE 的 checksum 失败闭环：接收端发送 `chunk_checksum_ok=false`，服务端立即将分块和任务标记为 `FAILED`。
- SERVER_CACHE 上传 checksum 失败时，服务端会返回明确错误 ACK，并将缓存记录标记为 `FAILED`。
- 服务端已增加任务终态闸门：任务进入 `FAILED/CANCELED/EXPIRED/FINISHED` 后，拒绝继续接收后续 RELAY 分块、SERVER_CACHE 上传分块和 SERVER_CACHE 下载 ACK。
- 客户端曾新增 `--checksum-fail-demo` 验收开关用于制造首块 checksum 错误；本轮已迁移为验收脚本专用环境变量注入，不再作为普通 CLI/UI 业务入口暴露。
- 当前构建验证通过：`cmake --build build` 可成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`。
- 当前负向验收通过：
  - RELAY checksum 失败：任务 `FAILED`，错误为 `chunk 0 checksum mismatch`。
  - SERVER_CACHE 上传 checksum 失败：任务 `FAILED`，缓存记录 `FAILED`，后续排队分块不会推进为 `FINISHED`。
- 已补齐目标路径拒绝的端到端负向验收能力：客户端支持通过 `--auto-transfer`、`--transfer-source`、`--transfer-target-path`、`--transfer-mode`、`--transfer-chunk-size` 从 CLI 发起指定传输任务；参数读取同时兼容 `--key=value` 和 `--key value`。
- 已验证目标路径拒绝闭环：目标端拒绝允许根目录之外的目标路径后，服务端任务落库为 `FAILED`，`error_message=target path is not allowed`，源端收到 `TRANSFER_STATUS_NOTIFY` 失败通知，目标路径未生成目标文件或 `.part` 残留文件。
- 本轮验收产物已限制在 `build` 下并在验收后清理；本地数据库保留本轮 `phase10-target-reject` 验收记录用于审计查询。
- 客户端补充仓库自动化验收入口：`--auto-repo-register`、`--auto-repo-list`、`--auto-repo-browse`、`--repo-scope-type`、`--repo-scope-value`、`--repo-list-keyword` 和 `--no-repo-demo-flow`，可从 CLI 创建受限仓库并由指定节点发起列表/浏览负向验收。
- 服务端补齐仓库浏览拒绝审计：仓库不存在、仓库不可用、无权限访问和仓库路径非法时，均会向 `ft_repo_access_log` 写入失败记录。
- 已验证仓库越权访问列表/浏览负向闭环：创建 `OWNER` 范围受限仓库后，无权节点按仓库名过滤列表返回 `0` 条；无权节点直接浏览该仓库返回 `1403 repo access denied`，且 `ft_repo_access_log` 留下对应拒绝审计记录。
- 本轮仓库越权验收产物已限制在 `build` 下并在验收后清理；本地数据库保留本轮 `phase10-owner-only-*` 仓库与访问审计记录用于追溯。
- 新增 `scripts/verify_phase10_ack_retry.ps1`，将 ACK 超时重试与超过最大重试次数失败收敛沉淀为可重复验收脚本；脚本使用运行 ID 隔离节点名、文件名、日志目录和数据库查询结果，运行产物统一写入 `build/phase10_ack_retry_*`。
- 已通过脚本验证 ACK 重试闭环：`--retry-demo` 场景首块 ACK 丢失后，服务端发送重试通知，源端补发分块，任务最终 `FINISHED`，首块 `retry_count=1` 且状态 `ACKED`。
- 已通过脚本验证 ACK 超限失败收敛：`--retry-fail-demo` 场景首块 ACK 持续丢失后，任务最终 `FAILED`，错误为 `chunk 0 retry exceeded max count 2`，首块 `retry_count=2` 且状态 `FAILED`。
- 客户端新增 `--reconnect-resume-demo` 验收开关：源端发送前两块并收到 ACK 后主动断开 TCP 连接，重连重新注册后基于服务端已落库分块状态发送 `FILE_TRANSFER_RESUME_QUERY_REQ`，再按缺块列表续传。
- 新增 `scripts/verify_phase10_reconnect_resume.ps1`，将断连重连后的任务恢复沉淀为可重复验收脚本；脚本使用运行 ID 隔离节点名、文件名、日志目录和数据库查询结果，运行产物统一写入 `build/phase10_reconnect_resume_*`。
- 已通过脚本验证断连重连恢复闭环：源节点产生 2 条会话记录（1 条断开、1 条在线），任务最终 `FINISHED`，8/8 分块为 `ACKED`，源文件与目标文件 SHA256 一致。
- 新增 `scripts/verify_phase10_checksum_fail.ps1`，将 RELAY 与 SERVER_CACHE 上传 checksum 失败闭环沉淀为可重复验收脚本；脚本使用运行 ID 隔离节点名、文件名、日志目录和数据库查询结果，运行产物统一写入 `build/phase10_checksum_fail_*`。
- 已通过脚本验证 checksum 失败收敛：RELAY 场景任务最终 `FAILED`，错误为 `chunk 0 checksum mismatch`；SERVER_CACHE 上传场景任务最终 `FAILED`，错误为 `server cache upload chunk 0 checksum mismatch`，缓存记录状态为 `FAILED`。
- 新增 `scripts/verify_phase10_target_reject.ps1`，将目标路径拒绝闭环沉淀为可重复验收脚本；脚本使用运行 ID 隔离节点名、文件名、允许根目录和数据库查询结果，运行产物统一写入 `build/phase10_target_reject_*`。
- 已通过脚本验证目标路径拒绝收敛：目标端仅允许 `FILEAUTO_BROWSE_ROOTS` 下路径，源端请求写入允许根目录外的目标路径时，任务最终 `FAILED`，错误为 `target path is not allowed`，目标文件和 `.part` 文件均未生成。
- 新增 `scripts/verify_phase10_repo_access.ps1`，将 OWNER 仓库越权列表/浏览闭环沉淀为可重复验收脚本；脚本使用运行 ID 隔离节点名、仓库名、仓库目录、日志目录和数据库查询结果，运行产物统一写入 `build/phase10_repo_access_*`。
- 已通过脚本验证仓库越权访问收敛：无权节点按受限仓库名过滤列表返回 `0` 条，直接浏览 OWNER 仓库返回 `1403 repo access denied`，且 `ft_repo_access_log` 写入 `BROWSE` 拒绝审计记录。
- 仓库下载入口已接入现有 `TRANSFER_CREATE_REQ`：请求体携带 `repo_id`/`repo_path` 时，服务端先校验仓库存在、启用、访问权限、路径边界和 owner 在线状态，再把任务转换为 owner 源节点到请求节点的 `DOWNLOAD` 传输任务。
- 服务端已补齐仓库下载拒绝审计：仓库不存在、不可用、无权限、路径非法或 owner 离线时，返回对应错误并向 `ft_repo_access_log` 写入 `DOWNLOAD` 失败记录。
- 客户端新增 `--auto-repo-download`、`--repo-download-path`、`--repo-download-target` 自动化入口，可从 CLI 发起仓库下载任务创建；`scripts/verify_phase10_repo_access.ps1` 已扩展覆盖 OWNER 仓库无权限下载拒绝。
- 已通过脚本验证仓库下载越权收敛：无权节点下载 OWNER 仓库文件返回 `1403 repo access denied`，且 `ft_repo_access_log` 写入 `DOWNLOAD` 拒绝审计记录。
- 客户端补齐仓库下载正向 RELAY 源端 runtime 初始化：仓库 owner 收到 `TRANSFER_STATUS_NOTIFY READY` 后，即使自身不是任务创建者，也会根据通知中的源路径、目标路径、文件大小和分块大小建立 `TransferRuntime` 并开始发送分块。
- 新增 `scripts/verify_phase10_repo_download.ps1`，将“有权限节点从仓库下载文件并落盘 hash 一致”的正向场景沉淀为可重复验收脚本；脚本使用运行 ID 隔离节点名、仓库名、仓库目录、日志目录和数据库查询结果，运行产物统一写入 `build/phase10_repo_download_*`。
- 已通过脚本验证仓库下载正向闭环：`ALL` 范围仓库文件经 RELAY 从 owner 节点传输到下载节点，任务最终 `FINISHED`，8/8 分块为 `ACKED`，`ft_repo_access_log` 写入 `DOWNLOAD ok`，源文件与目标落盘文件 SHA256 一致且无 `.part` 残留。
- 根 CMake 入口已补回 `fileauto_deploy_qt` 构建辅助函数，并改为通过 `FILEAUTO_QT_ROOT` 缓存变量定位 Qt 运行时和插件，不再在根工程中写死本机 Qt 路径默认值。
- `--checksum-fail-demo` 已从客户端普通参数和 UI 演示选项中移除；checksum 失败负向验收改由 `scripts/verify_phase10_checksum_fail.ps1` 为源客户端进程设置 `FILEAUTO_TEST_CHECKSUM_FAIL=1` 注入，普通运行路径不再暴露该测试开关。
- 已重新验证 checksum 失败脚本：RELAY 场景任务最终 `FAILED`，错误为 `chunk 0 checksum mismatch`；SERVER_CACHE 上传场景任务最终 `FAILED`，错误为 `server cache upload chunk 0 checksum mismatch`，缓存记录状态为 `FAILED`。
- 新增 `scripts/verify_phase10_all.ps1`，作为 Phase 10 收口聚合验收入口；脚本可先执行 `cmake --build build`，再顺序调用 ACK 重试、断连重连恢复、checksum 失败、目标路径拒绝、仓库越权访问和仓库下载正向 6 个验收脚本，并统一透传数据库连接、服务端地址、端口基准和超时时间。
- 已通过聚合脚本完成 Phase 10 收口复核：`ack-retry` 最终 `FINISHED` 且首块 `retry_count=1`，`ack-retry-fail` 最终 `FAILED`；断连重连恢复最终 `FINISHED` 且 8/8 分块 `ACKED`；checksum 失败、目标路径拒绝、仓库越权访问均按预期失败收敛；仓库下载正向任务最终 `FINISHED`，8/8 分块 `ACKED`，审计记录为 `DOWNLOAD ok`。
- 本轮再次执行 Phase 10 收口聚合验收并通过：`cmake --build build` 成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`；ACK 重试、断连重连恢复、checksum 失败、目标路径拒绝、仓库越权访问和仓库下载正向 6 个场景全部通过，完整耗时约 78.6 秒。
- 已进入 Phase 11 访问票据最小闭环：服务端节点注册 token 可通过 `--auth-token` 或 `FILEAUTO_AUTH_TOKEN` 外置配置，客户端注册 token 可通过 `--auth-token` 或 `FILEAUTO_AUTH_TOKEN` 配置；未配置时保留当前默认 token 以兼容既有验收脚本。
- 已增强命令审计脱敏：`NODE_REGISTER_REQ` 等携带 `body.auth.token` 的命令写入 `ft_command_log.body_json` 前会把 token 替换为 `<redacted>`，避免访问票据落库明文泄露。
- 新增 `scripts/verify_phase11_auth_token.ps1`，将 Phase 11 注册 token 配置与审计脱敏沉淀为可重复验收脚本；脚本使用运行 ID 隔离节点名、日志目录和数据库查询结果，运行产物统一写入 `build/phase11_auth_token_*`。
- 已通过脚本验证 Phase 11 访问票据闭环：服务端使用自定义 `--auth-token` 启动后，错误 token 客户端不会创建节点会话，正确 token 客户端可创建在线会话；两类注册命令的 `ft_command_log.body_json` 均包含 `<redacted>` 且不包含真实 token。
- 当前构建验证通过：`cmake --build build` 成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`。
- 已推进 Phase 11 权限矩阵最小闭环：服务端新增基于节点 `capabilities_json` 的能力判断，目录浏览请求会校验发起节点和目标节点均具备 `browse` 能力，仓库注册请求会校验发起节点具备 `repo` 能力；拒绝结果返回 `1404` 并写入命令/浏览审计。
- 客户端新增能力外置配置入口：可通过 `--capabilities` 或 `FILEAUTO_CAPABILITIES` 覆盖注册上报的能力列表，用于运行期权限边界验证；默认仍保持 `browse/upload/download/relay/repo`，不影响既有验收脚本。
- 新增 `scripts/verify_phase11_permission_matrix.ps1`，将“无 browse 能力拒绝目录浏览”和“无 repo 能力拒绝仓库注册”沉淀为可重复验收脚本；脚本使用运行 ID 隔离节点名、日志目录和数据库查询结果，运行产物统一写入 `build/phase11_permission_matrix_*`。
- 已通过脚本验证 Phase 11 权限矩阵闭环：无 `browse` 能力节点的自动根目录浏览被拒绝，`ft_browse_log` 写入 `1404 browse permission denied`；无 `repo` 能力节点的仓库注册被拒绝，`ft_command_log` 写入 `1404 repo register permission denied`，且未生成启用仓库记录。
- 本轮构建与回归验证通过：`cmake --build build` 成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`；`scripts/verify_phase11_permission_matrix.ps1` 与 `scripts/verify_phase11_auth_token.ps1` 均通过。
- 已推进 Phase 11 任务级授权最小闭环：服务端在 `TRANSFER_CREATE_REQ` 创建任务前校验源节点 `upload` 能力与目标节点 `download` 能力；拒绝时返回 `1404`，写入 `ft_command_log`，并且不创建 `ft_transfer_task`。
- `scripts/verify_phase11_permission_matrix.ps1` 已扩展覆盖任务级授权负向验收：无 `upload` 能力的源节点创建 RELAY 任务会被拒绝；无 `download` 能力的目标节点接收 RELAY 任务会被拒绝；两类拒绝均不会生成传输任务记录。
- 本轮构建与回归验证通过：`cmake --build build` 成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`；扩展后的 `scripts/verify_phase11_permission_matrix.ps1` 与 `scripts/verify_phase11_auth_token.ps1` 均通过。
- 已补齐 Phase 11 仓库访问范围授权：`FaRepoService` 在 `ALL/OWNER/WHITELIST` 之外新增支持 `TENANT`/`SAME_TENANT` 和 `ROOT_GATEWAY`/`SAME_ROOT_GATEWAY`/`GATEWAY`，可按节点 `tenant_code` 或 `root_gateway_id` 判断仓库列表、浏览和下载权限；未配置 `scope_value` 时按仓库 owner 的对应字段匹配，已配置时按白名单值匹配。
- `scripts/verify_phase11_permission_matrix.ps1` 已扩展覆盖仓库 `TENANT` 与 `ROOT_GATEWAY` 正负向验收：同租户/同根网关节点可列表并浏览仓库，不同租户/不同根网关节点列表不可见且直接浏览返回 `1403 repo access denied`，并写入 `ft_repo_access_log`。
- 本轮构建与回归验证通过：`cmake --build build` 成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`；扩展后的 `scripts/verify_phase11_permission_matrix.ps1` 通过，`scripts/verify_phase11_auth_token.ps1` 通过。
- `scripts/verify_phase11_permission_matrix.ps1` 已继续扩展覆盖仓库 `WHITELIST` 正负向验收：白名单节点可按仓库名列表并浏览仓库，非白名单节点列表不可见且直接浏览返回 `1403 repo access denied`，并写入 `ft_repo_access_log`。
- 本轮构建与回归验证通过：`cmake --build build` 成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`；扩展后的 `scripts/verify_phase11_permission_matrix.ps1` 通过并覆盖 `browse/repo/upload/download/TENANT/ROOT_GATEWAY/WHITELIST` 场景，`scripts/verify_phase11_auth_token.ps1` 通过。
- 已推进 Phase 11 路径权限控制最小闭环：客户端注册时随节点信息上报当前允许浏览根目录 `browse_roots`；服务端在转发 `BROWSE_LIST_REQ`/`BROWSE_STAT_REQ` 前基于目标节点最近注册审计中的允许根目录做前置路径授权，越界时直接返回 `1404 browse path is not allowed`，并写入 `ft_command_log` 和 `ft_browse_log`。
- 客户端新增脚本验收专用自动目录浏览入口：`--auto-browse-list`、`--browse-target`、`--browse-path`、`--auto-browse-delay-ms`，用于从 CLI 发起指定目标节点和路径的目录浏览请求。
- `scripts/verify_phase11_permission_matrix.ps1` 已扩展覆盖普通目录浏览路径越界负向验收：目标节点仅允许自身工作目录作为浏览根，其他节点请求浏览该根目录之外的路径时，服务端在转发前拒绝，客户端收到 `BROWSE_LIST_RSP result=1404`，`ft_browse_log` 写入 `browse path is not allowed`。
- 本轮构建与回归验证通过：`cmake --build build` 成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`；扩展后的 `scripts/verify_phase11_permission_matrix.ps1` 通过并覆盖 `browse/repo/upload/download/TENANT/ROOT_GATEWAY/WHITELIST/path` 场景，`scripts/verify_phase11_auth_token.ps1` 通过。
- 已推进 Phase 11 审计统计增强最小闭环：新增 `scripts/show_phase11_audit_summary.ps1`，可按时间窗口和节点前缀只读汇总 `ft_command_log`、`ft_browse_log`、`ft_repo_access_log` 和 `ft_transfer_task`，输出命令失败数、注册脱敏数、浏览失败数、仓库访问失败数以及传输完成/失败数，支持文本和 JSON 两种输出。
- 新增 `scripts/verify_phase11_audit_summary.ps1`，使用唯一运行 ID 写入少量可追踪审计样本，再验证审计汇总脚本可按节点前缀过滤并正确统计命令、浏览、仓库访问和传输任务的成功/失败结果。
- 本轮构建与验收通过：`cmake --build build` 成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`；`scripts/verify_phase11_audit_summary.ps1` 通过，确认审计统计文本输出和 JSON 输出均可用于后续自动化检查。
- 已推进 Phase 11 更多数据面二进制化最小闭环：`SERVER_CACHE_UPLOAD_CHUNK` 和 `SERVER_CACHE_DOWNLOAD_CHUNK` 已接入现有 `FaBinaryFrameCodec`，上传与下载正文通过二进制 Payload 承载，不再在新发送路径中使用 JSON `payload_base64`；服务端和客户端仍保留旧 JSON base64 接收路径用于兼容。
- 新增 `scripts/verify_phase11_server_cache_binary.ps1`，将 SERVER_CACHE 正向二进制传输沉淀为可重复验收脚本：脚本启动服务端与两个客户端，发起 `SERVER_CACHE` 传输，验证任务最终 `FINISHED`、目标文件 SHA256 与源文件一致，并检查服务端收到 `SERVER_CACHE_UPLOAD_CHUNK` 二进制帧日志。
- 修正 `scripts/verify_phase11_permission_matrix.ps1` 的列表可见性等待方式：避免客户端进程存活时异步日志尚未稳定落盘导致误报，改为以 `ft_command_log` 中收到对应 `REPO_LIST_REQ` 为等待条件，仓库正负向授权仍由 `ft_repo_access_log` 审计断言验证。
- 本轮构建与回归验证通过：`cmake --build build` 成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`；`scripts/verify_phase11_server_cache_binary.ps1` 通过，确认 SERVER_CACHE 二进制上传/下载正向闭环；`scripts/verify_phase10_checksum_fail.ps1` 通过，确认 SERVER_CACHE 上传 checksum 失败仍可收敛；`scripts/verify_phase11_auth_token.ps1` 与修正后的 `scripts/verify_phase11_permission_matrix.ps1` 均通过。
- 已推进 Phase 11 配置外置化最小闭环：公共模块的 JSON 配置文件读取与参数合并入口已接通服务端和客户端，双方可通过 `--config` 或 `FILEAUTO_CONFIG_FILE` 加载 `server`/`client` 配置段，覆盖端口、数据库、访问 token、重试参数、客户端能力和浏览根目录等运行参数；命令行显式参数仍保持优先。
- 修正客户端配置端口接入缺口：`FaClientMainWindow` 初始化连接端口时已支持 `--port` 和 `--port=value`，避免配置文件合并出的端口被忽略并回落到默认 `29300`。
- `scripts/verify_phase11_config_file.ps1` 已用于配置外置化验收，将配置文件启动服务端和客户端、注册 token 脱敏、浏览根目录上报、客户端日志不泄露 token 等场景沉淀为可重复验收脚本；脚本运行产物统一写入 `build/phase11_config_file_*`。
- 本轮构建与回归验证通过：`cmake --build build` 成功生成 `FileAutoCommon`、`FileAutoServer`、`FileAutoClient`；`scripts/verify_phase11_config_file.ps1` 通过；`scripts/verify_phase11_auth_token.ps1` 与 `scripts/verify_phase11_permission_matrix.ps1` 均通过，确认访问票据与权限矩阵闭环未回退。

## Phase 11 本轮完成记录

### 本轮完成
- 收敛数据面 ACK body 结构：新增公共 `Protocol::makeChunkAckBody`，统一 `FILE_CHUNK_ACK`、`SERVER_CACHE_UPLOAD_ACK`、`SERVER_CACHE_DOWNLOAD_ACK` 的 `result/message/transfer_id/chunk_index/chunk_offset/received_size/is_last_chunk/chunk_checksum_ok` 字段。
- 新增 `Protocol::ErrorCode::ChunkMismatch`，客户端 checksum 失败 ACK 明确返回非 0 `result`，不再只依赖 `chunk_checksum_ok=false`。
- 服务端记录 `FILE_CHUNK_ACK` 和 `SERVER_CACHE_DOWNLOAD_ACK` 时同步识别非 0 `result` 与 `chunk_checksum_ok=false`，并按失败 ACK 收敛任务状态。
- SERVER_CACHE 上传失败 ACK 补齐 `received_size` 与 `chunk_checksum_ok`，便于后续审计和自动化验证按同一结构解析。

### 验证方式
- `cmake --build build`
- `scripts/verify_phase10_checksum_fail.ps1`
- `scripts/verify_phase11_server_cache_binary.ps1`
- `scripts/verify_phase10_ack_retry.ps1`
- 抽查 `ft_command_log.body_json`，确认 `FILE_CHUNK_ACK` 和 `SERVER_CACHE_DOWNLOAD_ACK` 审计记录包含 `result/message/chunk_checksum_ok`，checksum 失败 ACK 记录 `result=1305` 且 `chunk_checksum_ok=false`。

### 当前遗留问题
- 数据面 ACK 当前仍通过 JSON 控制帧承载，本轮只统一 ACK body 语义和服务端处理口径，未切换为二进制 ACK 帧。
- 配置文件错误场景与示例模板仍待补充。

### 下一步建议
- 继续 Phase 11，优先补充配置文件错误场景与示例模板；如要进一步推进数据面协议，可评估是否启用 `FaBinaryFrameCodec::FileChunkAck` 承载 ACK 控制帧。

## Phase 11 本轮完成记录（配置文件错误场景）

### 本轮完成
- 强化配置文件加载失败处理：当通过 `--config` 或 `FILEAUTO_CONFIG_FILE` 指定的配置文件不存在、JSON 解析失败、根对象非法、缺少当前进程所需的 `server`/`client` 配置段，或配置段不是 JSON 对象时，服务端和客户端会直接以退出码 `2` 启动失败，不再告警后继续使用默认参数。
- 公共 `FaConfigFile` 增加配置段校验，避免服务端误读只有 `client` 段的配置，或客户端误读只有 `server` 段的配置。
- 新增 `scripts/fileauto.config.example.json` 作为可提交的配置示例模板，覆盖服务端端口、数据库、访问 token、重试参数，以及客户端连接、能力、浏览根目录和自动演示开关。
- 扩展 `scripts/verify_phase11_config_file.ps1`，新增示例模板解析、缺失配置文件、坏 JSON、缺少 `server` 配置段等负向验收，并保留正常配置启动、注册 token 脱敏、浏览根目录上报和客户端日志不泄露 token 的正向验收。

### 验证方式
- `cmake --build build`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase11_config_file.ps1`（本地通过 `-DbHost/-DbPort/-DbUser/-DbPassword/-DbName` 传入数据库参数）
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase11_auth_token.ps1`（本地通过 `-DbHost/-DbPort/-DbUser/-DbPassword/-DbName` 传入数据库参数）
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase11_permission_matrix.ps1`（本地通过 `-DbHost/-DbPort/-DbUser/-DbPassword/-DbName` 传入数据库参数）

### 当前遗留问题
- 数据面 ACK 当前仍通过 JSON 控制帧承载，尚未切换为二进制 ACK 帧。
- 配置示例当前为单文件模板，尚未补充更多环境拆分示例或专门的说明文档。

### 下一步建议
- 继续 Phase 11，可评估是否启用 `FaBinaryFrameCodec::FileChunkAck` 承载 ACK 控制帧；也可继续补充配置模板的环境化示例，但不建议再扩展为新的主说明文档。

## Phase 11 本轮完成记录（二进制 ACK 控制帧）

### 本轮完成
- 启用 `FaBinaryFrameCodec::FileChunkAck` 承载数据面 ACK 控制帧：`FILE_CHUNK_ACK`、`SERVER_CACHE_UPLOAD_ACK`、`SERVER_CACHE_DOWNLOAD_ACK` 的新发送路径改为二进制帧，ACK body 继续沿用已收敛的 `Protocol::makeChunkAckBody` 字段结构。
- 服务端二进制帧分发补充 ACK 处理：可接收目标节点回传的 `FILE_CHUNK_ACK` 与 `SERVER_CACHE_DOWNLOAD_ACK`，并继续复用既有 `recordChunkAck`、`recordServerCacheDownloadAck` 状态收敛逻辑；RELAY ACK 成功时转发给源节点也改用二进制 ACK 帧。
- SERVER_CACHE 上传 ACK 返回路径改为二进制 ACK 帧，成功与失败 ACK 均走同一 `FileChunkAck` frame type；客户端补充二进制 ACK 接收分发和日志，仍保留旧 JSON ACK 接收路径用于兼容。
- 扩展 `scripts/verify_phase11_server_cache_binary.ps1`，在原有 SERVER_CACHE 正向二进制传输验证基础上，增加 `SERVER_CACHE_DOWNLOAD_ACK` 服务端接收日志和 `SERVER_CACHE_UPLOAD_ACK` 源客户端接收日志断言。

### 验证方式
- `cmake --build build`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase11_server_cache_binary.ps1`（本地通过 `-DbHost/-DbPort/-DbUser/-DbPassword/-DbName` 传入数据库参数）
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase10_ack_retry.ps1`（本地通过 `-DbHost/-DbPort/-DbUser/-DbPassword/-DbName` 传入数据库参数）
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase10_checksum_fail.ps1`（本地通过 `-DbHost/-DbPort/-DbUser/-DbPassword/-DbName` 传入数据库参数）

### 当前遗留问题
- 旧 JSON ACK 接收路径仍保留用于兼容，尚未定义协议版本协商或废弃策略。
- `FaBinaryFrameCodec::FileChunkAck` 当前使用空 payload，仅将 ACK envelope 放入二进制帧 HeaderJson；如后续需要进一步压缩 ACK，可再评估结构化二进制 ACK payload。
- 配置示例当前仍是单文件模板，尚未补充更多环境拆分示例。

### 下一步建议
- 继续 Phase 11，可优先补充二进制 ACK 的协议兼容/废弃策略说明与更多回归脚本断言；也可继续补充配置模板的环境化变体，但不建议扩展为新的主说明文档。

## Phase 11 本轮完成记录（二进制 ACK 兼容回归）

### 本轮完成
- 补充二进制 ACK 兼容策略的可验证闭环：客户端新增仅供自动化脚本使用的 `FILEAUTO_TEST_LEGACY_JSON_ACK=1` 开关，可在测试场景中把 `FILE_CHUNK_ACK` 与 `SERVER_CACHE_DOWNLOAD_ACK` 按旧 JSON 行发送，用于验证服务端旧 ACK 接收路径仍可用；普通运行路径仍默认发送 `FaBinaryFrameCodec::FileChunkAck` 二进制 ACK 帧。
- 扩展 `scripts/verify_phase10_ack_retry.ps1`，新增 `legacy-json-ack` 场景，验证目标端发送旧 JSON `FILE_CHUNK_ACK` 时，服务端仍能完成 RELAY 传输并将任务收敛为 `FINISHED`。
- ACK 回归脚本新增审计断言：正常 `ack-retry` 场景必须在 `ft_command_log` 中留下 `message='received binary'` 的 `FILE_CHUNK_ACK` 记录；兼容 `legacy-json-ack` 场景必须留下 `message='received'` 的旧 JSON `FILE_CHUNK_ACK` 记录，避免二进制 ACK 改造后兼容路径无声回退。
- 本轮未新增普通 CLI/UI 业务入口，兼容开关仅通过测试环境变量注入，避免把临时验证能力暴露为常规功能。

### 验证方式
- `cmake --build build`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase10_ack_retry.ps1`（本地通过 `-DbHost/-DbPort/-DbUser/-DbPassword/-DbName` 传入数据库参数）
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase11_server_cache_binary.ps1`（本地通过 `-DbHost/-DbPort/-DbUser/-DbPassword/-DbName` 传入数据库参数）

### 当前遗留问题
- 旧 JSON ACK 接收路径已通过回归脚本保护，但尚未定义协议版本协商、正式废弃时间点或跨版本协商字段。
- `FaBinaryFrameCodec::FileChunkAck` 当前仍使用空 payload，仅将 ACK envelope 放入二进制帧 HeaderJson；如后续需要降低 ACK 体积，可再评估结构化二进制 ACK payload。
- 配置示例当前仍是单文件模板，尚未补充更多环境拆分示例。

### 下一步建议
- 继续 Phase 11，可优先补充二进制 ACK 的协议版本协商或废弃策略实现；也可继续补充配置模板的环境化变体。

## 剩余工作

- Phase 11 已完成访问票据配置、注册审计脱敏、基于节点能力的权限矩阵最小闭环、传输任务级 `upload/download` 授权闭环、仓库 `TENANT`/`ROOT_GATEWAY`/`WHITELIST` 范围授权验收闭环、普通目录浏览路径权限前置拒绝闭环、审计统计汇总最小闭环、SERVER_CACHE 上传/下载数据面二进制化最小闭环、配置文件外置化最小闭环、配置文件错误场景验收、配置示例模板、数据面 ACK body 协议一致性收敛、`FaBinaryFrameCodec::FileChunkAck` 二进制 ACK 控制帧最小闭环，以及旧 JSON ACK 兼容接收回归断言。
- 下一轮建议继续 Phase 11；可优先补充二进制 ACK 的协议版本协商或废弃策略实现，也可继续补充更多配置模板变体。

## Phase 11 本轮完成记录（二进制 ACK 协商策略）

### 本轮完成
- 补充数据面 ACK 协商字段：客户端注册时通过 `node.protocol_features.binary_chunk_ack` / `legacy_json_chunk_ack` 上报 ACK 传输能力，服务端注册响应返回 `protocol.ack_transport`、`legacy_json_ack_accepted` 和 `legacy_json_ack_deprecated`，明确旧 JSON ACK 仅作为兼容路径保留。
- 服务端连接会话新增 ACK 能力记录，转发 `FILE_CHUNK_ACK` 以及返回 `SERVER_CACHE_UPLOAD_ACK` 时按源连接能力选择 `FaBinaryFrameCodec::FileChunkAck` 或旧 JSON 行，避免固定假设所有节点都支持二进制 ACK。
- 客户端注册成功后读取服务端协商结果；当服务端选择 `legacy_json` 时，`FILE_CHUNK_ACK` 与 `SERVER_CACHE_DOWNLOAD_ACK` 自动回退旧 JSON 行发送。新增 `FILEAUTO_TEST_DISABLE_BINARY_ACK=1` 仅供自动化脚本模拟不支持二进制 ACK 的旧节点。
- 扩展 `scripts/verify_phase10_ack_retry.ps1`，新增 `negotiated-legacy-json-ack` 场景，验证客户端不上报二进制 ACK 能力时，服务端可协商并接收旧 JSON ACK，RELAY 任务仍可收敛为 `FINISHED`。

### 验证方式
- `cmake --build build`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase10_ack_retry.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase11_server_cache_binary.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto`

### 当前遗留问题
- 二进制 ACK 当前仍使用空 payload，并将 ACK envelope 放在 HeaderJson 中；如后续需要降低 ACK 体积，可继续评估结构化二进制 ACK payload。
- 旧 JSON ACK 已有协商与回归保护，但尚未定义正式移除版本号或具体废弃日期。
- 配置模板仍为单文件示例，尚未补充更多环境拆分变体。

### 下一步建议
- 继续 Phase 11；可优先补充二进制 ACK 的版本/废弃策略说明到稳定协议文档，或继续推进 ACK payload 结构化压缩评估。

## Phase 11 本轮完成记录（二进制 ACK 版本与废弃策略）

### 本轮完成
- 补充数据面 ACK 稳定协议说明：`task.md` 明确 ACK 协议当前为 `ack_protocol_version=1`，旧 JSON ACK 自 v1 起 deprecated，并计划在 ACK 协议 v2 要求后移除新发送路径。
- 公共协议常量新增 `Protocol::AckProtocol`，集中定义当前 ACK 协议版本、旧 JSON ACK deprecated 起始版本、移除版本和 v1 二进制 ACK payload 格式。
- 服务端注册响应补齐 `ack_protocol_version`、`binary_ack_payload_format`、`legacy_json_ack_deprecated_since_protocol_version`、`legacy_json_ack_remove_in_protocol_version` 和废弃说明，客户端注册成功后读取并记录这些协商结果。
- 扩展 `scripts/verify_phase10_ack_retry.ps1`，对二进制 ACK、测试强制旧 JSON ACK、协商旧 JSON ACK 三类场景增加 ACK 协议版本、旧 JSON 移除版本和协商传输方式日志断言。

### 验证方式
- `cmake --build build`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase10_ack_retry.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase11_server_cache_binary.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto`

### 当前遗留问题
- 二进制 ACK 当前仍使用空 payload，并将 ACK envelope 放在 HeaderJson 中；如后续需要降低 ACK 体积，可继续评估结构化二进制 ACK payload。
- 旧 JSON ACK 的移除版本已明确为 ACK 协议 v2，但尚未实现 v2 拒绝旧 JSON ACK 的强制逻辑。
- 配置模板仍为单文件示例，尚未补充更多环境拆分变体。

### 下一步建议
- 继续 Phase 11；可优先评估 ACK v2 结构化 payload 或旧 JSON ACK v2 强制拒绝策略，也可继续补充配置模板的环境化变体。

## 剩余工作

- Phase 11 已完成访问票据配置、注册审计脱敏、基于节点能力的权限矩阵最小闭环、传输任务级 `upload/download` 授权闭环、仓库 `TENANT`/`ROOT_GATEWAY`/`WHITELIST` 范围授权验收闭环、普通目录浏览路径权限前置拒绝闭环、审计统计汇总最小闭环、SERVER_CACHE 上传/下载数据面二进制化最小闭环、配置文件外置化最小闭环、配置文件错误场景验收、配置示例模板、数据面 ACK body 协议一致性收敛、`FaBinaryFrameCodec::FileChunkAck` 二进制 ACK 控制帧最小闭环、旧 JSON ACK 兼容接收回归断言、ACK 协商字段，以及 ACK v1/v2 废弃策略说明。
- 下一轮建议继续 Phase 11；可优先评估 ACK v2 结构化 payload 或旧 JSON ACK v2 强制拒绝策略，也可继续补充更多配置模板变体。

## Phase 11 本轮完成记录（二进制 ACK v2 拒绝旧 JSON 策略）

### 本轮完成
- 服务端新增 ACK 协议版本运行期配置：支持通过 `--ack-protocol-version`、`FILEAUTO_ACK_PROTOCOL_VERSION` 或配置文件 `server.ack_protocol_version` 设置当前要求的 ACK 协议版本；示例配置模板同步补充该字段。
- 服务端注册响应改为按运行期 ACK 协议版本返回 `protocol.ack_protocol_version` 与 `legacy_json_ack_accepted`；当 ACK 协议版本达到旧 JSON ACK 移除版本（当前为 v2）且客户端不上报二进制 ACK 能力时，注册会被拒绝。
- 服务端 JSON ACK 接收路径补充 v2 拒绝策略：`FILE_CHUNK_ACK` 与 `SERVER_CACHE_DOWNLOAD_ACK` 若以旧 JSON 行到达且当前 ACK 协议版本已不接受旧 JSON ACK，会写入命令审计并返回错误，不再进入分块 ACK 状态收敛逻辑。
- 扩展 `scripts/verify_phase10_ack_retry.ps1`：默认仍覆盖 ACK v1 原有二进制、重试失败、强制旧 JSON 和协商旧 JSON 场景；传入 `-AckProtocolVersion 2` 时覆盖二进制 ACK 正常完成以及旧 JSON ACK 被拒绝后按最大重试次数失败收敛的场景。

### 验证方式
- `cmake --build build`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase10_ack_retry.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto -ServerPort 29430`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase10_ack_retry.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto -ServerPort 29420 -AckProtocolVersion 2`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase11_server_cache_binary.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto`

### 当前遗留问题
- 二进制 ACK 当前仍使用空 payload，并将 ACK envelope 放在 HeaderJson 中；若后续需要降低 ACK 体积，可继续评估结构化二进制 ACK payload。
- 旧 JSON ACK 的正式移除版本已有策略与验证入口，但生产默认仍保持 ACK v1，以兼容现有客户端与回归脚本。
- 配置模板仍为单文件示例，尚未补充更多环境拆分变体。

### 下一步建议
- 继续 Phase 11；可优先评估 ACK v2 结构化 payload，或继续补充配置模板的环境化变体与说明。

## Phase 11 本轮完成记录（二进制 ACK v2 结构化 payload）

### 本轮完成
- 公共 `FaBinaryFrameCodec` 新增 ACK v2 结构化 payload 编解码：`FILE_CHUNK_ACK`、`SERVER_CACHE_UPLOAD_ACK`、`SERVER_CACHE_DOWNLOAD_ACK` 在 ACK 协议 v2 下把 `result/message/transfer_id/chunk_index/chunk_offset/received_size/is_last_chunk/chunk_checksum_ok/cache_token` 写入二进制 payload，`HeaderJson` 只保留消息 envelope。
- 客户端按服务端注册响应中的 `ack_protocol_version` 选择 ACK 编码方式：ACK v1 继续使用 HeaderJson envelope，ACK v2 使用结构化 payload；旧 JSON ACK 测试开关和协商回退路径保持不变。
- 服务端二进制 ACK 接收路径补充 payload 解码，并在转发 `FILE_CHUNK_ACK`、返回 `SERVER_CACHE_UPLOAD_ACK` 时按当前 ACK 协议版本重新编码；ACK v2 下旧 JSON ACK 拒绝策略继续生效。
- 注册响应中的 `binary_ack_payload_format` 会随 ACK 协议版本返回 `header_json_envelope` 或 `structured_payload_v2`，ACK 回归脚本同步增加 payload 格式断言。
- `task.md` 已同步更新稳定协议说明：ACK v1 保持 HeaderJson envelope，ACK v2 使用结构化二进制 payload，服务端要求 v2 时必须拒绝旧 JSON ACK 新发送路径。

### 验证方式
- `cmake --build build`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase10_ack_retry.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto -ServerPort 29420 -AckProtocolVersion 2`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase10_ack_retry.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto -ServerPort 29430`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase11_server_cache_binary.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase10_checksum_fail.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto`

### 当前遗留问题
- ACK v2 结构化 payload 已打通最小闭环，但生产默认仍保持 ACK v1，以兼容现有客户端与回归脚本。
- 配置模板仍为单文件示例，尚未补充更多环境拆分变体。

### 下一步建议
- 继续 Phase 11；可补充更多配置模板环境化变体，或继续完善 ACK v2 的跨版本灰度与生产默认切换策略。
## Phase 11 本轮完成记录（配置模板环境化变体）

### 本轮完成
- 新增 `scripts/config/fileauto.config.dev.json`，作为开发环境配置模板，覆盖服务端端口、访问票据、ACK 协议版本、缓存清理周期、数据库、重试参数、客户端能力和浏览根目录。
- 新增 `scripts/config/fileauto.config.production.json`，作为生产环境配置模板，使用生产占位值表达服务端地址、数据库地址、访问票据和运行参数，不把当前本地 CLI 机器参数写成源码默认值。
- 扩展 `scripts/verify_phase11_config_file.ps1`，新增配置模板静态校验，覆盖默认模板、开发模板和生产模板的 `server/client` 分区、数据库与重试分区、访问票据一致性、ACK 协议版本、客户端能力、浏览根目录和生产模板默认不自动连接。

### 验证方式
- `Get-Content -Raw -LiteralPath scripts\config\fileauto.config.dev.json | ConvertFrom-Json`
- `Get-Content -Raw -LiteralPath scripts\config\fileauto.config.production.json | ConvertFrom-Json`
- `cmake --build build`
- `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_phase11_config_file.ps1 -DbHost 127.0.0.1 -DbUser root -DbPassword 123123 -DbName FileAuto`

### 当前遗留问题
- ACK v2 结构化 payload 已打通最小闭环，但生产默认仍保持 ACK v1，后续仍可继续评估跨版本灰度与默认切换策略。
- 配置模板已经补充开发与生产变体，但尚未引入更复杂的多租户、多网关或独立密钥管理示例。

### 下一步建议
- 继续 Phase 11；可优先补充 ACK v2 生产默认切换前的灰度策略，也可继续扩展配置模板到多租户或多网关部署样例。
