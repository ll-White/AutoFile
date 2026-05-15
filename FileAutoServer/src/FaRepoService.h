#pragma once

#include "FaDatabaseConfig.h"
#include "protocol/FaProtocolTypes.h"

#include <QtCore/QJsonArray>
#include <QtCore/QObject>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlQuery>

namespace FileAuto {
namespace Server {

// FaRepoService：仓库注册与访问控制服务，负责仓库元数据、可见范围和访问审计。
class FaRepoService : public QObject
{
    Q_OBJECT

public:
    // RepoInfo：仓库查询结果模型，用于权限校验和传输任务创建。
    struct RepoInfo
    {
        // 仓库主键 ID。
        quint64 repoId = 0;
        // 仓库显示名称。
        QString repoName;
        // 仓库所属节点 ID。
        QString ownerNodeId;
        // 仓库所属节点显示名称。
        QString ownerNodeName;
        // 仓库在所属节点上的共享根路径。
        QString sharePath;
        // 仓库状态，例如 ENABLED 或 DISABLED。
        QString repoStatus;
        // 是否公开可见。
        bool isPublic = true;
        // 仓库访问范围类型。
        QString scopeType;
        // 仓库描述。
        QString description;
        // 仓库访问范围值。
        QString accessScope;
    };

    // 使用数据库配置创建仓库服务。
    explicit FaRepoService(const FaDatabaseConfig &config, QObject *parent = nullptr);
    // 关闭并释放当前服务持有的数据库连接。
    ~FaRepoService();

    // 打开服务专用数据库连接。
    bool open();
    // 返回最近一次数据库或业务处理错误。
    QString lastError() const;

    // 处理仓库注册请求。
    bool handleRepoRegister(const Protocol::MessageEnvelope &request,
                            const QString &boundNodeId,
                            Protocol::MessageEnvelope *response);
    // 处理仓库禁用请求。
    bool handleRepoDisable(const Protocol::MessageEnvelope &request,
                           const QString &boundNodeId,
                           Protocol::MessageEnvelope *response);
    // 处理仓库列表查询请求，并按操作节点权限过滤。
    bool handleRepoList(const Protocol::MessageEnvelope &request,
                        const QString &operatorNodeId,
                        Protocol::MessageEnvelope *response);

    // 按仓库 ID 查询仓库信息。
    bool findRepo(quint64 repoId, RepoInfo *repoInfo);
    // 判断指定节点是否允许访问仓库。
    bool canAccessRepo(const RepoInfo &repoInfo, const QString &operatorNodeId) const;
    // 写入仓库访问审计日志。
    void insertRepoAccessLog(quint64 repoId,
                             const QString &operatorNodeId,
                             const QString &actionType,
                             const QString &requestId,
                             const QString &path,
                             int resultCode,
                             const QString &message);

    // 生成统一成功响应。
    Protocol::MessageEnvelope makeResponse(const Protocol::MessageEnvelope &request,
                                           const QString &rspCmd,
                                           const QJsonObject &body) const;
    // 生成统一错误响应。
    Protocol::MessageEnvelope makeErrorResponse(const Protocol::MessageEnvelope &request,
                                                const QString &rspCmd,
                                                int result,
                                                const QString &message) const;

private:
    // 执行预编译 SQL，并统一记录错误上下文。
    bool execPrepared(QSqlQuery *query, const QString &context);
    // 判断数据库查询行是否对操作节点可见。
    bool rowVisibleToNode(const QSqlQuery &query, const QString &operatorNodeId) const;
    // 查询节点指定字段值，用于租户或根网关范围匹配。
    bool nodeFieldValue(const QString &nodeId, const QString &fieldName, QString *value) const;
    // 判断仓库范围是否匹配节点字段。
    bool repoScopeMatchesNodeField(const RepoInfo &repoInfo,
                                   const QString &operatorNodeId,
                                   const QString &fieldName) const;
    // 将仓库查询行转换为响应 JSON。
    QJsonObject repoRowToJson(const QSqlQuery &query) const;
    // 生成仓库业务 ID。
    quint64 createRepoId() const;

    // 服务专用数据库连接。
    QSqlDatabase m_db;
    // 数据库连接配置。
    FaDatabaseConfig m_dbConfig;
    // Qt SQL 连接名称，析构时用于移除连接。
    QString m_strConnectionName;
    // 最近一次错误信息。
    QString m_strLastError;
};

} // 命名空间 Server
} // 命名空间 FileAuto
