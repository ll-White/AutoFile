#pragma once

#include "FaDatabaseConfig.h"
#include "protocol/FaProtocolTypes.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlQuery>

namespace FileAuto {
namespace Server {

// FaTransferTaskService：传输任务状态服务，负责任务协商、分块状态、ACK、断点续传和 SERVER_CACHE 元数据。
class FaTransferTaskService : public QObject
{
    Q_OBJECT

public:
    // TransferInfo：传输任务运行信息，供服务端转发、通知和落库状态更新使用。
    struct TransferInfo
    {
        // 传输任务业务 ID。
        QString transferId;
        // 源节点 ID。
        QString sourceNodeId;
        // 目标节点 ID。
        QString targetNodeId;
        // 传输方向，例如 UPLOAD 或 DOWNLOAD。
        QString direction;
        // 传输模式，例如 RELAY 或 SERVER_CACHE。
        QString transferMode;
        // 文件名。
        QString fileName;
        // 源节点文件路径。
        QString sourcePath;
        // 目标节点落盘路径。
        QString targetPath;
        // 文件总大小。
        quint64 fileSize = 0;
        // 传输分块大小。
        int chunkSize = 1048576;
        // 当前任务状态。
        QString taskStatus;
        // 失败原因。
        QString failedReason;
        // SERVER_CACHE 缓存令牌。
        QString serverCacheToken;
        // SERVER_CACHE 服务端临时文件路径。
        QString serverCachePath;
    };

    // ChunkRetryInfo：分块重试上下文，用于超时扫描后重发或失败收敛。
    struct ChunkRetryInfo
    {
        // 传输任务业务 ID。
        QString transferId;
        // 传输模式。
        QString transferMode;
        // 源节点 ID。
        QString sourceNodeId;
        // 目标节点 ID。
        QString targetNodeId;
        // 源文件路径。
        QString sourcePath;
        // 目标文件路径。
        QString targetPath;
        // 文件名。
        QString fileName;
        // SERVER_CACHE 缓存令牌。
        QString serverCacheToken;
        // SERVER_CACHE 服务端临时文件路径。
        QString serverCachePath;
        // 文件总大小。
        quint64 fileSize = 0;
        // 任务级分块大小。
        int transferChunkSize = 1048576;
        // 分块序号。
        int chunkIndex = 0;
        // 分块在文件中的偏移。
        quint64 chunkOffset = 0;
        // 当前分块大小。
        int chunkSize = 0;
        // 当前已重试次数。
        int retryCount = 0;
        // 最大允许重试次数。
        int maxRetryCount = 0;
        // 重试所属阶段，例如 relay 或 server_cache_download。
        QString retryStage;
        // 失败原因。
        QString failedReason;
    };

    // 使用数据库配置创建传输任务服务。
    explicit FaTransferTaskService(const FaDatabaseConfig &config, QObject *parent = nullptr);
    // 关闭并释放当前服务持有的数据库连接。
    ~FaTransferTaskService();

    // 打开服务专用数据库连接。
    bool open();
    // 返回最近一次数据库或业务处理错误。
    QString lastError() const;
    // 清理已过期的 SERVER_CACHE 文件与元数据状态。
    bool cleanupExpiredServerCacheFiles();
    // 查找 RELAY 分块 ACK 超时但仍可重试的记录。
    bool findTimedOutChunkRetries(int timeoutSeconds,
                                  int maxRetryCount,
                                  int limit,
                                  QList<ChunkRetryInfo> *retries);
    // 标记分块重试通知已经发出。
    bool markChunkRetryNotified(const QString &transferId, int chunkIndex);
    // 查找并收敛超过重试次数的 RELAY 分块。
    bool failExceededChunkRetries(int timeoutSeconds,
                                  int maxRetryCount,
                                  int limit,
                                  QList<ChunkRetryInfo> *failedRetries);
    // 记录 SERVER_CACHE 下载分块已发送，等待目标 ACK。
    bool recordServerCacheDownloadChunkSent(const QString &transferId,
                                            int chunkIndex,
                                            quint64 offset,
                                            int chunkSize,
                                            const QString &checksum);
    // 查找 SERVER_CACHE 下载 ACK 超时但仍可重试的记录。
    bool findTimedOutServerCacheDownloadRetries(int timeoutSeconds,
                                                int maxRetryCount,
                                                int limit,
                                                QList<ChunkRetryInfo> *retries);
    // 查找并收敛超过重试次数的 SERVER_CACHE 下载分块。
    bool failExceededServerCacheDownloadRetries(int timeoutSeconds,
                                                int maxRetryCount,
                                                int limit,
                                                QList<ChunkRetryInfo> *failedRetries);
    // 查找 SERVER_CACHE 上传 ACK 超时但仍可重试的记录。
    bool findTimedOutServerCacheUploadRetries(int timeoutSeconds,
                                              int maxRetryCount,
                                              int limit,
                                              QList<ChunkRetryInfo> *retries);
    // 查找并收敛超过重试次数的 SERVER_CACHE 上传分块。
    bool failExceededServerCacheUploadRetries(int timeoutSeconds,
                                              int maxRetryCount,
                                              int limit,
                                              QList<ChunkRetryInfo> *failedRetries);

