#pragma once

#include "protocol/FaProtocolTypes.h"

#include <QtCore/QObject>
#include <QtSql/QSqlDatabase>

namespace FileAuto {
namespace Server {

class FaTransferTaskService : public QObject
{
    Q_OBJECT

public:
    struct TransferInfo
    {
        QString transferId;
        QString sourceNodeId;
        QString targetNodeId;
        QString direction;
        QString transferMode;
        QString fileName;
        QString sourcePath;
        QString targetPath;
        quint64 fileSize = 0;
        int chunkSize = 1048576;
        QString taskStatus;
        QString serverCacheToken;
        QString serverCachePath;
    };

    explicit FaTransferTaskService(QObject *parent = nullptr);
    ~FaTransferTaskService();

    bool open();
    QString lastError() const;

    bool handleCreate(const Protocol::MessageEnvelope &request,
                      const QString &boundNodeId,
                      Protocol::MessageEnvelope *response,
                      TransferInfo *transferInfo);
    bool handleAcceptResponse(const Protocol::MessageEnvelope &response,
                              const QString &boundNodeId,
                              TransferInfo *transferInfo,
                              Protocol::MessageEnvelope *statusNotify);
    bool handleResumeQuery(const Protocol::MessageEnvelope &request,
                           const QString &boundNodeId,
                           Protocol::MessageEnvelope *response);
    bool recordChunkSent(const Protocol::MessageEnvelope &chunk,
                         const QString &boundNodeId,
                         TransferInfo *transferInfo);
    bool recordChunkAck(const Protocol::MessageEnvelope &ack,
                        const QString &boundNodeId,
                        TransferInfo *transferInfo);
    bool recordServerCacheUploadChunk(const Protocol::MessageEnvelope &chunk,
                                      const QString &boundNodeId,
                                      TransferInfo *transferInfo,
                                      Protocol::MessageEnvelope *ack);
    bool prepareServerCacheDownload(const Protocol::MessageEnvelope &request,
                                    const QString &boundNodeId,
                                    TransferInfo *transferInfo,
                                    QString *storagePath,
                                    Protocol::MessageEnvelope *errorResponse);
    bool recordServerCacheDownloadAck(const Protocol::MessageEnvelope &ack,
                                      const QString &boundNodeId,
                                      TransferInfo *transferInfo);

    Protocol::MessageEnvelope makeAcceptRequest(const Protocol::MessageEnvelope &createRequest,
                                                const TransferInfo &transferInfo) const;
    Protocol::MessageEnvelope makeErrorResponse(const Protocol::MessageEnvelope &request,
                                                const QString &rspCmd,
                                                int result,
                                                const QString &message) const;

private:
    Protocol::MessageEnvelope makeResponse(const Protocol::MessageEnvelope &request,
                                           const QString &rspCmd,
                                           const QJsonObject &body) const;
    bool insertTransferTask(const TransferInfo &transferInfo);
    bool updateTransferStatus(const QString &transferId, const QString &status, const QString &failedReason);
    bool loadTransfer(const QString &transferId, TransferInfo *transferInfo);
    bool upsertChunkState(const QString &transferId,
                          int chunkIndex,
                          quint64 offset,
                          int chunkSize,
                          const QString &state,
                          const QString &checksum);
    bool updateProgressAfterAck(const QString &transferId,
                                int chunkIndex,
                                quint64 offset,
                                int chunkSize,
                                bool isLastChunk);
    bool insertServerCacheFile(const TransferInfo &transferInfo);
    bool cleanupExpiredServerCacheFiles();
    bool loadServerCacheFile(const QString &transferId,
                             QString *cacheToken,
                             QString *storagePath,
                             QString *cacheStatus);
    bool updateServerCacheFileStatus(const QString &transferId, const QString &status);
    QString createServerCacheToken(const QString &transferId) const;
    QString serverCacheStoragePath(const QString &transferId, const QString &fileName) const;
    bool execPrepared(QSqlQuery *query, const QString &context);
    QString createTransferId() const;
    QJsonObject transferToJson(const TransferInfo &transferInfo) const;

    QSqlDatabase m_database;
    QString m_connectionName;
    QString m_lastError;
};

} // namespace Server
} // namespace FileAuto
