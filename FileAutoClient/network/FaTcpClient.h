#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtNetwork/QTcpSocket>

#include "protocol/FaProtocolTypes.h"

class QFileInfo;

namespace FileAuto {
namespace Client {

class FaTcpClient : public QObject
{
    Q_OBJECT

public:
    explicit FaTcpClient(QObject *parent = nullptr);

    void start(const QString &host,
               quint16 port,
               bool reportDemoChildren = false,
               const QString &nodeIdOverride = QString(),
               const QString &transferTargetNodeId = QString(),
               bool enableDemoTransfer = true,
               bool enableServerCacheDemo = false,
               bool enableResumeDemo = false);
    void sendJsonLine(const QByteArray &jsonLine);

private slots:
    void connectToServer();
    void onConnected();
    void onDisconnected();
    void onError(QAbstractSocket::SocketError socketError);
    void onReadyRead();
    void sendHeartbeat();
    void sendOnlineNodeListRequest();
    void sendNodeTreeRequest();
    void sendBrowseRootsRequest();
    void sendRepoRegisterRequest();
    void sendRepoListRequest();
    void sendRepoBrowseRequest(quint64 repoId);
    void sendRepoDisableRequest(quint64 repoId);
    void sendTransferCreateRequest();

private:
    struct TransferRuntime
    {
        QString transferId;
        QString sourcePath;
        QString targetPath;
        quint64 fileSize = 0;
        int chunkSize = 1024;
        int totalChunks = 0;
        int ackedChunks = 0;
        int uploadedChunks = 0;
        bool resumeQuerySent = false;
        QString transferMode;
        QString serverCacheToken;
    };

    void sendRegister();
    void handleEnvelope(const Protocol::MessageEnvelope &envelope);
    QString localLanIp() const;
    QJsonObject buildNodeJson() const;
    QJsonArray buildDemoChildren() const;
    bool isBrowseRequest(const QString &cmd) const;
    bool isBrowseResponse(const QString &cmd) const;
    void handleBrowseRequest(const Protocol::MessageEnvelope &request);
    void handleTransferAcceptRequest(const Protocol::MessageEnvelope &request);
    void handleFileChunk(const Protocol::MessageEnvelope &chunk);
    void handleFileChunkAck(const Protocol::MessageEnvelope &ack);
    void handleResumeQueryResponse(const Protocol::MessageEnvelope &response);
    void handleServerCacheUploadAck(const Protocol::MessageEnvelope &ack);
    void handleServerCacheDownloadChunk(const Protocol::MessageEnvelope &chunk);
    bool createDemoSourceFile(const QString &path, quint64 size);
    void sendFileChunks(const QString &transferId);
    void sendFileChunksFrom(const QString &transferId, int startChunk, int maxChunks = -1);
    void sendResumeQuery(const QString &transferId);
    void sendServerCacheUploadChunks(const QString &transferId);
    void sendServerCacheDownloadRequest(const QString &transferId);
    Protocol::MessageEnvelope makeBrowseResponse(const Protocol::MessageEnvelope &request,
                                                 const QString &responseCmd,
                                                 const QJsonObject &body) const;
    QJsonObject fileInfoToEntry(const QFileInfo &fileInfo) const;
    QJsonObject handleBrowseRootsBody(const Protocol::MessageEnvelope &request) const;
    QJsonObject handleBrowseListBody(const Protocol::MessageEnvelope &request) const;
    QJsonObject handleBrowseStatBody(const Protocol::MessageEnvelope &request) const;

    QString m_host;
    quint16 m_port = 0;
    QTcpSocket m_socket;
    QTimer m_reconnectTimer;
    QTimer m_heartbeatTimer;
    QByteArray m_buffer;
    QString m_nodeId;
    QString m_sessionId;
    int m_heartbeatIntervalSec = 3;
    bool m_reportDemoChildren = false;
    QString m_transferTargetNodeId;
    bool m_enableDemoTransfer = true;
    bool m_enableServerCacheDemo = false;
    bool m_enableResumeDemo = false;
    quint64 m_lastRepoId = 0;
    bool m_transferCreateSent = false;
    QHash<QString, TransferRuntime> m_transfers;
};

} // namespace Client
} // namespace FileAuto
