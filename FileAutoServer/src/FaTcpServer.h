#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtNetwork/QTcpServer>

#include "protocol/FaBinaryFrameCodec.h"
#include "protocol/FaProtocolTypes.h"
#include "FaTransferTaskService.h"

namespace FileAuto {
namespace Server {

class FaClientConnection;
class FaNodeRegistryService;
class FaRepoService;

// FaTcpServer：云中心 TCP 服务入口，负责连接管理、命令分发、转发与定时维护。
class FaTcpServer : public QObject
{
    Q_OBJECT

public:
    // TransferRetryOptions：传输重试、心跳超时和缓存清理的运行参数。
    struct TransferRetryOptions
    {
        // 传输重试扫描周期，单位秒。
        int scanIntervalSeconds = 5;
        // 分块 ACK 超时时间，单位秒。
        int ackTimeoutSeconds = 10;
        // 单个分块最大重试次数。
        int maxRetryCount = 3;
        // 单次扫描最多处理的重试记录数。
        int batchLimit = 32;
        // SERVER_CACHE 过期清理周期，单位秒。
        int cacheCleanupIntervalSeconds = 60;
    };

    // 注入节点、仓库和传输任务服务。
    explicit FaTcpServer(FaNodeRegistryService *nodeRegistryService,
                         FaRepoService *repoService,
                         FaTransferTaskService *transferTaskService,
                         QObject *parent = nullptr);

    // 设置传输重试与清理参数。
    void setTransferRetryOptions(const TransferRetryOptions &options);
    // 返回当前传输重试与清理参数。
    TransferRetryOptions transferRetryOptions() const;
    // 监听指定 TCP 端口。
    bool start(quint16 port);
    // 停止监听并断开所有客户端连接。
    void stop();

private slots:
    // 接收新客户端连接。
    void slotNewConnection();
    // 处理客户端发来的 JSON 行消息。
    void slotJsonLineReceived(FileAuto::Server::FaClientConnection *connection, const QByteArray &line);
    // 处理客户端发来的二进制帧。
    void slotBinaryFrameReceived(FileAuto::Server::FaClientConnection *connection,
                               FileAuto::Protocol::FaBinaryFrameCodec::FrameType frameType,
                               const FileAuto::Protocol::MessageEnvelope &envelope,
                               const QByteArray &payload);
    // 清理断开客户端的连接映射。
    void slotClientDisconnected(FileAuto::Server::FaClientConnection *connection);
    // 定时扫描心跳超时会话。
    void slotHeartbeatTimeoutScan();
    // 定时清理过期 SERVER_CACHE 文件。
    void slotServerCacheCleanup();
    // 定时扫描分块 ACK 超时并触发重试或失败收敛。
    void slotTransferRetryScan();

private:
    // PendingBrowseRequest：等待目标节点返回的普通目录浏览请求上下文。
    struct PendingBrowseRequest
    {
        // 发起请求的源连接。
        FaClientConnection *sourceConnection = nullptr;
        // 发起浏览的操作节点 ID。
        QString operatorNodeId;
        // 被浏览的目标节点 ID。
        QString targetNodeId;
        // 浏览命令类型。
        QString browseCmd;
        // 浏览路径。
        QString path;
    };

    // PendingRepoBrowseRequest：等待仓库 owner 节点返回的仓库浏览请求上下文。
    struct PendingRepoBrowseRequest
    {
        // 发起请求的源连接。
        FaClientConnection *sourceConnection = nullptr;
        // 仓库 ID。
        quint64 repoId = 0;
        // 发起浏览的操作节点 ID。
        QString operatorNodeId;
        // 仓库所属节点 ID。
        QString ownerNodeId;
        // 仓库内相对路径。
        QString repoPath;
        // 仓库 owner 节点上的实际物理路径。
        QString physicalPath;
    };

