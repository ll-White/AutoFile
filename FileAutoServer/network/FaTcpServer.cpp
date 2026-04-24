#include "FaTcpServer.h"

#include "FaClientConnection.h"
#include "log/FaLogger.h"
#include "protocol/FaJsonUtil.h"
#include "service/FaNodeRegistryService.h"
#include "service/FaRepoService.h"
#include "service/FaTransferTaskService.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QCryptographicHash>
#include <QtCore/QVariant>

namespace FileAuto {
namespace Server {

FaTcpServer::FaTcpServer(FaNodeRegistryService *nodeRegistryService,
                         FaRepoService *repoService,
                         FaTransferTaskService *transferTaskService,
                         QObject *parent)
    : QObject(parent)
    , m_nodeRegistryService(nodeRegistryService)
    , m_repoService(repoService)
    , m_transferTaskService(transferTaskService)
{
    connect(&m_server, &QTcpServer::newConnection, this, &FaTcpServer::onNewConnection);
    m_heartbeatTimeoutTimer.setInterval(5000);
    connect(&m_heartbeatTimeoutTimer, &QTimer::timeout, this, &FaTcpServer::onHeartbeatTimeoutScan);
}

bool FaTcpServer::start(quint16 port)
{
    if (m_server.isListening()) {
        return true;
    }

    if (!m_server.listen(QHostAddress::Any, port)) {
        FaLogger::error(QStringLiteral("tcp server listen failed: %1").arg(m_server.errorString()));
        return false;
    }

    FaLogger::info(QStringLiteral("tcp server listening on port %1").arg(port));
    m_heartbeatTimeoutTimer.start();
    return true;
}

void FaTcpServer::stop()
{
    for (FaClientConnection *connection : m_connections) {
        connection->deleteLater();
    }
    m_connections.clear();
    m_heartbeatTimeoutTimer.stop();
    m_server.close();
}

void FaTcpServer::onNewConnection()
{
    while (m_server.hasPendingConnections()) {
        QTcpSocket *socket = m_server.nextPendingConnection();
        FaClientConnection *connection = new FaClientConnection(socket, this);
        m_connections.append(connection);

        connect(connection, &FaClientConnection::jsonLineReceived,
                this, &FaTcpServer::onJsonLineReceived);
        connect(connection, &FaClientConnection::disconnected,
                this, &FaTcpServer::onClientDisconnected);

        FaLogger::info(QStringLiteral("client connected: %1").arg(connection->peerName()));
    }
}

void FaTcpServer::onJsonLineReceived(FaClientConnection *connection, const QByteArray &line)
{
    Protocol::MessageEnvelope envelope;
    QString errorMessage;
    if (!Protocol::FaJsonUtil::parseEnvelope(line, &envelope, &errorMessage)) {
        FaLogger::warn(QStringLiteral("bad json packet from %1: %2")
                           .arg(connection->peerName(), errorMessage));
        return;
    }

    FaLogger::info(QStringLiteral("recv cmd=%1 request_id=%2 from=%3 peer=%4")
                       .arg(envelope.header.cmd,
                            envelope.header.requestId,
                            envelope.header.fromNodeId,
                            connection->peerName()));
    m_nodeRegistryService->insertCommandLog(envelope, 0, QStringLiteral("received"));

    if (envelope.header.cmd != QString::fromLatin1(Protocol::Command::NodeRegisterReq) &&
        (connection->nodeId().isEmpty() || envelope.header.fromNodeId != connection->nodeId())) {
        m_nodeRegistryService->insertCommandLog(envelope,
                                                Protocol::ErrorCode::InvalidSession,
                                                QStringLiteral("message node is not bound to connection"));
        Protocol::MessageEnvelope error = m_nodeRegistryService->makeErrorResponse(
            envelope,
            QString::fromLatin1(Protocol::Command::Unknown),
            Protocol::ErrorCode::InvalidSession,
            QStringLiteral("message node is not bound to connection"));
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return;
    }

    if (isBrowseResponse(envelope.header.cmd)) {
        if (!forwardRepoBrowseResponse(envelope) && !forwardBrowseResponse(envelope)) {
            FaLogger::warn(QStringLiteral("unmatched browse response request_id=%1").arg(envelope.header.requestId));
        }
        return;
    }

    if (isBrowseRequest(envelope.header.cmd)) {
        if (!forwardBrowseRequest(connection, envelope)) {
            Protocol::MessageEnvelope error = m_nodeRegistryService->makeErrorResponse(
                envelope,
                browseResponseCmd(envelope.header.cmd),
                Protocol::ErrorCode::NodeNotRegistered,
                QStringLiteral("target node is not connected"));
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        }
        return;
    }

    Protocol::MessageEnvelope response;
    bool handled = false;
    QString registeredNodeId;
    QString registeredSessionId;

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeRegisterReq)) {
        handled = m_nodeRegistryService->handleRegister(envelope,
                                                        connection->peerAddressString(),
                                                        connection->peerPort(),
                                                        &response,
                                                        &registeredNodeId,
                                                        &registeredSessionId);
        if (!registeredNodeId.isEmpty() && !registeredSessionId.isEmpty()) {
            connection->bindNodeSession(registeredNodeId, registeredSessionId);
            m_nodeConnections.insert(registeredNodeId, connection);
            m_sessionConnections.insert(registeredSessionId, connection);
        }
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeHeartbeatReq)) {
        handled = m_nodeRegistryService->handleHeartbeat(envelope,
                                                         connection->nodeId(),
                                                         connection->sessionId(),
                                                         &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::OnlineNodeListReq) ||
               envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeListReq)) {
        handled = m_nodeRegistryService->handleOnlineNodeList(envelope, &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeTreeReq)) {
        handled = m_nodeRegistryService->handleNodeTree(envelope, &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoRegisterReq)) {
        handled = m_repoService->handleRepoRegister(envelope, connection->nodeId(), &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoDisableReq)) {
        handled = m_repoService->handleRepoDisable(envelope, connection->nodeId(), &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoListReq)) {
        handled = m_repoService->handleRepoList(envelope, &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoBrowseReq)) {
        if (!handleRepoBrowseRequest(connection, envelope)) {
            response = m_repoService->makeErrorResponse(envelope,
                                                        QString::fromLatin1(Protocol::Command::RepoBrowseRsp),
                                                        Protocol::ErrorCode::RepoUnavailable,
                                                        QStringLiteral("repo owner node is not connected"));
            handled = true;
        }
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::TransferCreateReq)) {
        FaTransferTaskService::TransferInfo transferInfo;
        handled = m_transferTaskService->handleCreate(envelope, connection->nodeId(), &response, &transferInfo);
        if (response.body.value(QStringLiteral("result")).toInt() == Protocol::ErrorCode::Success) {
            FaClientConnection *targetConnection = m_nodeConnections.value(transferInfo.targetNodeId, nullptr);
            if (transferInfo.transferMode == QStringLiteral("RELAY") && targetConnection) {
                targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(
                    m_transferTaskService->makeAcceptRequest(envelope, transferInfo)));
            }
        }
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::TransferAcceptRsp)) {
        FaTransferTaskService::TransferInfo transferInfo;
        Protocol::MessageEnvelope statusNotify;
        m_transferTaskService->handleAcceptResponse(envelope, connection->nodeId(), &transferInfo, &statusNotify);
        FaClientConnection *sourceConnection = m_nodeConnections.value(transferInfo.sourceNodeId, nullptr);
        if (sourceConnection) {
            sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(statusNotify));
        }
        return;
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileTransferResumeQueryReq)) {
        handled = m_transferTaskService->handleResumeQuery(envelope, connection->nodeId(), &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheUploadChunk)) {
        FaTransferTaskService::TransferInfo transferInfo;
        Protocol::MessageEnvelope uploadAck;
        if (m_transferTaskService->recordServerCacheUploadChunk(envelope, connection->nodeId(), &transferInfo, &uploadAck)) {
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(uploadAck));
        }
        return;
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheDownloadReq)) {
        FaTransferTaskService::TransferInfo transferInfo;
        QString storagePath;
        Protocol::MessageEnvelope errorResponse;
        if (!m_transferTaskService->prepareServerCacheDownload(envelope, connection->nodeId(), &transferInfo, &storagePath, &errorResponse)) {
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(errorResponse));
            return;
        }

        QFile file(storagePath);
        if (!file.open(QIODevice::ReadOnly)) {
            Protocol::MessageEnvelope error = m_transferTaskService->makeErrorResponse(
                envelope,
                QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk),
                Protocol::ErrorCode::InternalError,
                QStringLiteral("open server cache file failed"));
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
            return;
        }

        int chunkIndex = 0;
        quint64 offset = 0;
        while (!file.atEnd()) {
            const QByteArray payload = file.read(transferInfo.chunkSize);
            const bool isLastChunk = file.atEnd();
            const QByteArray checksum = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();

            Protocol::MessageEnvelope chunk;
            chunk.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                                  QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk),
                                                  QStringLiteral("cloud"),
                                                  connection->nodeId(),
                                                  false);
            chunk.header.requestId = envelope.header.requestId;
            chunk.header.sessionId = connection->sessionId();
            chunk.header.routePath = QStringList() << QStringLiteral("cloud") << connection->nodeId();
            chunk.body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
            chunk.body.insert(QStringLiteral("transfer_id"), transferInfo.transferId);
            chunk.body.insert(QStringLiteral("cache_token"), transferInfo.serverCacheToken);
            chunk.body.insert(QStringLiteral("target_path"), transferInfo.targetPath);
            chunk.body.insert(QStringLiteral("chunk_index"), chunkIndex);
            chunk.body.insert(QStringLiteral("chunk_offset"), QString::number(offset));
            chunk.body.insert(QStringLiteral("chunk_size"), payload.size());
            chunk.body.insert(QStringLiteral("file_size"), QString::number(transferInfo.fileSize));
            chunk.body.insert(QStringLiteral("is_last_chunk"), isLastChunk);
            chunk.body.insert(QStringLiteral("chunk_checksum"), QString::fromLatin1(checksum));
            chunk.body.insert(QStringLiteral("payload_base64"), QString::fromLatin1(payload.toBase64()));
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(chunk));

            offset += static_cast<quint64>(payload.size());
            ++chunkIndex;
        }
        return;
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheDownloadAck)) {
        FaTransferTaskService::TransferInfo transferInfo;
        m_transferTaskService->recordServerCacheDownloadAck(envelope, connection->nodeId(), &transferInfo);
        return;
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunk)) {
        FaTransferTaskService::TransferInfo transferInfo;
        if (m_transferTaskService->recordChunkSent(envelope, connection->nodeId(), &transferInfo)) {
            FaClientConnection *targetConnection = m_nodeConnections.value(transferInfo.targetNodeId, nullptr);
            if (targetConnection) {
                targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
            }
        }
        return;
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunkAck)) {
        FaTransferTaskService::TransferInfo transferInfo;
        if (m_transferTaskService->recordChunkAck(envelope, connection->nodeId(), &transferInfo)) {
            FaClientConnection *sourceConnection = m_nodeConnections.value(transferInfo.sourceNodeId, nullptr);
            if (sourceConnection) {
                sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
            }
        }
        return;
    } else {
        response = m_nodeRegistryService->makeErrorResponse(
            envelope,
            QString::fromLatin1(Protocol::Command::Unknown),
            Protocol::ErrorCode::InvalidParam,
            QStringLiteral("unsupported command"));
        handled = true;
    }

    if (handled) {
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(response));
    }
}

