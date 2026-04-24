-- database.sql
-- 分层节点文件传输与仓库共享系统数据库初始化脚本
-- MySQL 8.0+

CREATE DATABASE IF NOT EXISTS file_transfer_hub
  DEFAULT CHARACTER SET utf8mb4
  DEFAULT COLLATE utf8mb4_0900_ai_ci;

USE file_transfer_hub;

SET NAMES utf8mb4;
SET FOREIGN_KEY_CHECKS = 0;

-- =========================================================
-- 1. 节点主表
-- =========================================================
DROP TABLE IF EXISTS ft_node;
CREATE TABLE ft_node (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT COMMENT '自增主键',
    node_id VARCHAR(64) NOT NULL COMMENT '节点唯一ID',
    node_name VARCHAR(128) NOT NULL COMMENT '节点名称',
    node_type ENUM('cloud','edge','sub') NOT NULL COMMENT '节点类型',
    parent_node_id VARCHAR(64) DEFAULT NULL COMMENT '父节点ID',
    root_gateway_id VARCHAR(64) DEFAULT NULL COMMENT '顶层一级网关ID',
    route_path VARCHAR(512) DEFAULT NULL COMMENT '逻辑路由路径，如 cloud/node-edge-a/node-sub-a1',
    os_type VARCHAR(32) DEFAULT NULL COMMENT '操作系统类型',
    client_version VARCHAR(32) DEFAULT NULL COMMENT '客户端版本',
    lan_ip VARCHAR(64) DEFAULT NULL COMMENT '局域网IP',
    wan_ip VARCHAR(64) DEFAULT NULL COMMENT '公网IP',
    listen_port INT DEFAULT NULL COMMENT '监听端口',
    nat_type VARCHAR(32) DEFAULT NULL COMMENT 'NAT类型，预留',
    capability_json JSON DEFAULT NULL COMMENT '能力集JSON数组，如 ["browse","upload","download"]',
    node_status ENUM('online','offline','suspect_offline','disabled') NOT NULL DEFAULT 'offline' COMMENT '节点状态',
    last_heartbeat_at DATETIME DEFAULT NULL COMMENT '最近心跳时间',
    last_online_at DATETIME DEFAULT NULL COMMENT '最近在线时间',
    description VARCHAR(255) DEFAULT NULL COMMENT '备注说明',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP COMMENT '更新时间',
    PRIMARY KEY (id),
    UNIQUE KEY uk_ft_node_node_id (node_id),
    KEY idx_ft_node_parent_node_id (parent_node_id),
    KEY idx_ft_node_root_gateway_id (root_gateway_id),
    KEY idx_ft_node_status (node_status),
    KEY idx_ft_node_last_heartbeat_at (last_heartbeat_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='节点主表';

-- =========================================================
-- 2. 节点会话表
-- =========================================================
DROP TABLE IF EXISTS ft_node_session;
CREATE TABLE ft_node_session (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT COMMENT '自增主键',
    session_id VARCHAR(64) NOT NULL COMMENT '会话ID',
    node_id VARCHAR(64) NOT NULL COMMENT '节点ID',
    parent_node_id VARCHAR(64) DEFAULT NULL COMMENT '父节点ID',
    root_gateway_id VARCHAR(64) DEFAULT NULL COMMENT '顶层一级网关ID',
    remote_ip VARCHAR(64) DEFAULT NULL COMMENT '连接远端IP',
    remote_port INT DEFAULT NULL COMMENT '连接远端端口',
    local_ip VARCHAR(64) DEFAULT NULL COMMENT '本地监听IP',
    local_port INT DEFAULT NULL COMMENT '本地监听端口',
    login_time DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '登录时间',
    last_active_at DATETIME DEFAULT NULL COMMENT '最近活跃时间',
    disconnect_time DATETIME DEFAULT NULL COMMENT '断开时间',
    session_status ENUM('active','closed','expired') NOT NULL DEFAULT 'active' COMMENT '会话状态',
    auth_type VARCHAR(32) DEFAULT NULL COMMENT '鉴权方式',
    auth_result TINYINT NOT NULL DEFAULT 1 COMMENT '鉴权结果 1成功 0失败',
    close_reason VARCHAR(255) DEFAULT NULL COMMENT '关闭原因',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP COMMENT '更新时间',
    PRIMARY KEY (id),
    UNIQUE KEY uk_ft_node_session_session_id (session_id),
    KEY idx_ft_node_session_node_id (node_id),
    KEY idx_ft_node_session_status (session_status),
    KEY idx_ft_node_session_last_active_at (last_active_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='节点会话表';

-- =========================================================
-- 3. 节点心跳日志表
-- =========================================================
DROP TABLE IF EXISTS ft_node_heartbeat_log;
CREATE TABLE ft_node_heartbeat_log (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT COMMENT '自增主键',
    node_id VARCHAR(64) NOT NULL COMMENT '节点ID',
    session_id VARCHAR(64) DEFAULT NULL COMMENT '会话ID',
    heartbeat_time DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '心跳时间',
    cpu_usage DECIMAL(5,2) DEFAULT NULL COMMENT 'CPU使用率',
    memory_usage DECIMAL(5,2) DEFAULT NULL COMMENT '内存使用率',
    disk_free_mb BIGINT DEFAULT NULL COMMENT '剩余磁盘MB',
    uploading_tasks INT NOT NULL DEFAULT 0 COMMENT '上传任务数',
    downloading_tasks INT NOT NULL DEFAULT 0 COMMENT '下载任务数',
    child_count INT NOT NULL DEFAULT 0 COMMENT '汇总子节点数量',
    raw_json JSON DEFAULT NULL COMMENT '原始心跳JSON',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    PRIMARY KEY (id),
    KEY idx_ft_hb_node_id (node_id),
    KEY idx_ft_hb_session_id (session_id),
    KEY idx_ft_hb_time (heartbeat_time)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='节点心跳日志表';

-- =========================================================
-- 4. 仓库表
-- =========================================================
DROP TABLE IF EXISTS ft_repo;
CREATE TABLE ft_repo (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT COMMENT '自增主键',
    repo_id BIGINT UNSIGNED NOT NULL COMMENT '仓库业务ID',
    repo_name VARCHAR(128) NOT NULL COMMENT '仓库名称',
    owner_node_id VARCHAR(64) NOT NULL COMMENT '所属节点ID',
    share_path VARCHAR(1024) NOT NULL COMMENT '共享目录路径',
    description VARCHAR(255) DEFAULT NULL COMMENT '描述',
    is_public TINYINT NOT NULL DEFAULT 1 COMMENT '是否公开 1是 0否',
    access_scope VARCHAR(64) DEFAULT 'all_online_nodes' COMMENT '访问范围',
    repo_status ENUM('enabled','disabled','offline') NOT NULL DEFAULT 'enabled' COMMENT '仓库状态',
    last_seen_online_at DATETIME DEFAULT NULL COMMENT '所属节点最近在线时间',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP COMMENT '更新时间',
    PRIMARY KEY (id),
    UNIQUE KEY uk_ft_repo_repo_id (repo_id),
    KEY idx_ft_repo_owner_node_id (owner_node_id),
    KEY idx_ft_repo_repo_status (repo_status),
    KEY idx_ft_repo_is_public (is_public)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='仓库表';

-- =========================================================
-- 5. 文件传输任务表
-- =========================================================
DROP TABLE IF EXISTS ft_transfer_task;
CREATE TABLE ft_transfer_task (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT COMMENT '自增主键',
    transfer_id VARCHAR(64) NOT NULL COMMENT '传输任务ID',
    transfer_mode ENUM('DIRECT','RELAY','SERVER_CACHE') NOT NULL COMMENT '传输模式',
    direction ENUM('UPLOAD','DOWNLOAD','SYNC_PUSH') NOT NULL COMMENT '传输方向',
    source_node_id VARCHAR(64) NOT NULL COMMENT '源节点ID',
    target_node_id VARCHAR(64) NOT NULL COMMENT '目标节点ID',
    relay_path_json JSON DEFAULT NULL COMMENT '中转路径JSON数组',
    repo_id BIGINT UNSIGNED DEFAULT NULL COMMENT '仓库ID，可空',
    source_path VARCHAR(1024) DEFAULT NULL COMMENT '源路径',
    target_path VARCHAR(1024) DEFAULT NULL COMMENT '目标路径',
    file_name VARCHAR(255) NOT NULL COMMENT '文件名',
    file_size BIGINT UNSIGNED NOT NULL DEFAULT 0 COMMENT '文件大小',
    chunk_size INT NOT NULL DEFAULT 1048576 COMMENT '分块大小',
    chunk_total INT NOT NULL DEFAULT 0 COMMENT '总块数',
    checksum_type VARCHAR(16) DEFAULT NULL COMMENT '校验算法',
    file_checksum VARCHAR(128) DEFAULT NULL COMMENT '文件校验值',
    overwrite_policy VARCHAR(32) DEFAULT 'rename' COMMENT '覆盖策略',
    resume_supported TINYINT NOT NULL DEFAULT 1 COMMENT '是否支持断点续传',
    task_status ENUM('PENDING_ACCEPT','READY','TRANSFERRING','PAUSED','FINISHED','FAILED','CANCELED','EXPIRED') NOT NULL DEFAULT 'PENDING_ACCEPT' COMMENT '任务状态',
    progress_bytes BIGINT UNSIGNED NOT NULL DEFAULT 0 COMMENT '已确认进度字节数',
    sent_bytes BIGINT UNSIGNED NOT NULL DEFAULT 0 COMMENT '已发送字节数',
    acked_bytes BIGINT UNSIGNED NOT NULL DEFAULT 0 COMMENT '已确认字节数',
    failed_reason VARCHAR(255) DEFAULT NULL COMMENT '失败原因',
    expire_time DATETIME DEFAULT NULL COMMENT '任务过期时间',
    accepted_at DATETIME DEFAULT NULL COMMENT '接收确认时间',
    started_at DATETIME DEFAULT NULL COMMENT '开始传输时间',
    finished_at DATETIME DEFAULT NULL COMMENT '完成时间',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP COMMENT '更新时间',
    PRIMARY KEY (id),
    UNIQUE KEY uk_ft_transfer_task_transfer_id (transfer_id),
    KEY idx_ft_transfer_source_node_id (source_node_id),
    KEY idx_ft_transfer_target_node_id (target_node_id),
    KEY idx_ft_transfer_task_status (task_status),
    KEY idx_ft_transfer_repo_id (repo_id),
    KEY idx_ft_transfer_created_at (created_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='文件传输任务表';

-- =========================================================
-- 6. 文件传输块状态表
-- =========================================================
DROP TABLE IF EXISTS ft_transfer_chunk;
CREATE TABLE ft_transfer_chunk (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT COMMENT '自增主键',
    transfer_id VARCHAR(64) NOT NULL COMMENT '传输任务ID',
    chunk_index INT NOT NULL COMMENT '块索引',
    chunk_offset BIGINT UNSIGNED NOT NULL DEFAULT 0 COMMENT '块偏移',
    chunk_size INT NOT NULL DEFAULT 0 COMMENT '块大小',
    chunk_checksum VARCHAR(128) DEFAULT NULL COMMENT '块校验值',
    chunk_status ENUM('PENDING','SENT','ACKED','FAILED') NOT NULL DEFAULT 'PENDING' COMMENT '块状态',
    retry_count INT NOT NULL DEFAULT 0 COMMENT '重试次数',
    last_send_time DATETIME DEFAULT NULL COMMENT '最近发送时间',
    ack_time DATETIME DEFAULT NULL COMMENT '确认时间',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP COMMENT '更新时间',
    PRIMARY KEY (id),
    UNIQUE KEY uk_ft_transfer_chunk (transfer_id, chunk_index),
    KEY idx_ft_transfer_chunk_status (chunk_status),
    KEY idx_ft_transfer_chunk_ack_time (ack_time)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='文件传输块状态表';

-- =========================================================
-- 7. 命令日志表
-- =========================================================
DROP TABLE IF EXISTS ft_command_log;
CREATE TABLE ft_command_log (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT COMMENT '自增主键',
    request_id VARCHAR(64) NOT NULL COMMENT '请求ID',
    session_id VARCHAR(64) DEFAULT NULL COMMENT '会话ID',
    from_node_id VARCHAR(64) DEFAULT NULL COMMENT '发起节点ID',
    to_node_id VARCHAR(64) DEFAULT NULL COMMENT '目标节点ID',
    cmd VARCHAR(64) NOT NULL COMMENT '命令字',
    route_path VARCHAR(512) DEFAULT NULL COMMENT '路由路径',
    result_code INT DEFAULT NULL COMMENT '结果码',
    message VARCHAR(255) DEFAULT NULL COMMENT '结果信息',
    request_json JSON DEFAULT NULL COMMENT '请求JSON',
    response_json JSON DEFAULT NULL COMMENT '响应JSON',
    cost_ms INT DEFAULT NULL COMMENT '耗时毫秒',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    PRIMARY KEY (id),
    KEY idx_ft_command_log_request_id (request_id),
    KEY idx_ft_command_log_cmd (cmd),
    KEY idx_ft_command_log_from_node_id (from_node_id),
    KEY idx_ft_command_log_to_node_id (to_node_id),
    KEY idx_ft_command_log_created_at (created_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='命令日志表';

-- =========================================================
-- 8. 服务端暂存文件表
-- =========================================================
DROP TABLE IF EXISTS ft_server_cache_file;
CREATE TABLE ft_server_cache_file (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT COMMENT '自增主键',
    cache_file_id VARCHAR(64) NOT NULL COMMENT '暂存文件ID',
    transfer_id VARCHAR(64) DEFAULT NULL COMMENT '关联传输任务ID',
    source_node_id VARCHAR(64) DEFAULT NULL COMMENT '源节点ID',
    target_node_id VARCHAR(64) DEFAULT NULL COMMENT '目标节点ID',
    cache_token VARCHAR(128) DEFAULT NULL COMMENT '暂存访问令牌',
    file_name VARCHAR(255) NOT NULL COMMENT '文件名',
    file_size BIGINT UNSIGNED NOT NULL DEFAULT 0 COMMENT '文件大小',
    file_checksum VARCHAR(128) DEFAULT NULL COMMENT '文件校验值',
    checksum_type VARCHAR(16) DEFAULT NULL COMMENT '校验算法',
    storage_path VARCHAR(1024) NOT NULL COMMENT '服务端暂存路径',
    cache_status ENUM('UPLOADING','READY','DOWNLOADING','EXPIRED','DELETED') NOT NULL DEFAULT 'UPLOADING' COMMENT '暂存状态',
    expire_time DATETIME DEFAULT NULL COMMENT '过期时间',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP COMMENT '更新时间',
    PRIMARY KEY (id),
    UNIQUE KEY uk_ft_server_cache_file_cache_file_id (cache_file_id),
    UNIQUE KEY uk_ft_server_cache_file_cache_token (cache_token),
    KEY idx_ft_server_cache_file_transfer_id (transfer_id),
    KEY idx_ft_server_cache_file_cache_status (cache_status),
    KEY idx_ft_server_cache_file_expire_time (expire_time)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='服务端暂存文件表';

-- =========================================================
-- 9. 目录浏览操作日志表（补充）
-- =========================================================
DROP TABLE IF EXISTS ft_browse_log;
CREATE TABLE ft_browse_log (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT COMMENT '自增主键',
    request_id VARCHAR(64) NOT NULL COMMENT '请求ID',
    operator_node_id VARCHAR(64) NOT NULL COMMENT '发起操作节点ID',
    target_node_id VARCHAR(64) NOT NULL COMMENT '目标节点ID',
    browse_cmd VARCHAR(64) NOT NULL COMMENT '浏览命令，如 BROWSE_LIST_REQ',
    path VARCHAR(1024) DEFAULT NULL COMMENT '访问路径',
    result_code INT NOT NULL DEFAULT 0 COMMENT '结果码',
    message VARCHAR(255) DEFAULT NULL COMMENT '结果信息',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    PRIMARY KEY (id),
    KEY idx_ft_browse_log_request_id (request_id),
    KEY idx_ft_browse_log_operator_node_id (operator_node_id),
    KEY idx_ft_browse_log_target_node_id (target_node_id),
    KEY idx_ft_browse_log_created_at (created_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='目录浏览日志表';

-- =========================================================
-- 10. 仓库访问日志表（补充）
-- =========================================================
DROP TABLE IF EXISTS ft_repo_access_log;
CREATE TABLE ft_repo_access_log (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT COMMENT '自增主键',
    repo_id BIGINT UNSIGNED NOT NULL COMMENT '仓库ID',
    operator_node_id VARCHAR(64) NOT NULL COMMENT '访问节点ID',
    action_type ENUM('LIST','BROWSE','DOWNLOAD','REGISTER','UPDATE','DISABLE') NOT NULL COMMENT '操作类型',
    request_id VARCHAR(64) DEFAULT NULL COMMENT '请求ID',
    path VARCHAR(1024) DEFAULT NULL COMMENT '仓库内路径',
    result_code INT NOT NULL DEFAULT 0 COMMENT '结果码',
    message VARCHAR(255) DEFAULT NULL COMMENT '结果信息',
    created_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP COMMENT '创建时间',
    PRIMARY KEY (id),
    KEY idx_ft_repo_access_log_repo_id (repo_id),
    KEY idx_ft_repo_access_log_operator_node_id (operator_node_id),
    KEY idx_ft_repo_access_log_created_at (created_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='仓库访问日志表';

-- =========================================================
-- 11. 可选初始数据
-- =========================================================
INSERT INTO ft_node (
    node_id, node_name, node_type, parent_node_id, root_gateway_id, route_path,
    os_type, client_version, lan_ip, wan_ip, listen_port, capability_json, node_status,
    last_online_at, description
) VALUES (
    'cloud', 'Cloud Hub Server', 'cloud', NULL, NULL, 'cloud',
    'linux', '0.1.0', '127.0.0.1', NULL, 29300,
    JSON_ARRAY('browse','upload','download','relay','repo'),
    'online', NOW(), '系统初始化云中心节点'
)
ON DUPLICATE KEY UPDATE
    node_name = VALUES(node_name),
    node_status = VALUES(node_status),
    updated_at = NOW();

SET FOREIGN_KEY_CHECKS = 1;
