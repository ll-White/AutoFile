#pragma once

#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtNetwork/QTcpServer>

#include "protocol/FaProtocolTypes.h"

namespace FileAuto {
namespace Server {

class FaClientConnection;
class FaNodeRegistryService;
class FaRepoService;
class FaTransferTaskService;

class FaTcpServer : public QObject
{
    Q_OBJECT

public:
    explicit FaTcpServer(FaNodeRegistryService *nodeRegistryService,
                         FaRepoService *repoService,
                         FaTransferTaskService *transferTaskService,
                         QObject *parent = nullptr);

    bool start(quint16 port);
    void stop();

private slots:
    void onNewConnection();
    void onJsonLineReceived(FileAuto::Server::FaClientConnection *connection, const QByteArray &line);
    void onClientDisconnected(FileAuto::Server::FaClientConnection *connection);
    void onHeartbeatTimeoutScan();

private:
    struct PendingBrowseRequest
    {
        FaClientConnection *sourceConnection = nullptr;
        QString operatorNodeId;
        QString targetNodeId;
        QString browseCmd;
        QString path;
    };

    struct PendingRepoBrowseRequest
    {
        FaClientConnection *sourceConnection = nullptr;
        quint64 repoId = 0;
        QString operatorNodeId;
        QString ownerNodeId;
        QString repoPath;
        QString physicalPath;
    };

    bool isBrowseRequest(const QString &cmd) const;
    bool isBrowseResponse(const QString &cmd) const;
    QString browseResponseCmd(const QString &requestCmd) const;
    bool forwardBrowseRequest(FaClientConnection *connection, const Protocol::MessageEnvelope &envelope);
    bool forwardBrowseResponse(const Protocol::MessageEnvelope &envelope);
    bool handleRepoBrowseRequest(FaClientConnection *connection, const Protocol::MessageEnvelope &envelope);
    bool forwardRepoBrowseResponse(const Protocol::MessageEnvelope &envelope);
    QString joinRepoPath(const QString &sharePath, const QString &repoPath) const;

    QTcpServer m_server;
    QTimer m_heartbeatTimeoutTimer;
    QList<FaClientConnection *> m_connections;
    QHash<QString, FaClientConnection *> m_nodeConnections;
    QHash<QString, FaClientConnection *> m_sessionConnections;
    QHash<QString, PendingBrowseRequest> m_pendingBrowseRequests;
    QHash<QString, PendingRepoBrowseRequest> m_pendingRepoBrowseRequests;
    FaNodeRegistryService *m_nodeRegistryService = nullptr;
    FaRepoService *m_repoService = nullptr;
    FaTransferTaskService *m_transferTaskService = nullptr;
};

} // namespace Server
} // namespace FileAuto