void FaTcpServer::onClientDisconnected(FaClientConnection *connection)
{
    if (!connection->sessionId().isEmpty()) {
        m_sessionConnections.remove(connection->sessionId());
        m_nodeRegistryService->markOffline(connection->nodeId(), connection->sessionId(), QStringLiteral("tcp disconnected"));
    }
    if (!connection->nodeId().isEmpty()) {
        m_nodeConnections.remove(connection->nodeId());
    }
    m_connections.removeAll(connection);
    connection->deleteLater();
}

void FaTcpServer::onHeartbeatTimeoutScan()
{
    if (m_nodeRegistryService) {
        m_nodeRegistryService->markHeartbeatTimeouts(10);
    }
}

bool FaTcpServer::isBrowseRequest(const QString &cmd) const
{
    return cmd == QString::fromLatin1(Protocol::Command::BrowseRootsReq) ||
           cmd == QString::fromLatin1(Protocol::Command::BrowseListReq) ||
           cmd == QString::fromLatin1(Protocol::Command::BrowseStatReq);
}

bool FaTcpServer::isBrowseResponse(const QString &cmd) const
{
    return cmd == QString::fromLatin1(Protocol::Command::BrowseRootsRsp) ||
           cmd == QString::fromLatin1(Protocol::Command::BrowseListRsp) ||
           cmd == QString::fromLatin1(Protocol::Command::BrowseStatRsp);
}