    // 处理传输创建请求并落库任务。
    bool handleCreate(const Protocol::MessageEnvelope &request,
                      const QString &boundNodeId,
                      Protocol::MessageEnvelope *response,
                      TransferInfo *transferInfo);
    // 处理目标节点的传输接受或拒绝响应。
    bool handleAcceptResponse(const Protocol::MessageEnvelope &response,
                              const QString &boundNodeId,
                              TransferInfo *transferInfo,
                              Protocol::MessageEnvelope *statusNotify);
    // 处理断点续传查询请求。
    bool handleResumeQuery(const Protocol::MessageEnvelope &request,
                           const QString &boundNodeId,
                           Protocol::MessageEnvelope *response);
    // 记录 RELAY 文件分块已发送。
    bool recordChunkSent(const Protocol::MessageEnvelope &chunk,
                         const QString &boundNodeId,
                         TransferInfo *transferInfo);
    // 记录 RELAY 文件分块 ACK。
    bool recordChunkAck(const Protocol::MessageEnvelope &ack,
                        const QString &boundNodeId,
                        TransferInfo *transferInfo);
    // 记录 SERVER_CACHE 上传分块并生成上传 ACK。
    bool recordServerCacheUploadChunk(const Protocol::MessageEnvelope &chunk,
                                      const QByteArray &payload,
                                      const QString &boundNodeId,
                                      TransferInfo *transferInfo,
                                      Protocol::MessageEnvelope *ack);
    // 准备 SERVER_CACHE 下载，返回缓存文件路径或错误响应。
    bool prepareServerCacheDownload(const Protocol::MessageEnvelope &request,
                                    const QString &boundNodeId,
                                    TransferInfo *transferInfo,
                                    QString *storagePath,
                                    Protocol::MessageEnvelope *errorResponse);
    // 记录 SERVER_CACHE 下载分块 ACK。
    bool recordServerCacheDownloadAck(const Protocol::MessageEnvelope &ack,
                                      const QString &boundNodeId,
                                      TransferInfo *transferInfo);

    // 处理传输取消请求，标记为 CANCELLED 并通知相关节点。
    bool handleCancel(const Protocol::MessageEnvelope &request,
                      const QString &boundNodeId,
                      Protocol::MessageEnvelope *response,
                      TransferInfo *transferInfo);

    // 根据创建请求生成目标节点的接受请求。
    Protocol::MessageEnvelope makeAcceptRequest(const Protocol::MessageEnvelope &createRequest,
                                                const TransferInfo &transferInfo) const;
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
    // 插入传输任务主记录。
    bool insertTransferTask(const TransferInfo &transferInfo);
    // 更新传输任务状态和失败原因。
    bool updateTransferStatus(const QString &transferId, const QString &status, const QString &failedReason);
    // 按传输 ID 加载任务信息。
    bool loadTransfer(const QString &transferId, TransferInfo *transferInfo);
    // 新增或更新分块状态。
    bool upsertChunkState(const QString &transferId,
                          int chunkIndex,
                          quint64 offset,
                          int chunkSize,
                          const QString &state,
                          const QString &checksum);
    // 收到 ACK 后更新分块与任务整体进度。
    bool updateProgressAfterAck(const QString &transferId,
                                int chunkIndex,
                                quint64 offset,
                                int chunkSize,
                                bool isLastChunk);
    // 插入 SERVER_CACHE 缓存文件元数据。
    bool insertServerCacheFile(const TransferInfo &transferInfo);
    // 加载 SERVER_CACHE 缓存文件元数据。
    bool loadServerCacheFile(const QString &transferId,
                             QString *cacheToken,
                             QString *storagePath,
                             QString *cacheStatus);
    // 更新 SERVER_CACHE 缓存文件状态。
    bool updateServerCacheFileStatus(const QString &transferId, const QString &status);
    // 将指定分块和任务标记为失败。
    bool failTransferChunk(const TransferInfo &transferInfo,
                           int chunkIndex,
                           quint64 offset,
                           int chunkSize,
                           const QString &reason);
    // 创建 SERVER_CACHE 缓存令牌。
    QString createServerCacheToken(const QString &transferId) const;
    // 计算 SERVER_CACHE 临时文件存储路径。
    QString serverCacheStoragePath(const QString &transferId, const QString &fileName) const;
    // 执行预编译 SQL，并统一记录错误上下文。
    bool execPrepared(QSqlQuery *query, const QString &context);
    // 创建传输任务业务 ID。
    QString createTransferId() const;
    // 将传输任务转换为响应 JSON。
    QJsonObject transferToJson(const TransferInfo &transferInfo) const;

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
