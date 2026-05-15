#pragma once

#include "FaDatabaseConfig.h"
#include "protocol/FaProtocolTypes.h"

#include <QtCore/QJsonArray>
#include <QtCore/QObject>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlQuery>

namespace FileAuto {
namespace Server {

// FaNodeRegistryService：节点注册与在线状态服务，负责鉴权、会话、心跳、节点树和浏览权限边界。
class FaNodeRegistryService : public QObject
{
    Q_OBJECT

public:
    // 使用数据库配置创建节点注册服务。
    explicit FaNodeRegistryService(const FaDatabaseConfig &config, QObject *parent = nullptr);
    // 关闭并释放当前服务持有的数据库连接。
    ~FaNodeRegistryService();

    // 打开服务专用数据库连接。
    bool open();
    // 返回最近一次数据库或业务处理错误。
    QString lastError() const;
    // 设置节点注册时必须匹配的访问票据。
    void setExpectedAuthToken(const QString &token);
    // 设置当前服务端要求的 ACK 协议版本。
    void setAckProtocolVersion(int version);
    // 返回当前服务端 ACK 协议版本。
    int ackProtocolVersion() const;

    // 处理节点注册请求，写入节点、会话和协商协议响应。
    bool handleRegister(const Protocol::MessageEnvelope &request,
                        const QString &remoteIp,
                        quint16 remotePort,
                        Protocol::MessageEnvelope *response,
                        QString *registeredNodeId,
                        QString *registeredSessionId);

    // 处理节点心跳请求，刷新在线状态并写入心跳日志。
    bool handleHeartbeat(const Protocol::MessageEnvelope &request,
                         const QString &boundNodeId,
                         const QString &boundSessionId,
                         Protocol::MessageEnvelope *response);

    // 处理在线节点列表查询。
    bool handleOnlineNodeList(const Protocol::MessageEnvelope &request,
                              Protocol::MessageEnvelope *response);

    // 处理节点树查询。
    bool handleNodeTree(const Protocol::MessageEnvelope &request,
                        Protocol::MessageEnvelope *response);

    // 将指定会话标记为离线。
    void markOffline(const QString &nodeId, const QString &sessionId, const QString &reason);
    // 扫描并标记心跳超时的节点会话。
    void markHeartbeatTimeouts(int timeoutSeconds);

    // 写入目录浏览审计日志。
    void insertBrowseLog(const QString &requestId,
                         const QString &operatorNodeId,
                         const QString &targetNodeId,
                         const QString &browseCmd,
                         const QString &path,
                         int resultCode,
                         const QString &message);
    // 写入通用命令审计日志，并对敏感字段做脱敏。
    void insertCommandLog(const Protocol::MessageEnvelope &request,
                          int resultCode,
                          const QString &message);
    // 判断节点是否具备指定能力。
    bool hasNodeCapability(const QString &nodeId, const QString &capability);
    // 判断节点是否允许访问指定本地路径。
    bool isBrowsePathAllowed(const QString &nodeId, const QString &path);

    // 生成统一错误响应。
    Protocol::MessageEnvelope makeErrorResponse(const Protocol::MessageEnvelope &request,
                                                const QString &rspCmd,
                                                int result,
                                                const QString &message) const;

private:
    // 生成统一成功响应。
    Protocol::MessageEnvelope makeResponse(const Protocol::MessageEnvelope &request,
                                           const QString &rspCmd,
                                           const QJsonObject &body) const;
    // 新增或更新主节点元数据。
    bool upsertNode(const QJsonObject &node);
    // 批量新增或更新子节点元数据。
    bool upsertChildNodes(const QString &parentNodeId, const QJsonArray &children);
    // 新增或更新单个子节点元数据。
    bool upsertChildNode(const QString &parentNodeId, const QJsonObject &child);
    // 写入一次注册会话记录。
    bool insertSession(const QString &sessionId,
                       const QJsonObject &node,
                       const QString &remoteIp,
                       quint16 remotePort);
    // 写入心跳日志。
    bool insertHeartbeatLog(const Protocol::MessageEnvelope &request, const QString &nodeId, const QString &sessionId);
    // 查询在线节点列表。
    QJsonArray queryOnlineNodes(const QJsonObject &filter, int *total);
    // 查询节点树结构。
    QJsonArray queryTreeNodes(bool includeOffline, int *total);
    // 校验注册请求中的访问票据。
    bool validateToken(const QJsonObject &auth) const;
    // 将 JSON 数组压缩为数据库存储字符串。
    QString jsonArrayToCompactString(const QJsonArray &array) const;
    // 将数据库中的数组字符串还原为 JSON 数组。
    QJsonArray compactStringToJsonArray(const QString &jsonText) const;
    // 读取节点最近一次上报的浏览根目录列表。
    QJsonArray latestBrowseRoots(const QString &nodeId);
    // 归一化路径策略比较用字符串。
    QString normalizedPolicyPath(const QString &path) const;
    // 执行预编译 SQL，并统一记录错误上下文。
    bool execPrepared(QSqlQuery *query, const QString &context);

    // 服务专用数据库连接。
    QSqlDatabase m_db;
    // 数据库连接配置。
    FaDatabaseConfig m_dbConfig;
    // Qt SQL 连接名称，析构时用于移除连接。
    QString m_strConnectionName;
    // 最近一次错误信息。
    QString m_strLastError;
    // 期望的注册访问票据。
    QString m_strExpectedAuthToken;
    // 当前服务端要求的 ACK 协议版本。
    int m_nAckProtocolVersion = Protocol::AckProtocol::CurrentVersion;
};

} // 命名空间 Server
} // 命名空间 FileAuto