QString FaTcpServer::browseResponseCmd(const QString &requestCmd) const
{
    if (requestCmd == QString::fromLatin1(Protocol::Command::BrowseRootsReq)) {
        return QString::fromLatin1(Protocol::Command::BrowseRootsRsp);
    }
    if (requestCmd == QString::fromLatin1(Protocol::Command::BrowseListReq)) {
        return QString::fromLatin1(Protocol::Command::BrowseListRsp);
    }
    if (requestCmd == QString::fromLatin1(Protocol::Command::BrowseStatReq)) {
        return QString::fromLatin1(Protocol::Command::BrowseStatRsp);
    }
    return QString::fromLatin1(Protocol::Command::Unknown);
}

bool FaTcpServer::forwardBrowseRequest(FaClientConnection *connection, const Protocol::MessageEnvelope &envelope)
{
    const QString targetNodeId = envelope.body.value(QStringLiteral("target_node_id")).toString();
    FaClientConnection *targetConnection = m_nodeConnections.value(targetNodeId, nullptr);
    if (!targetConnection) {
        return false;
    }

    PendingBrowseRequest pending;
    pending.sourceConnection = connection;
    pending.operatorNodeId = connection->nodeId();
    pending.targetNodeId = targetNodeId;
    pending.browseCmd = envelope.header.cmd;
    pending.path = envelope.body.value(QStringLiteral("path")).toString();
    m_pendingBrowseRequests.insert(envelope.header.requestId, pending);

    targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
    return true;
}