    // 判断命令是否为目录浏览请求。
    bool isBrowseRequest(const QString &cmd) const;
    // 判断命令是否为目录浏览响应。
    bool isBrowseResponse(const QString &cmd) const;
    // 根据浏览请求命令返回对应响应命令。
    QString browseResponseCmd(const QString &requestCmd) const;
    // 校验并转发普通目录浏览请求。
    bool forwardBrowseRequest(FaClientConnection *connection, const Protocol::MessageEnvelope &envelope);
    // 将普通目录浏览响应转回请求源节点。
    bool forwardBrowseResponse(const Protocol::MessageEnvelope &envelope);
    // 校验仓库权限并转发仓库浏览请求。
    bool handleRepoBrowseRequest(FaClientConnection *connection, const Protocol::MessageEnvelope &envelope);
    // 将仓库浏览响应转回请求源节点。
    bool forwardRepoBrowseResponse(const Protocol::MessageEnvelope &envelope);
    // 校验传输任务创建权限。
    bool authorizeTransferCreate(FaClientConnection *connection,
                                 const Protocol::MessageEnvelope &envelope,
                                 Protocol::MessageEnvelope *response);
    // 将仓库下载请求转换为 owner 到请求节点的传输任务。
    bool prepareRepoDownloadTransfer(FaClientConnection *connection,
                                     Protocol::MessageEnvelope *envelope,
                                     Protocol::MessageEnvelope *response);
    // 拼接仓库共享根路径与仓库内相对路径。
    QString joinRepoPath(const QString &sharePath, const QString &repoPath) const;
    // 向目标节点发送传输就绪通知。
    void sendTransferReadyNotify(FaClientConnection *connection,
                                 const FaTransferTaskService::TransferInfo &transferInfo,
                                 const QString &requestId);
    // 处理 SERVER_CACHE 上传分块。
    void handleServerCacheUploadChunk(FaClientConnection *connection,
                                      const Protocol::MessageEnvelope &envelope,
                                      const QByteArray &payload);
    // 向目标节点发送 SERVER_CACHE 下载分块。
    bool sendServerCacheDownloadChunk(FaClientConnection *connection,
                                      const FaTransferTaskService::TransferInfo &transferInfo,
                                      const QByteArray &payload,
                                      int chunkIndex,
                                      quint64 offset,
                                      bool isLastChunk,
                                      const QString &requestId);
    // 重发超时未 ACK 的 SERVER_CACHE 下载分块。
    bool resendServerCacheDownloadChunk(const FaTransferTaskService::ChunkRetryInfo &retryInfo);
    // 按连接协商能力发送 ACK，优先使用二进制 ACK。
    void sendAckToConnection(FaClientConnection *connection,
                             const Protocol::MessageEnvelope &ack) const;
    // 生成分块重试通知。
    Protocol::MessageEnvelope makeChunkRetryNotify(const FaTransferTaskService::ChunkRetryInfo &retryInfo) const;
    // 生成传输失败通知。
    Protocol::MessageEnvelope makeTransferFailedNotify(const FaTransferTaskService::ChunkRetryInfo &retryInfo,
                                                       const QString &toNodeId) const;
    // 通知源节点和目标节点传输失败。
    void notifyTransferFailed(const FaTransferTaskService::TransferInfo &transferInfo,
                              int chunkIndex,
                              quint64 offset,
                              int chunkSize,
                              const QString &reason);

    // Qt TCP 监听服务。
    QTcpServer m_tcpServer;
    // 心跳超时扫描定时器。
    QTimer m_timerHeartbeatTimeout;
    // SERVER_CACHE 过期清理定时器。
    QTimer m_timerServerCacheCleanup;
    // 传输重试扫描定时器。
    QTimer m_timerTransferRetry;
    // 当前仍存活的客户端连接列表。
    QList<FaClientConnection *> m_listConnections;
    // 节点 ID 到连接的映射。
    QHash<QString, FaClientConnection *> m_mapNodeConnections;
    // 会话 ID 到连接的映射。
    QHash<QString, FaClientConnection *> m_mapSessionConnections;
    // 等待返回的普通目录浏览请求。
    QHash<QString, PendingBrowseRequest> m_mapPendingBrowseRequests;
    // 等待返回的仓库浏览请求。
    QHash<QString, PendingRepoBrowseRequest> m_mapPendingRepoBrowseRequests;
    // 节点注册与在线状态服务。
    FaNodeRegistryService *m_pNodeRegistryService = nullptr;
    // 仓库元数据与权限服务。
    FaRepoService *m_pRepoService = nullptr;
    // 传输任务状态服务。
    FaTransferTaskService *m_pTransferTaskService = nullptr;
    // 当前传输重试和清理参数。
    TransferRetryOptions m_retryOptions;
};

} // 命名空间 Server
} // 命名空间 FileAuto
