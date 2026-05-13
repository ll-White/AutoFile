-- FileAuto 数据库初始化脚本
-- 目标：自动创建数据库 FileAuto，并建立系统核心表
-- 说明：本脚本只定义数据库结构，不写任何机器环境路径或运行时参数

CREATE DATABASE IF NOT EXISTS `FileAuto`
DEFAULT CHARACTER SET utf8mb4
DEFAULT COLLATE utf8mb4_unicode_ci;

USE `FileAuto`;

-- -------------------------------------
-- 1. 节点基础信息
-- -------------------------------------
CREATE TABLE IF NOT EXISTS `ft_node` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `node_id` VARCHAR(64) NOT NULL,
    `node_uuid` VARCHAR(128) NOT NULL,
    `display_name` VARCHAR(128) NOT NULL DEFAULT '',
    `node_role` VARCHAR(32) NOT NULL DEFAULT 'CHILD_CLIENT',
    `node_level` INT NOT NULL DEFAULT 1,
    `tenant_code` VARCHAR(64) NOT NULL DEFAULT 'default',
    `parent_node_id` VARCHAR(64) NOT NULL DEFAULT '',
    `root_gateway_id` VARCHAR(64) NOT NULL DEFAULT '',
    `status` INT NOT NULL DEFAULT 0,
    `ip_address` VARCHAR(64) NOT NULL DEFAULT '',
    `listen_port` INT NOT NULL DEFAULT 0,
    `capabilities_json` TEXT NULL,
    `route_mode` VARCHAR(32) NOT NULL DEFAULT '',
    `route_path` TEXT NULL,
    `route_hops_json` LONGTEXT NULL,
    `last_heartbeat_at` DATETIME NULL,
    `last_online_at` DATETIME NULL,
    `created_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `updated_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    UNIQUE KEY `uk_ft_node_node_id` (`node_id`),
    UNIQUE KEY `uk_ft_node_node_uuid` (`node_uuid`),
    KEY `idx_ft_node_parent_node_id` (`parent_node_id`),
    KEY `idx_ft_node_root_gateway_id` (`root_gateway_id`),
    KEY `idx_ft_node_status` (`status`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

-- -------------------------------------
-- 2. 节点会话
-- -------------------------------------
CREATE TABLE IF NOT EXISTS `ft_node_session` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `session_id` VARCHAR(128) NOT NULL,
    `node_id` VARCHAR(64) NOT NULL,
    `connection_id` VARCHAR(128) NOT NULL DEFAULT '',
    `client_ip` VARCHAR(64) NOT NULL DEFAULT '',
    `client_port` INT NOT NULL DEFAULT 0,
    `is_active` TINYINT NOT NULL DEFAULT 1,
    `connected_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `disconnected_at` DATETIME NULL,
    `created_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `updated_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    UNIQUE KEY `uk_ft_node_session_session_id` (`session_id`),
    KEY `idx_ft_node_session_node_id` (`node_id`),
    KEY `idx_ft_node_session_active` (`is_active`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

-- -------------------------------------
-- 3. 节点心跳日志
-- -------------------------------------
CREATE TABLE IF NOT EXISTS `ft_node_heartbeat_log` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `node_id` VARCHAR(64) NOT NULL,
    `session_id` VARCHAR(128) NOT NULL DEFAULT '',
    `heartbeat_time` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `status_snapshot` INT NOT NULL DEFAULT 0,
    `children_summary_json` LONGTEXT NULL,
    `extra_json` LONGTEXT NULL,
    PRIMARY KEY (`id`),
    KEY `idx_ft_node_hb_node_id` (`node_id`),
    KEY `idx_ft_node_hb_time` (`heartbeat_time`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

-- -------------------------------------
-- 4. 仓库信息
-- -------------------------------------
CREATE TABLE IF NOT EXISTS `ft_repo` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `repo_id` VARCHAR(64) NOT NULL,
    `repo_name` VARCHAR(128) NOT NULL,
    `owner_node_id` VARCHAR(64) NOT NULL,
    `local_path` TEXT NOT NULL,
    `description` VARCHAR(512) NOT NULL DEFAULT '',
    `scope_type` VARCHAR(32) NOT NULL DEFAULT 'TENANT',
    `scope_value` TEXT NULL,
    `status` INT NOT NULL DEFAULT 1,
    `created_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `updated_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    UNIQUE KEY `uk_ft_repo_repo_id` (`repo_id`),
    KEY `idx_ft_repo_owner_node_id` (`owner_node_id`),
    KEY `idx_ft_repo_status` (`status`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

-- -------------------------------------
-- 5. 文件传输任务
-- -------------------------------------
CREATE TABLE IF NOT EXISTS `ft_transfer_task` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `task_id` VARCHAR(64) NOT NULL,
    `transfer_id` VARCHAR(64) NOT NULL,
    `source_node_id` VARCHAR(64) NOT NULL,
    `target_node_id` VARCHAR(64) NOT NULL,
    `route_mode` VARCHAR(32) NOT NULL,
    `route_path` TEXT NULL,
    `route_hops_json` LONGTEXT NULL,
    `route_version` INT NOT NULL DEFAULT 1,
    `file_name` VARCHAR(512) NOT NULL,
    `file_relative_path` TEXT NULL,
    `file_size` BIGINT NOT NULL DEFAULT 0,
    `chunk_size` INT NOT NULL DEFAULT 262144,
    `file_hash` VARCHAR(128) NOT NULL DEFAULT '',
    `status` VARCHAR(32) NOT NULL DEFAULT 'CREATED',
    `retry_count` INT NOT NULL DEFAULT 0,
    `error_code` VARCHAR(64) NOT NULL DEFAULT '',
    `error_message` VARCHAR(512) NOT NULL DEFAULT '',
    `created_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `accepted_at` DATETIME NULL,
    `started_at` DATETIME NULL,
    `finished_at` DATETIME NULL,
    `updated_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    UNIQUE KEY `uk_ft_transfer_task_task_id` (`task_id`),
    UNIQUE KEY `uk_ft_transfer_task_transfer_id` (`transfer_id`),
    KEY `idx_ft_transfer_task_source_node_id` (`source_node_id`),
    KEY `idx_ft_transfer_task_target_node_id` (`target_node_id`),
    KEY `idx_ft_transfer_task_status` (`status`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

-- -------------------------------------
-- 6. 文件分块状态
-- -------------------------------------
CREATE TABLE IF NOT EXISTS `ft_transfer_chunk` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `transfer_id` VARCHAR(64) NOT NULL,
    `chunk_index` INT NOT NULL,
    `chunk_offset` BIGINT NOT NULL DEFAULT 0,
    `chunk_size` INT NOT NULL DEFAULT 0,
    `payload_size` INT NOT NULL DEFAULT 0,
    `chunk_hash` VARCHAR(128) NOT NULL DEFAULT '',
    `is_last_chunk` TINYINT NOT NULL DEFAULT 0,
    `state` VARCHAR(32) NOT NULL DEFAULT 'PENDING',
    `retry_count` INT NOT NULL DEFAULT 0,
    `acked_at` DATETIME NULL,
    `created_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `updated_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    UNIQUE KEY `uk_ft_transfer_chunk_unique` (`transfer_id`, `chunk_index`),
    KEY `idx_ft_transfer_chunk_state` (`state`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

-- -------------------------------------
-- 7. 命令日志
-- -------------------------------------
CREATE TABLE IF NOT EXISTS `ft_command_log` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `request_id` VARCHAR(128) NOT NULL DEFAULT '',
    `session_id` VARCHAR(128) NOT NULL DEFAULT '',
    `from_node_id` VARCHAR(64) NOT NULL DEFAULT '',
    `to_node_id` VARCHAR(64) NOT NULL DEFAULT '',
    `msg_type` VARCHAR(16) NOT NULL DEFAULT '',
    `cmd` VARCHAR(64) NOT NULL DEFAULT '',
    `result_code` VARCHAR(64) NOT NULL DEFAULT '',
    `message` VARCHAR(512) NOT NULL DEFAULT '',
    `body_json` LONGTEXT NULL,
    `created_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    KEY `idx_ft_command_log_request_id` (`request_id`),
    KEY `idx_ft_command_log_cmd` (`cmd`),
    KEY `idx_ft_command_log_created_at` (`created_at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

-- -------------------------------------
-- 8. 服务端缓存文件
-- -------------------------------------
CREATE TABLE IF NOT EXISTS `ft_server_cache_file` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `cache_file_id` VARCHAR(64) NOT NULL,
    `task_id` VARCHAR(64) NOT NULL DEFAULT '',
    `transfer_id` VARCHAR(64) NOT NULL DEFAULT '',
    `source_node_id` VARCHAR(64) NOT NULL DEFAULT '',
    `target_node_id` VARCHAR(64) NOT NULL DEFAULT '',
    `server_file_name` VARCHAR(512) NOT NULL DEFAULT '',
    `server_file_path` TEXT NOT NULL,
    `origin_file_name` VARCHAR(512) NOT NULL DEFAULT '',
    `file_size` BIGINT NOT NULL DEFAULT 0,
    `file_hash` VARCHAR(128) NOT NULL DEFAULT '',
    `status` VARCHAR(32) NOT NULL DEFAULT 'UPLOADING',
    `expire_at` DATETIME NULL,
    `created_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `updated_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    UNIQUE KEY `uk_ft_server_cache_file_cache_file_id` (`cache_file_id`),
    KEY `idx_ft_server_cache_file_transfer_id` (`transfer_id`),
    KEY `idx_ft_server_cache_file_status` (`status`),
    KEY `idx_ft_server_cache_file_expire_at` (`expire_at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

-- -------------------------------------
-- 9. 目录浏览日志
-- -------------------------------------
CREATE TABLE IF NOT EXISTS `ft_browse_log` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `request_id` VARCHAR(128) NOT NULL DEFAULT '',
    `operator_node_id` VARCHAR(64) NOT NULL DEFAULT '',
    `target_node_id` VARCHAR(64) NOT NULL DEFAULT '',
    `browse_type` VARCHAR(32) NOT NULL DEFAULT '',
    `browse_path` TEXT NULL,
    `result_code` VARCHAR(64) NOT NULL DEFAULT '',
    `message` VARCHAR(512) NOT NULL DEFAULT '',
    `created_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    KEY `idx_ft_browse_log_operator_node_id` (`operator_node_id`),
    KEY `idx_ft_browse_log_target_node_id` (`target_node_id`),
    KEY `idx_ft_browse_log_created_at` (`created_at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

-- -------------------------------------
-- 10. 仓库访问日志
-- -------------------------------------
CREATE TABLE IF NOT EXISTS `ft_repo_access_log` (
    `id` BIGINT NOT NULL AUTO_INCREMENT,
    `request_id` VARCHAR(128) NOT NULL DEFAULT '',
    `repo_id` VARCHAR(64) NOT NULL,
    `operator_node_id` VARCHAR(64) NOT NULL DEFAULT '',
    `access_type` VARCHAR(32) NOT NULL DEFAULT '',
    `access_path` TEXT NULL,
    `result_code` VARCHAR(64) NOT NULL DEFAULT '',
    `message` VARCHAR(512) NOT NULL DEFAULT '',
    `created_at` DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    KEY `idx_ft_repo_access_log_repo_id` (`repo_id`),
    KEY `idx_ft_repo_access_log_operator_node_id` (`operator_node_id`),
    KEY `idx_ft_repo_access_log_created_at` (`created_at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