bool FaTcpServer::forwardBrowseResponse(const Protocol::MessageEnvelope &envelope)
{
    if (!m_pendingBrowseRequests.contains(envelope.header.requestId)) {
        return false;
    }

    const PendingBrowseRequest pending = m_pendingBrowseRequests.take(envelope.header.requestId);
    if (!pending.sourceConnection) {
        return false;
    }

    const int resultCode = envelope.body.value(QStringLiteral("result")).toInt(Protocol::ErrorCode::InternalError);
    const QString message = envelope.body.value(QStringLiteral("message")).toString();
    m_nodeRegistryService->insertBrowseLog(envelope.header.requestId,
                                           pending.operatorNodeId,
                                           pending.targetNodeId,
                                           pending.browseCmd,
                                           pending.path,
                                           resultCode,
                                           message);
    pending.sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
    return true;
}

bool FaTcpServer::handleRepoBrowseRequest(FaClientConnection *connection, const Protocol::MessageEnvelope &envelope)
{
    const quint64 repoId = envelope.body.value(QStringLiteral("repo_id")).toVariant().toULongLong();
    const QString repoPath = envelope.body.value(QStringLiteral("path")).toString(QStringLiteral("/"));
    FaRepoService::RepoInfo repoInfo;
    if (repoId == 0 || !m_repoService->findRepo(repoId, &repoInfo)) {
        Protocol::MessageEnvelope error = m_repoService->makeErrorResponse(envelope,
                                                                           QString::fromLatin1(Protocol::Command::RepoBrowseRsp),
                                                                           Protocol::ErrorCode::RepoNotFound,
                                                                           QStringLiteral("repo not found"));
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return true;
    }

    if (repoInfo.repoStatus != QStringLiteral("enabled")) {
        Protocol::MessageEnvelope error = m_repoService->makeErrorResponse(envelope,
                                                                           QString::fromLatin1(Protocol::Command::RepoBrowseRsp),
                                                                           Protocol::ErrorCode::RepoUnavailable,
                                                                           QStringLiteral("repo unavailable"));
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return true;
    }

    FaClientConnection *ownerConnection = m_nodeConnections.value(repoInfo.ownerNodeId, nullptr);
    if (!ownerConnection) {
        return false;
    }

    const QString physicalPath = joinRepoPath(repoInfo.sharePath, repoPath);
    PendingRepoBrowseRequest pending;
    pending.sourceConnection = connection;
    pending.repoId = repoId;
    pending.operatorNodeId = connection->nodeId();
    pending.ownerNodeId = repoInfo.ownerNodeId;
    pending.repoPath = repoPath;
    pending.physicalPath = physicalPath;
    m_pendingRepoBrowseRequests.insert(envelope.header.requestId, pending);

    Protocol::MessageEnvelope browseRequest = envelope;
    browseRequest.header.cmd = QString::fromLatin1(Protocol::Command::BrowseListReq);
    browseRequest.header.toNodeId = repoInfo.ownerNodeId;
    browseRequest.body = QJsonObject();
    browseRequest.body.insert(QStringLiteral("target_node_id"), repoInfo.ownerNodeId);
    browseRequest.body.insert(QStringLiteral("path"), physicalPath);
    browseRequest.body.insert(QStringLiteral("show_hidden"), false);
    ownerConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(browseRequest));
    return true;
}

bool FaTcpServer::forwardRepoBrowseResponse(const Protocol::MessageEnvelope &envelope)
{
    if (!m_pendingRepoBrowseRequests.contains(envelope.header.requestId)) {
        return false;
    }

    const PendingRepoBrowseRequest pending = m_pendingRepoBrowseRequests.take(envelope.header.requestId);
    if (!pending.sourceConnection) {
        return true;
    }

    const int resultCode = envelope.body.value(QStringLiteral("result")).toInt(Protocol::ErrorCode::InternalError);
    const QString message = envelope.body.value(QStringLiteral("message")).toString();
    m_repoService->insertRepoAccessLog(pending.repoId,
                                       pending.operatorNodeId,
                                       QStringLiteral("BROWSE"),
                                       envelope.header.requestId,
                                       pending.repoPath,
                                       resultCode,
                                       message);

    QJsonObject body = Protocol::makeResultBody(resultCode, message);
    body.insert(QStringLiteral("repo_id"), QString::number(pending.repoId));
    body.insert(QStringLiteral("path"), pending.repoPath);
    body.insert(QStringLiteral("entries"), envelope.body.value(QStringLiteral("entries")).toArray());

    Protocol::MessageEnvelope response = envelope;
    response.header.cmd = QString::fromLatin1(Protocol::Command::RepoBrowseRsp);
    response.header.fromNodeId = QStringLiteral("cloud");
    response.header.toNodeId = pending.operatorNodeId;
    response.body = body;
    pending.sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(response));
    return true;
}

QString FaTcpServer::joinRepoPath(const QString &sharePath, const QString &repoPath) const
{
    QString relativePath = repoPath;
    relativePath.replace('\\', '/');
    while (relativePath.startsWith('/')) {
        relativePath.remove(0, 1);
    }
    if (relativePath.contains(QStringLiteral(".."))) {
        relativePath.clear();
    }

    QDir dir(sharePath);
    return QDir::toNativeSeparators(relativePath.isEmpty() ? dir.absolutePath() : dir.absoluteFilePath(relativePath));
}

} // namespace Server
} // namespace FileAuto
