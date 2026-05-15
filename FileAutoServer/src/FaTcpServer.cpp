#include "FaTcpServer.h"

#include "FaClientConnection.h"
#include "log/FaLogger.h"
#include "protocol/FaJsonUtil.h"
#include "FaNodeRegistryService.h"
#include "FaRepoService.h"
#include "FaTransferTaskService.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QVariant>

namespace FileAuto {
namespace Server {

FaTcpServer::FaTcpServer(FaNodeRegistryService *nodeRegistryService,
                         FaRepoService *repoService,
                         FaTransferTaskService *transferTaskService,
                         QObject *parent)
    : QObject(parent)
    , m_pNodeRegistryService(nodeRegistryService)
    , m_pRepoService(repoService)
    , m_pTransferTaskService(transferTaskService)
{
    connect(&m_tcpServer, &QTcpServer::newConnection, this, &FaTcpServer::slotNewConnection);
    m_timerHeartbeatTimeout.setInterval(5000);
    connect(&m_timerHeartbeatTimeout, &QTimer::timeout, this, &FaTcpServer::slotHeartbeatTimeoutScan);
    m_timerServerCacheCleanup.setInterval(m_retryOptions.cacheCleanupIntervalSeconds * 1000);
    connect(&m_timerServerCacheCleanup, &QTimer::timeout, this, &FaTcpServer::slotServerCacheCleanup);
    m_timerTransferRetry.setInterval(m_retryOptions.scanIntervalSeconds * 1000);
    connect(&m_timerTransferRetry, &QTimer::timeout, this, &FaTcpServer::slotTransferRetryScan);
}

void FaTcpServer::setTransferRetryOptions(const TransferRetryOptions &options)
{
    m_retryOptions.scanIntervalSeconds = qMax(1, options.scanIntervalSeconds);
    m_retryOptions.ackTimeoutSeconds = qMax(1, options.ackTimeoutSeconds);
    m_retryOptions.maxRetryCount = qMax(1, options.maxRetryCount);
    m_retryOptions.batchLimit = qMax(1, options.batchLimit);
    m_retryOptions.cacheCleanupIntervalSeconds = qMax(1, options.cacheCleanupIntervalSeconds);
    m_timerTransferRetry.setInterval(m_retryOptions.scanIntervalSeconds * 1000);
    m_timerServerCacheCleanup.setInterval(m_retryOptions.cacheCleanupIntervalSeconds * 1000);
}

FaTcpServer::TransferRetryOptions FaTcpServer::transferRetryOptions() const
{
    return m_retryOptions;
}

bool FaTcpServer::start(quint16 port)
{
    if (m_tcpServer.isListening()) {
        return true;
    }

    if (!m_tcpServer.listen(QHostAddress::Any, port)) {
        FaLogger::error(QStringLiteral("tcp server listen failed: %1").arg(m_tcpServer.errorString()));
        return false;
    }

    FaLogger::info(QStringLiteral("tcp server listening on port %1").arg(port));
    FaLogger::info(QStringLiteral("transfer retry options scan_interval=%1s ack_timeout=%2s max_retry=%3 batch_limit=%4 cache_cleanup=%5s")
                       .arg(m_retryOptions.scanIntervalSeconds)
                       .arg(m_retryOptions.ackTimeoutSeconds)
                       .arg(m_retryOptions.maxRetryCount)
                       .arg(m_retryOptions.batchLimit)
                       .arg(m_retryOptions.cacheCleanupIntervalSeconds));
    m_timerHeartbeatTimeout.start();
    m_timerServerCacheCleanup.start();
    m_timerTransferRetry.start();
    return true;
}

void FaTcpServer::stop()
{
    for (FaClientConnection *connection : m_listConnections) {
        connection->deleteLater();
    }
    m_listConnections.clear();
    m_timerHeartbeatTimeout.stop();
    m_timerServerCacheCleanup.stop();
    m_timerTransferRetry.stop();
    m_tcpServer.close();
}

void FaTcpServer::slotNewConnection()
{
    while (m_tcpServer.hasPendingConnections()) {
        QTcpSocket *socket = m_tcpServer.nextPendingConnection();
        FaClientConnection *connection = new FaClientConnection(socket, this);
        m_listConnections.append(connection);

        connect(connection, &FaClientConnection::sigJsonLineReceived,
                this, &FaTcpServer::slotJsonLineReceived);
        connect(connection, &FaClientConnection::sigBinaryFrameReceived,
                this, &FaTcpServer::slotBinaryFrameReceived);
        connect(connection, &FaClientConnection::sigDisconnected,
                this, &FaTcpServer::slotClientDisconnected);

        FaLogger::info(QStringLiteral("client connected: %1").arg(connection->peerName()));
    }
}

void FaTcpServer::slotJsonLineReceived(FaClientConnection *connection, const QByteArray &line)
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
    m_pNodeRegistryService->insertCommandLog(envelope, 0, QStringLiteral("received"));

    if (envelope.header.cmd != QString::fromLatin1(Protocol::Command::NodeRegisterReq) &&
        (connection->nodeId().isEmpty() || envelope.header.fromNodeId != connection->nodeId())) {
        m_pNodeRegistryService->insertCommandLog(envelope,
                                                Protocol::ErrorCode::InvalidSession,
                                                QStringLiteral("message node is not bound to connection"));
        Protocol::MessageEnvelope error = m_pNodeRegistryService->makeErrorResponse(
            envelope,
            QString::fromLatin1(Protocol::Command::Unknown),
            Protocol::ErrorCode::InvalidSession,
            QStringLiteral("message node is not bound to connection"));
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return;
    }

    const bool isLegacyJsonAck =
        envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunkAck) ||
        envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheDownloadAck);
    if (isLegacyJsonAck &&
        !Protocol::AckProtocol::acceptsLegacyJsonAck(m_pNodeRegistryService->ackProtocolVersion())) {
        const QString message = QStringLiteral("legacy JSON ACK is rejected by ACK protocol version %1")
                                    .arg(m_pNodeRegistryService->ackProtocolVersion());
        m_pNodeRegistryService->insertCommandLog(envelope, Protocol::ErrorCode::InvalidParam, message);
        Protocol::MessageEnvelope error = m_pNodeRegistryService->makeErrorResponse(
            envelope,
            QString::fromLatin1(Protocol::Command::Unknown),
            Protocol::ErrorCode::InvalidParam,
            message);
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
        const QString targetNodeId = envelope.body.value(QStringLiteral("target_node_id")).toString();
        if (!m_pNodeRegistryService->hasNodeCapability(connection->nodeId(), QStringLiteral("browse")) ||
            !m_pNodeRegistryService->hasNodeCapability(targetNodeId, QStringLiteral("browse"))) {
            const QString message = QStringLiteral("browse permission denied");
            m_pNodeRegistryService->insertCommandLog(envelope,
                                                    Protocol::ErrorCode::AccessDenied,
                                                    message);
            m_pNodeRegistryService->insertBrowseLog(envelope.header.requestId,
                                                   connection->nodeId(),
                                                   targetNodeId,
                                                   envelope.header.cmd,
                                                   envelope.body.value(QStringLiteral("path")).toString(),
                                                   Protocol::ErrorCode::AccessDenied,
                                                   message);
            Protocol::MessageEnvelope error = m_pNodeRegistryService->makeErrorResponse(
                envelope,
                browseResponseCmd(envelope.header.cmd),
                Protocol::ErrorCode::AccessDenied,
                message);
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
            return;
        }
        if (envelope.header.cmd != QString::fromLatin1(Protocol::Command::BrowseRootsReq) &&
            !m_pNodeRegistryService->isBrowsePathAllowed(targetNodeId, envelope.body.value(QStringLiteral("path")).toString())) {
            const QString message = QStringLiteral("browse path is not allowed");
            m_pNodeRegistryService->insertCommandLog(envelope,
                                                    Protocol::ErrorCode::AccessDenied,
                                                    message);
            m_pNodeRegistryService->insertBrowseLog(envelope.header.requestId,
                                                   connection->nodeId(),
                                                   targetNodeId,
                                                   envelope.header.cmd,
                                                   envelope.body.value(QStringLiteral("path")).toString(),
                                                   Protocol::ErrorCode::AccessDenied,
                                                   message);
            Protocol::MessageEnvelope error = m_pNodeRegistryService->makeErrorResponse(
                envelope,
                browseResponseCmd(envelope.header.cmd),
                Protocol::ErrorCode::AccessDenied,
                message);
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
            return;
        }
        if (!forwardBrowseRequest(connection, envelope)) {
            Protocol::MessageEnvelope error = m_pNodeRegistryService->makeErrorResponse(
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
        handled = m_pNodeRegistryService->handleRegister(envelope,
                                                        connection->peerAddressString(),
                                                        connection->peerPort(),
                                                        &response,
                                                        &registeredNodeId,
                                                        &registeredSessionId);
        if (!registeredNodeId.isEmpty() && !registeredSessionId.isEmpty()) {
            const QJsonObject node = envelope.body.value(QStringLiteral("node")).toObject();
            const QJsonObject protocolFeatures = node.value(QStringLiteral("protocol_features")).toObject();
            const bool supportsBinaryAck = protocolFeatures.value(
                QString::fromLatin1(Protocol::ProtocolFeature::BinaryChunkAck)).toBool(false);
            connection->bindNodeSession(registeredNodeId, registeredSessionId, supportsBinaryAck);
            m_mapNodeConnections.insert(registeredNodeId, connection);
            m_mapSessionConnections.insert(registeredSessionId, connection);
        }
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeHeartbeatReq)) {
        handled = m_pNodeRegistryService->handleHeartbeat(envelope,
                                                         connection->nodeId(),
                                                         connection->sessionId(),
                                                         &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::OnlineNodeListReq) ||
               envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeListReq)) {
        handled = m_pNodeRegistryService->handleOnlineNodeList(envelope, &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeTreeReq)) {
        handled = m_pNodeRegistryService->handleNodeTree(envelope, &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoRegisterReq)) {
        if (!m_pNodeRegistryService->hasNodeCapability(connection->nodeId(), QStringLiteral("repo"))) {
            response = m_pRepoService->makeErrorResponse(envelope,
                                                        QString::fromLatin1(Protocol::Command::RepoRegisterRsp),
                                                        Protocol::ErrorCode::AccessDenied,
                                                        QStringLiteral("repo register permission denied"));
            m_pNodeRegistryService->insertCommandLog(envelope,
                                                    Protocol::ErrorCode::AccessDenied,
                                                    QStringLiteral("repo register permission denied"));
            handled = true;
        } else {
            handled = m_pRepoService->handleRepoRegister(envelope, connection->nodeId(), &response);
        }
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoDisableReq)) {
        handled = m_pRepoService->handleRepoDisable(envelope, connection->nodeId(), &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoListReq)) {
        handled = m_pRepoService->handleRepoList(envelope, connection->nodeId(), &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoBrowseReq)) {
        if (!handleRepoBrowseRequest(connection, envelope)) {
            response = m_pRepoService->makeErrorResponse(envelope,
                                                        QString::fromLatin1(Protocol::Command::RepoBrowseRsp),
                                                        Protocol::ErrorCode::RepoUnavailable,
                                                        QStringLiteral("repo owner node is not connected"));
            handled = true;
        }
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::TransferCreateReq)) {
        if (envelope.body.value(QStringLiteral("repo_id")).toVariant().toULongLong() > 0 &&
            !prepareRepoDownloadTransfer(connection, &envelope, &response)) {
            handled = true;
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(response));
            return;
        }
        if (!authorizeTransferCreate(connection, envelope, &response)) {
            handled = true;
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(response));
            return;
        }
        FaTransferTaskService::TransferInfo transferInfo;
        handled = m_pTransferTaskService->handleCreate(envelope, connection->nodeId(), &response, &transferInfo);
        if (response.body.value(QStringLiteral("result")).toInt() == Protocol::ErrorCode::Success) {
            FaClientConnection *targetConnection = m_mapNodeConnections.value(transferInfo.targetNodeId, nullptr);
            if (transferInfo.direction == QStringLiteral("DOWNLOAD")) {
                FaClientConnection *sourceConnection = m_mapNodeConnections.value(transferInfo.sourceNodeId, nullptr);
                if (sourceConnection) {
                    sendTransferReadyNotify(sourceConnection, transferInfo, envelope.header.requestId);
                }
            } else if (transferInfo.transferMode == QStringLiteral("RELAY") && targetConnection) {
                targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(
                    m_pTransferTaskService->makeAcceptRequest(envelope, transferInfo)));
            }
        }
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::TransferAcceptRsp)) {
        FaTransferTaskService::TransferInfo transferInfo;
        Protocol::MessageEnvelope statusNotify;
        m_pTransferTaskService->handleAcceptResponse(envelope, connection->nodeId(), &transferInfo, &statusNotify);
        FaClientConnection *sourceConnection = m_mapNodeConnections.value(transferInfo.sourceNodeId, nullptr);
        if (sourceConnection) {
            sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(statusNotify));
        }
        return;
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileTransferResumeQueryReq)) {
        handled = m_pTransferTaskService->handleResumeQuery(envelope, connection->nodeId(), &response);
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheUploadChunk)) {
        const QByteArray payload = QByteArray::fromBase64(envelope.body.value(QStringLiteral("payload_base64")).toString().toUtf8());
        handleServerCacheUploadChunk(connection, envelope, payload);
        return;
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheDownloadReq)) {
        FaTransferTaskService::TransferInfo transferInfo;
        QString storagePath;
        Protocol::MessageEnvelope errorResponse;
        if (!m_pTransferTaskService->prepareServerCacheDownload(envelope, connection->nodeId(), &transferInfo, &storagePath, &errorResponse)) {
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(errorResponse));
            return;
        }

        QFile file(storagePath);
        if (!file.open(QIODevice::ReadOnly)) {
            Protocol::MessageEnvelope error = m_pTransferTaskService->makeErrorResponse(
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
            if (!sendServerCacheDownloadChunk(connection,
                                              transferInfo,
                                              payload,
                                              chunkIndex,
                                              offset,
                                              isLastChunk,
                                              envelope.header.requestId)) {
                FaLogger::warn(QStringLiteral("send server cache download chunk failed: %1")
                                   .arg(m_pTransferTaskService->lastError()));
                return;
            }

            offset += static_cast<quint64>(payload.size());
            ++chunkIndex;
        }
        return;
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheDownloadAck)) {
        FaTransferTaskService::TransferInfo transferInfo;
        if (!m_pTransferTaskService->recordServerCacheDownloadAck(envelope, connection->nodeId(), &transferInfo) &&
            !transferInfo.transferId.isEmpty() &&
            transferInfo.taskStatus == QStringLiteral("FAILED")) {
            notifyTransferFailed(transferInfo,
                                 envelope.body.value(QStringLiteral("chunk_index")).toInt(),
                                 envelope.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong(),
                                 envelope.body.value(QStringLiteral("received_size")).toInt(),
                                 m_pTransferTaskService->lastError());
        }
        return;
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::TransferCancelReq)) {
        FaTransferTaskService::TransferInfo transferInfo;
        handled = m_pTransferTaskService->handleCancel(envelope, connection->nodeId(), &response, &transferInfo);
        if (response.body.value(QStringLiteral("result")).toInt() == Protocol::ErrorCode::Success) {
            const QString otherNodeId = (transferInfo.sourceNodeId == connection->nodeId())
                ? transferInfo.targetNodeId : transferInfo.sourceNodeId;
            FaClientConnection *otherConnection = m_mapNodeConnections.value(otherNodeId, nullptr);
            if (otherConnection) {
                QJsonArray relayPath;
                relayPath.append(transferInfo.sourceNodeId);
                relayPath.append(QStringLiteral("cloud"));
                relayPath.append(transferInfo.targetNodeId);

                QJsonObject transfer;
                transfer.insert(QStringLiteral("transfer_id"), transferInfo.transferId);
                transfer.insert(QStringLiteral("transfer_mode"), transferInfo.transferMode);
                transfer.insert(QStringLiteral("direction"), transferInfo.direction);
                transfer.insert(QStringLiteral("source_node_id"), transferInfo.sourceNodeId);
                transfer.insert(QStringLiteral("target_node_id"), transferInfo.targetNodeId);
                transfer.insert(QStringLiteral("relay_path"), relayPath);
                transfer.insert(QStringLiteral("task_status"), QStringLiteral("CANCELED"));
                transfer.insert(QStringLiteral("file_name"), transferInfo.fileName);
                transfer.insert(QStringLiteral("source_path"), transferInfo.sourcePath);
                transfer.insert(QStringLiteral("target_path"), transferInfo.targetPath);
                transfer.insert(QStringLiteral("file_size"), QString::number(transferInfo.fileSize));
                transfer.insert(QStringLiteral("chunk_size"), transferInfo.chunkSize);
                transfer.insert(QStringLiteral("failed_reason"), QStringLiteral("cancelled by peer"));

                Protocol::MessageEnvelope notify;
                notify.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                                       QString::fromLatin1(Protocol::Command::TransferStatusNotify),
                                                       QStringLiteral("cloud"),
                                                       otherNodeId,
                                                       false);
                notify.header.sessionId = otherConnection->sessionId();
                notify.header.routePath = QStringList() << QStringLiteral("cloud") << otherNodeId;
                notify.body = Protocol::makeResultBody(Protocol::ErrorCode::TransferCancelled, QStringLiteral("transfer cancelled by peer"));
                notify.body.insert(QStringLiteral("transfer"), transfer);
                otherConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(notify));
            }
        }
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunk)) {
        FaTransferTaskService::TransferInfo transferInfo;
        if (m_pTransferTaskService->recordChunkSent(envelope, connection->nodeId(), &transferInfo)) {
            FaClientConnection *targetConnection = m_mapNodeConnections.value(transferInfo.targetNodeId, nullptr);
            if (targetConnection) {
                targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
            }
        }
        return;
    } else if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunkAck)) {
        FaTransferTaskService::TransferInfo transferInfo;
        if (m_pTransferTaskService->recordChunkAck(envelope, connection->nodeId(), &transferInfo)) {
            FaClientConnection *sourceConnection = m_mapNodeConnections.value(transferInfo.sourceNodeId, nullptr);
            if (sourceConnection) {
                sendAckToConnection(sourceConnection, envelope);
            }
        } else if (!transferInfo.transferId.isEmpty() &&
                   transferInfo.taskStatus == QStringLiteral("FAILED")) {
            notifyTransferFailed(transferInfo,
                                 envelope.body.value(QStringLiteral("chunk_index")).toInt(),
                                 envelope.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong(),
                                 envelope.body.value(QStringLiteral("received_size")).toInt(),
                                 m_pTransferTaskService->lastError());
        }
        return;
    } else {
        response = m_pNodeRegistryService->makeErrorResponse(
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

void FaTcpServer::slotBinaryFrameReceived(FaClientConnection *connection,
                                        Protocol::FaBinaryFrameCodec::FrameType frameType,
                                        const Protocol::MessageEnvelope &receivedEnvelope,
                                        const QByteArray &payload)
{
    Protocol::MessageEnvelope envelope = receivedEnvelope;
    if (frameType == Protocol::FaBinaryFrameCodec::FileChunkAck && !payload.isEmpty()) {
        QJsonObject body;
        QString errorMessage;
        if (!Protocol::FaBinaryFrameCodec::decodeChunkAckPayloadV2(payload, &body, &errorMessage)) {
            FaLogger::warn(QStringLiteral("bad binary ACK payload from %1 cmd=%2: %3")
                               .arg(connection->peerName(), envelope.header.cmd, errorMessage));
            m_pNodeRegistryService->insertCommandLog(envelope,
                                                    Protocol::ErrorCode::InvalidParam,
                                                    QStringLiteral("bad binary ACK payload: %1").arg(errorMessage));
            Protocol::MessageEnvelope error = m_pNodeRegistryService->makeErrorResponse(
                envelope,
                QString::fromLatin1(Protocol::Command::Unknown),
                Protocol::ErrorCode::InvalidParam,
                QStringLiteral("bad binary ACK payload"));
            connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
            return;
        }
        envelope.body = body;
    }

    FaLogger::info(QStringLiteral("recv bin cmd=%1 request_id=%2 from=%3 peer=%4 size=%5")
                       .arg(envelope.header.cmd,
                            envelope.header.requestId,
                            envelope.header.fromNodeId,
                            connection->peerName())
                       .arg(payload.size()));
    m_pNodeRegistryService->insertCommandLog(envelope, 0, QStringLiteral("received binary"));

    if (connection->nodeId().isEmpty() || envelope.header.fromNodeId != connection->nodeId()) {
        m_pNodeRegistryService->insertCommandLog(envelope,
                                                Protocol::ErrorCode::InvalidSession,
                                                QStringLiteral("binary frame node is not bound to connection"));
        Protocol::MessageEnvelope error = m_pNodeRegistryService->makeErrorResponse(
            envelope,
            QString::fromLatin1(Protocol::Command::Unknown),
            Protocol::ErrorCode::InvalidSession,
            QStringLiteral("binary frame node is not bound to connection"));
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return;
    }

    if (frameType == Protocol::FaBinaryFrameCodec::FileChunkAck &&
        envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheDownloadAck)) {
        FaTransferTaskService::TransferInfo transferInfo;
        if (!m_pTransferTaskService->recordServerCacheDownloadAck(envelope, connection->nodeId(), &transferInfo) &&
            !transferInfo.transferId.isEmpty() &&
            transferInfo.taskStatus == QStringLiteral("FAILED")) {
            notifyTransferFailed(transferInfo,
                                 envelope.body.value(QStringLiteral("chunk_index")).toInt(),
                                 envelope.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong(),
                                 envelope.body.value(QStringLiteral("received_size")).toInt(),
                                 m_pTransferTaskService->lastError());
        }
        return;
    }

    if (frameType == Protocol::FaBinaryFrameCodec::FileChunkAck &&
        envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunkAck)) {
        FaTransferTaskService::TransferInfo transferInfo;
        if (m_pTransferTaskService->recordChunkAck(envelope, connection->nodeId(), &transferInfo)) {
            FaClientConnection *sourceConnection = m_mapNodeConnections.value(transferInfo.sourceNodeId, nullptr);
            if (sourceConnection) {
                sendAckToConnection(sourceConnection, envelope);
            }
        } else if (!transferInfo.transferId.isEmpty() &&
                   transferInfo.taskStatus == QStringLiteral("FAILED")) {
            notifyTransferFailed(transferInfo,
                                 envelope.body.value(QStringLiteral("chunk_index")).toInt(),
                                 envelope.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong(),
                                 envelope.body.value(QStringLiteral("received_size")).toInt(),
                                 m_pTransferTaskService->lastError());
        }
        return;
    }

    if (frameType == Protocol::FaBinaryFrameCodec::ServerCacheUploadChunk &&
        envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheUploadChunk)) {
        handleServerCacheUploadChunk(connection, envelope, payload);
        return;
    }

    if (frameType != Protocol::FaBinaryFrameCodec::FileChunk ||
        envelope.header.cmd != QString::fromLatin1(Protocol::Command::FileChunk)) {
        Protocol::MessageEnvelope error = m_pNodeRegistryService->makeErrorResponse(
            envelope,
            QString::fromLatin1(Protocol::Command::Unknown),
            Protocol::ErrorCode::InvalidParam,
            QStringLiteral("unsupported binary frame"));
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return;
    }

    FaTransferTaskService::TransferInfo transferInfo;
    if (!m_pTransferTaskService->recordChunkSent(envelope, connection->nodeId(), &transferInfo)) {
        Protocol::MessageEnvelope error = m_pTransferTaskService->makeErrorResponse(
            envelope,
            QString::fromLatin1(Protocol::Command::Unknown),
            Protocol::ErrorCode::TransferStateInvalid,
            m_pTransferTaskService->lastError());
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return;
    }

    FaClientConnection *targetConnection = m_mapNodeConnections.value(transferInfo.targetNodeId, nullptr);
    if (!targetConnection) {
        FaLogger::warn(QStringLiteral("binary chunk target node not connected transfer_id=%1 target=%2")
                           .arg(transferInfo.transferId, transferInfo.targetNodeId));
        return;
    }

    targetConnection->sendBinaryFrame(frameType, envelope, payload);
}

void FaTcpServer::handleServerCacheUploadChunk(FaClientConnection *connection,
                                               const Protocol::MessageEnvelope &envelope,
                                               const QByteArray &payload)
{
    FaTransferTaskService::TransferInfo transferInfo;
    Protocol::MessageEnvelope uploadAck;
    if (m_pTransferTaskService->recordServerCacheUploadChunk(envelope, payload, connection->nodeId(), &transferInfo, &uploadAck)) {
        sendAckToConnection(connection, uploadAck);
        if (envelope.body.value(QStringLiteral("is_last_chunk")).toBool(false) &&
            transferInfo.targetNodeId != connection->nodeId()) {
            FaClientConnection *targetConnection = m_mapNodeConnections.value(transferInfo.targetNodeId, nullptr);
            if (targetConnection) {
                QJsonArray relayPath;
                relayPath.append(transferInfo.sourceNodeId);
                relayPath.append(QStringLiteral("cloud"));
                relayPath.append(transferInfo.targetNodeId);

                QJsonObject transfer;
                transfer.insert(QStringLiteral("transfer_id"), transferInfo.transferId);
                transfer.insert(QStringLiteral("transfer_mode"), QStringLiteral("SERVER_CACHE"));
                transfer.insert(QStringLiteral("direction"), transferInfo.direction);
                transfer.insert(QStringLiteral("source_node_id"), transferInfo.sourceNodeId);
                transfer.insert(QStringLiteral("target_node_id"), transferInfo.targetNodeId);
                transfer.insert(QStringLiteral("relay_path"), relayPath);
                transfer.insert(QStringLiteral("task_status"), QStringLiteral("READY"));
                transfer.insert(QStringLiteral("file_name"), transferInfo.fileName);
                transfer.insert(QStringLiteral("source_path"), transferInfo.sourcePath);
                transfer.insert(QStringLiteral("target_path"), transferInfo.targetPath);
                transfer.insert(QStringLiteral("file_size"), QString::number(transferInfo.fileSize));
                transfer.insert(QStringLiteral("chunk_size"), transferInfo.chunkSize);
                transfer.insert(QStringLiteral("server_cache_token"), transferInfo.serverCacheToken);

                Protocol::MessageEnvelope notify;
                notify.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                                       QString::fromLatin1(Protocol::Command::TransferStatusNotify),
                                                       QStringLiteral("cloud"),
                                                       transferInfo.targetNodeId,
                                                       false);
                notify.header.sessionId = targetConnection->sessionId();
                notify.header.routePath = QStringList() << QStringLiteral("cloud") << transferInfo.targetNodeId;
                notify.body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("server cache ready"));
                notify.body.insert(QStringLiteral("transfer"), transfer);
                targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(notify));
            }
        }
    } else {
        Protocol::MessageEnvelope errorAck = m_pTransferTaskService->makeErrorResponse(
            envelope,
            QString::fromLatin1(Protocol::Command::ServerCacheUploadAck),
            Protocol::ErrorCode::TransferStateInvalid,
            m_pTransferTaskService->lastError());
        errorAck.body.insert(QStringLiteral("transfer_id"), envelope.body.value(QStringLiteral("transfer_id")).toString());
        errorAck.body.insert(QStringLiteral("chunk_index"), envelope.body.value(QStringLiteral("chunk_index")).toInt());
        errorAck.body.insert(QStringLiteral("chunk_offset"),
                             QString::number(envelope.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong()));
        errorAck.body.insert(QStringLiteral("received_size"), payload.size());
        errorAck.body.insert(QStringLiteral("is_last_chunk"), envelope.body.value(QStringLiteral("is_last_chunk")).toBool(false));
        errorAck.body.insert(QStringLiteral("chunk_checksum_ok"), !m_pTransferTaskService->lastError().contains(QStringLiteral("checksum mismatch")));
        sendAckToConnection(connection, errorAck);
        if (!transferInfo.transferId.isEmpty() && transferInfo.taskStatus == QStringLiteral("FAILED")) {
            notifyTransferFailed(transferInfo,
                                 envelope.body.value(QStringLiteral("chunk_index")).toInt(),
                                 envelope.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong(),
                                 payload.size(),
                                 m_pTransferTaskService->lastError());
        }
    }
}

void FaTcpServer::slotClientDisconnected(FaClientConnection *connection)
{
    if (!connection->sessionId().isEmpty()) {
        m_mapSessionConnections.remove(connection->sessionId());
        m_pNodeRegistryService->markOffline(connection->nodeId(), connection->sessionId(), QStringLiteral("tcp sigDisconnected"));
    }
    if (!connection->nodeId().isEmpty()) {
        m_mapNodeConnections.remove(connection->nodeId());
    }
    m_listConnections.removeAll(connection);
    connection->deleteLater();
}

void FaTcpServer::slotHeartbeatTimeoutScan()
{
    if (m_pNodeRegistryService) {
        m_pNodeRegistryService->markHeartbeatTimeouts(10);
    }
}

void FaTcpServer::slotServerCacheCleanup()
{
    if (m_pTransferTaskService && !m_pTransferTaskService->cleanupExpiredServerCacheFiles()) {
        FaLogger::warn(QStringLiteral("server cache cleanup failed: %1").arg(m_pTransferTaskService->lastError()));
    }
}

void FaTcpServer::slotTransferRetryScan()
{
    if (!m_pTransferTaskService) {
        return;
    }

    QList<FaTransferTaskService::ChunkRetryInfo> retries;
    if (!m_pTransferTaskService->findTimedOutChunkRetries(m_retryOptions.ackTimeoutSeconds,
                                                         m_retryOptions.maxRetryCount,
                                                         m_retryOptions.batchLimit,
                                                         &retries)) {
        FaLogger::warn(QStringLiteral("transfer retry scan failed: %1").arg(m_pTransferTaskService->lastError()));
        return;
    }

    int notifiedCount = 0;
    for (const FaTransferTaskService::ChunkRetryInfo &retryInfo : retries) {
        FaClientConnection *sourceConnection = m_mapNodeConnections.value(retryInfo.sourceNodeId, nullptr);
        if (!sourceConnection) {
            continue;
        }

        sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(makeChunkRetryNotify(retryInfo)));
        if (!m_pTransferTaskService->markChunkRetryNotified(retryInfo.transferId, retryInfo.chunkIndex)) {
            FaLogger::warn(QStringLiteral("mark retry notified failed: %1").arg(m_pTransferTaskService->lastError()));
            continue;
        }
        ++notifiedCount;
    }

    if (notifiedCount > 0) {
        FaLogger::info(QStringLiteral("transfer retry notifications sent: %1").arg(notifiedCount));
    }

    QList<FaTransferTaskService::ChunkRetryInfo> cacheUploadRetries;
    if (!m_pTransferTaskService->findTimedOutServerCacheUploadRetries(m_retryOptions.ackTimeoutSeconds,
                                                                     m_retryOptions.maxRetryCount,
                                                                     m_retryOptions.batchLimit,
                                                                     &cacheUploadRetries)) {
        FaLogger::warn(QStringLiteral("server cache upload retry scan failed: %1").arg(m_pTransferTaskService->lastError()));
        return;
    }

    int cacheUploadRetryCount = 0;
    for (const FaTransferTaskService::ChunkRetryInfo &retryInfo : cacheUploadRetries) {
        FaClientConnection *sourceConnection = m_mapNodeConnections.value(retryInfo.sourceNodeId, nullptr);
        if (!sourceConnection) {
            continue;
        }

        sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(makeChunkRetryNotify(retryInfo)));
        if (!m_pTransferTaskService->markChunkRetryNotified(retryInfo.transferId, retryInfo.chunkIndex)) {
            FaLogger::warn(QStringLiteral("mark server cache upload retry failed: %1").arg(m_pTransferTaskService->lastError()));
            continue;
        }
        ++cacheUploadRetryCount;
    }

    if (cacheUploadRetryCount > 0) {
        FaLogger::info(QStringLiteral("server cache upload retry notifications sent: %1").arg(cacheUploadRetryCount));
    }

    QList<FaTransferTaskService::ChunkRetryInfo> cacheDownloadRetries;
    if (!m_pTransferTaskService->findTimedOutServerCacheDownloadRetries(m_retryOptions.ackTimeoutSeconds,
                                                                       m_retryOptions.maxRetryCount,
                                                                       m_retryOptions.batchLimit,
                                                                       &cacheDownloadRetries)) {
        FaLogger::warn(QStringLiteral("server cache download retry scan failed: %1").arg(m_pTransferTaskService->lastError()));
        return;
    }

    int cacheDownloadRetryCount = 0;
    for (const FaTransferTaskService::ChunkRetryInfo &retryInfo : cacheDownloadRetries) {
        if (!resendServerCacheDownloadChunk(retryInfo)) {
            FaLogger::warn(QStringLiteral("server cache download retry failed transfer_id=%1 chunk=%2 error=%3")
                               .arg(retryInfo.transferId)
                               .arg(retryInfo.chunkIndex)
                               .arg(m_pTransferTaskService->lastError()));
            continue;
        }
        if (!m_pTransferTaskService->markChunkRetryNotified(retryInfo.transferId, retryInfo.chunkIndex)) {
            FaLogger::warn(QStringLiteral("mark server cache download retry failed: %1").arg(m_pTransferTaskService->lastError()));
            continue;
        }
        ++cacheDownloadRetryCount;
    }

    if (cacheDownloadRetryCount > 0) {
        FaLogger::info(QStringLiteral("server cache download chunks resent: %1").arg(cacheDownloadRetryCount));
    }

    QList<FaTransferTaskService::ChunkRetryInfo> failedRetries;
    if (!m_pTransferTaskService->failExceededChunkRetries(m_retryOptions.ackTimeoutSeconds,
                                                        m_retryOptions.maxRetryCount,
                                                        m_retryOptions.batchLimit,
                                                        &failedRetries)) {
        FaLogger::warn(QStringLiteral("transfer retry failure scan failed: %1").arg(m_pTransferTaskService->lastError()));
        return;
    }

    for (const FaTransferTaskService::ChunkRetryInfo &failedRetry : failedRetries) {
        const Protocol::MessageEnvelope sourceNotify = makeTransferFailedNotify(failedRetry, failedRetry.sourceNodeId);
        FaClientConnection *sourceConnection = m_mapNodeConnections.value(failedRetry.sourceNodeId, nullptr);
        if (sourceConnection) {
            sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(sourceNotify));
        }

        if (failedRetry.targetNodeId != failedRetry.sourceNodeId) {
            FaClientConnection *targetConnection = m_mapNodeConnections.value(failedRetry.targetNodeId, nullptr);
            if (targetConnection) {
                targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(
                    makeTransferFailedNotify(failedRetry, failedRetry.targetNodeId)));
            }
        }

        FaLogger::warn(QStringLiteral("transfer failed after chunk retry limit transfer_id=%1 chunk=%2 retry=%3/%4")
                           .arg(failedRetry.transferId)
                           .arg(failedRetry.chunkIndex)
                           .arg(failedRetry.retryCount)
                           .arg(failedRetry.maxRetryCount));
    }

    QList<FaTransferTaskService::ChunkRetryInfo> failedCacheUploadRetries;
    if (!m_pTransferTaskService->failExceededServerCacheUploadRetries(m_retryOptions.ackTimeoutSeconds,
                                                                     m_retryOptions.maxRetryCount,
                                                                     m_retryOptions.batchLimit,
                                                                     &failedCacheUploadRetries)) {
        FaLogger::warn(QStringLiteral("server cache upload retry failure scan failed: %1").arg(m_pTransferTaskService->lastError()));
        return;
    }

    for (const FaTransferTaskService::ChunkRetryInfo &failedRetry : failedCacheUploadRetries) {
        const Protocol::MessageEnvelope sourceNotify = makeTransferFailedNotify(failedRetry, failedRetry.sourceNodeId);
        FaClientConnection *sourceConnection = m_mapNodeConnections.value(failedRetry.sourceNodeId, nullptr);
        if (sourceConnection) {
            sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(sourceNotify));
        }

        if (failedRetry.targetNodeId != failedRetry.sourceNodeId) {
            FaClientConnection *targetConnection = m_mapNodeConnections.value(failedRetry.targetNodeId, nullptr);
            if (targetConnection) {
                targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(
                    makeTransferFailedNotify(failedRetry, failedRetry.targetNodeId)));
            }
        }

        FaLogger::warn(QStringLiteral("server cache upload failed after retry limit transfer_id=%1 chunk=%2 retry=%3/%4")
                           .arg(failedRetry.transferId)
                           .arg(failedRetry.chunkIndex)
                           .arg(failedRetry.retryCount)
                           .arg(failedRetry.maxRetryCount));
    }

    QList<FaTransferTaskService::ChunkRetryInfo> failedCacheDownloadRetries;
    if (!m_pTransferTaskService->failExceededServerCacheDownloadRetries(m_retryOptions.ackTimeoutSeconds,
                                                                       m_retryOptions.maxRetryCount,
                                                                       m_retryOptions.batchLimit,
                                                                       &failedCacheDownloadRetries)) {
        FaLogger::warn(QStringLiteral("server cache download retry failure scan failed: %1").arg(m_pTransferTaskService->lastError()));
        return;
    }

    for (const FaTransferTaskService::ChunkRetryInfo &failedRetry : failedCacheDownloadRetries) {
        const Protocol::MessageEnvelope sourceNotify = makeTransferFailedNotify(failedRetry, failedRetry.sourceNodeId);
        FaClientConnection *sourceConnection = m_mapNodeConnections.value(failedRetry.sourceNodeId, nullptr);
        if (sourceConnection) {
            sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(sourceNotify));
        }

        if (failedRetry.targetNodeId != failedRetry.sourceNodeId) {
            FaClientConnection *targetConnection = m_mapNodeConnections.value(failedRetry.targetNodeId, nullptr);
            if (targetConnection) {
                targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(
                    makeTransferFailedNotify(failedRetry, failedRetry.targetNodeId)));
            }
        }

        FaLogger::warn(QStringLiteral("server cache download failed after retry limit transfer_id=%1 chunk=%2 retry=%3/%4")
                           .arg(failedRetry.transferId)
                           .arg(failedRetry.chunkIndex)
                           .arg(failedRetry.retryCount)
                           .arg(failedRetry.maxRetryCount));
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
    FaClientConnection *targetConnection = m_mapNodeConnections.value(targetNodeId, nullptr);
    if (!targetConnection) {
        return false;
    }

    PendingBrowseRequest pending;
    pending.sourceConnection = connection;
    pending.operatorNodeId = connection->nodeId();
    pending.targetNodeId = targetNodeId;
    pending.browseCmd = envelope.header.cmd;
    pending.path = envelope.body.value(QStringLiteral("path")).toString();
    m_mapPendingBrowseRequests.insert(envelope.header.requestId, pending);

    targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
    return true;
}

bool FaTcpServer::forwardBrowseResponse(const Protocol::MessageEnvelope &envelope)
{
    if (!m_mapPendingBrowseRequests.contains(envelope.header.requestId)) {
        return false;
    }

    const PendingBrowseRequest pending = m_mapPendingBrowseRequests.take(envelope.header.requestId);
    if (!pending.sourceConnection) {
        return false;
    }

    const int resultCode = envelope.body.value(QStringLiteral("result")).toInt(Protocol::ErrorCode::InternalError);
    const QString message = envelope.body.value(QStringLiteral("message")).toString();
    m_pNodeRegistryService->insertBrowseLog(envelope.header.requestId,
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
    if (repoId == 0 || !m_pRepoService->findRepo(repoId, &repoInfo)) {
        Protocol::MessageEnvelope error = m_pRepoService->makeErrorResponse(envelope,
                                                                           QString::fromLatin1(Protocol::Command::RepoBrowseRsp),
                                                                           Protocol::ErrorCode::RepoNotFound,
                                                                           QStringLiteral("repo not found"));
        if (repoId > 0) {
            m_pRepoService->insertRepoAccessLog(repoId,
                                               connection->nodeId(),
                                               QStringLiteral("BROWSE"),
                                               envelope.header.requestId,
                                               repoPath,
                                               Protocol::ErrorCode::RepoNotFound,
                                               QStringLiteral("repo not found"));
        }
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return true;
    }

    if (repoInfo.repoStatus != QStringLiteral("enabled")) {
        Protocol::MessageEnvelope error = m_pRepoService->makeErrorResponse(envelope,
                                                                           QString::fromLatin1(Protocol::Command::RepoBrowseRsp),
                                                                           Protocol::ErrorCode::RepoUnavailable,
                                                                           QStringLiteral("repo unavailable"));
        m_pRepoService->insertRepoAccessLog(repoId,
                                           connection->nodeId(),
                                           QStringLiteral("BROWSE"),
                                           envelope.header.requestId,
                                           repoPath,
                                           Protocol::ErrorCode::RepoUnavailable,
                                           QStringLiteral("repo unavailable"));
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return true;
    }

    if (!m_pRepoService->canAccessRepo(repoInfo, connection->nodeId())) {
        Protocol::MessageEnvelope error = m_pRepoService->makeErrorResponse(envelope,
                                                                           QString::fromLatin1(Protocol::Command::RepoBrowseRsp),
                                                                           Protocol::ErrorCode::RepoPermissionDenied,
                                                                           QStringLiteral("repo access denied"));
        m_pRepoService->insertRepoAccessLog(repoId,
                                           connection->nodeId(),
                                           QStringLiteral("BROWSE"),
                                           envelope.header.requestId,
                                           repoPath,
                                           Protocol::ErrorCode::RepoPermissionDenied,
                                           QStringLiteral("repo access denied"));
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return true;
    }

    FaClientConnection *ownerConnection = m_mapNodeConnections.value(repoInfo.ownerNodeId, nullptr);
    if (!ownerConnection) {
        return false;
    }

    const QString physicalPath = joinRepoPath(repoInfo.sharePath, repoPath);
    if (physicalPath.isEmpty()) {
        Protocol::MessageEnvelope error = m_pRepoService->makeErrorResponse(envelope,
                                                                           QString::fromLatin1(Protocol::Command::RepoBrowseRsp),
                                                                           Protocol::ErrorCode::InvalidParam,
                                                                           QStringLiteral("repo path is invalid"));
        m_pRepoService->insertRepoAccessLog(repoId,
                                           connection->nodeId(),
                                           QStringLiteral("BROWSE"),
                                           envelope.header.requestId,
                                           repoPath,
                                           Protocol::ErrorCode::InvalidParam,
                                           QStringLiteral("repo path is invalid"));
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(error));
        return true;
    }

    PendingRepoBrowseRequest pending;
    pending.sourceConnection = connection;
    pending.repoId = repoId;
    pending.operatorNodeId = connection->nodeId();
    pending.ownerNodeId = repoInfo.ownerNodeId;
    pending.repoPath = repoPath;
    pending.physicalPath = physicalPath;
    m_mapPendingRepoBrowseRequests.insert(envelope.header.requestId, pending);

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
    if (!m_mapPendingRepoBrowseRequests.contains(envelope.header.requestId)) {
        return false;
    }

    const PendingRepoBrowseRequest pending = m_mapPendingRepoBrowseRequests.take(envelope.header.requestId);
    if (!pending.sourceConnection) {
        return true;
    }

    const int resultCode = envelope.body.value(QStringLiteral("result")).toInt(Protocol::ErrorCode::InternalError);
    const QString message = envelope.body.value(QStringLiteral("message")).toString();
    m_pRepoService->insertRepoAccessLog(pending.repoId,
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

bool FaTcpServer::authorizeTransferCreate(FaClientConnection *connection,
                                          const Protocol::MessageEnvelope &envelope,
                                          Protocol::MessageEnvelope *response)
{
    if (!connection || !response) {
        return false;
    }

    const QString sourceNodeId = envelope.body.value(QStringLiteral("source_node_id")).toString(connection->nodeId());
    const QString targetNodeId = envelope.body.value(QStringLiteral("target_node_id")).toString();
    if (sourceNodeId.isEmpty() || targetNodeId.isEmpty()) {
        return true;
    }

    QString message;
    if (!m_pNodeRegistryService->hasNodeCapability(sourceNodeId, QStringLiteral("upload"))) {
        message = QStringLiteral("transfer permission denied: source upload denied");
    } else if (!m_pNodeRegistryService->hasNodeCapability(targetNodeId, QStringLiteral("download"))) {
        message = QStringLiteral("transfer permission denied: target download denied");
    }

    if (message.isEmpty()) {
        return true;
    }

    *response = m_pTransferTaskService->makeErrorResponse(envelope,
                                                         QString::fromLatin1(Protocol::Command::TransferCreateRsp),
                                                         Protocol::ErrorCode::AccessDenied,
                                                         message);
    m_pNodeRegistryService->insertCommandLog(envelope,
                                            Protocol::ErrorCode::AccessDenied,
                                            message);
    return false;
}

bool FaTcpServer::prepareRepoDownloadTransfer(FaClientConnection *connection,
                                              Protocol::MessageEnvelope *envelope,
                                              Protocol::MessageEnvelope *response)
{
    if (!connection || !envelope || !response) {
        return false;
    }

    const quint64 repoId = envelope->body.value(QStringLiteral("repo_id")).toVariant().toULongLong();
    const QString repoPath = envelope->body.value(QStringLiteral("repo_path")).toString(
        envelope->body.value(QStringLiteral("path")).toString(QStringLiteral("/")));
    FaRepoService::RepoInfo repoInfo;
    if (repoId == 0 || !m_pRepoService->findRepo(repoId, &repoInfo)) {
        *response = m_pTransferTaskService->makeErrorResponse(*envelope,
                                                             QString::fromLatin1(Protocol::Command::TransferCreateRsp),
                                                             Protocol::ErrorCode::RepoNotFound,
                                                             QStringLiteral("repo not found"));
        if (repoId > 0) {
            m_pRepoService->insertRepoAccessLog(repoId,
                                               connection->nodeId(),
                                               QStringLiteral("DOWNLOAD"),
                                               envelope->header.requestId,
                                               repoPath,
                                               Protocol::ErrorCode::RepoNotFound,
                                               QStringLiteral("repo not found"));
        }
        return false;
    }

    if (repoInfo.repoStatus != QStringLiteral("enabled")) {
        *response = m_pTransferTaskService->makeErrorResponse(*envelope,
                                                             QString::fromLatin1(Protocol::Command::TransferCreateRsp),
                                                             Protocol::ErrorCode::RepoUnavailable,
                                                             QStringLiteral("repo unavailable"));
        m_pRepoService->insertRepoAccessLog(repoId,
                                           connection->nodeId(),
                                           QStringLiteral("DOWNLOAD"),
                                           envelope->header.requestId,
                                           repoPath,
                                           Protocol::ErrorCode::RepoUnavailable,
                                           QStringLiteral("repo unavailable"));
        return false;
    }

    if (!m_pRepoService->canAccessRepo(repoInfo, connection->nodeId())) {
        *response = m_pTransferTaskService->makeErrorResponse(*envelope,
                                                             QString::fromLatin1(Protocol::Command::TransferCreateRsp),
                                                             Protocol::ErrorCode::RepoPermissionDenied,
                                                             QStringLiteral("repo access denied"));
        m_pRepoService->insertRepoAccessLog(repoId,
                                           connection->nodeId(),
                                           QStringLiteral("DOWNLOAD"),
                                           envelope->header.requestId,
                                           repoPath,
                                           Protocol::ErrorCode::RepoPermissionDenied,
                                           QStringLiteral("repo access denied"));
        return false;
    }

    const QString physicalPath = joinRepoPath(repoInfo.sharePath, repoPath);
    if (physicalPath.isEmpty()) {
        *response = m_pTransferTaskService->makeErrorResponse(*envelope,
                                                             QString::fromLatin1(Protocol::Command::TransferCreateRsp),
                                                             Protocol::ErrorCode::InvalidParam,
                                                             QStringLiteral("repo path is invalid"));
        m_pRepoService->insertRepoAccessLog(repoId,
                                           connection->nodeId(),
                                           QStringLiteral("DOWNLOAD"),
                                           envelope->header.requestId,
                                           repoPath,
                                           Protocol::ErrorCode::InvalidParam,
                                           QStringLiteral("repo path is invalid"));
        return false;
    }

    FaClientConnection *ownerConnection = m_mapNodeConnections.value(repoInfo.ownerNodeId, nullptr);
    if (!ownerConnection) {
        *response = m_pTransferTaskService->makeErrorResponse(*envelope,
                                                             QString::fromLatin1(Protocol::Command::TransferCreateRsp),
                                                             Protocol::ErrorCode::RepoUnavailable,
                                                             QStringLiteral("repo owner node is not connected"));
        m_pRepoService->insertRepoAccessLog(repoId,
                                           connection->nodeId(),
                                           QStringLiteral("DOWNLOAD"),
                                           envelope->header.requestId,
                                           repoPath,
                                           Protocol::ErrorCode::RepoUnavailable,
                                           QStringLiteral("repo owner node is not connected"));
        return false;
    }

    QFileInfo fileInfo(physicalPath);
    envelope->body.insert(QStringLiteral("source_node_id"), repoInfo.ownerNodeId);
    envelope->body.insert(QStringLiteral("target_node_id"),
                          envelope->body.value(QStringLiteral("target_node_id")).toString(connection->nodeId()));
    envelope->body.insert(QStringLiteral("direction"), QStringLiteral("DOWNLOAD"));
    envelope->body.insert(QStringLiteral("source_path"), QDir::toNativeSeparators(physicalPath));
    envelope->body.insert(QStringLiteral("file_name"),
                          envelope->body.value(QStringLiteral("file_name")).toString(fileInfo.fileName()));
    if (!envelope->body.contains(QStringLiteral("file_size")) && fileInfo.isFile()) {
        envelope->body.insert(QStringLiteral("file_size"), QString::number(static_cast<quint64>(fileInfo.size())));
    }
    m_pRepoService->insertRepoAccessLog(repoId,
                                       connection->nodeId(),
                                       QStringLiteral("DOWNLOAD"),
                                       envelope->header.requestId,
                                       repoPath,
                                       Protocol::ErrorCode::Success,
                                       QStringLiteral("ok"));
    return true;
}

QString FaTcpServer::joinRepoPath(const QString &sharePath, const QString &repoPath) const
{
    QString relativePath = repoPath;
    relativePath.replace('\\', '/');
    while (relativePath.startsWith('/')) {
        relativePath.remove(0, 1);
    }
    relativePath = QDir::cleanPath(relativePath);
    if (relativePath == QStringLiteral(".")) {
        relativePath.clear();
    }
    if (relativePath == QStringLiteral("..") || relativePath.startsWith(QStringLiteral("../"))) {
        return QString();
    }

    QDir dir(sharePath);
    const QString rootPath = QFileInfo(dir.absolutePath()).canonicalFilePath();
    if (rootPath.isEmpty()) {
        return QString();
    }

    const QString requestedPath = relativePath.isEmpty() ? rootPath : dir.absoluteFilePath(relativePath);
    const QString canonicalRequested = QFileInfo(requestedPath).canonicalFilePath();
    const QString normalizedRequested = QDir::fromNativeSeparators(canonicalRequested.isEmpty()
        ? QDir::cleanPath(requestedPath)
        : canonicalRequested);
    const QString normalizedRoot = QDir::fromNativeSeparators(rootPath);
    if (QString::compare(normalizedRequested, normalizedRoot, Qt::CaseInsensitive) != 0 &&
        !normalizedRequested.startsWith(normalizedRoot.endsWith('/') ? normalizedRoot : normalizedRoot + '/',
                                        Qt::CaseInsensitive)) {
        return QString();
    }
    return QDir::toNativeSeparators(normalizedRequested);
}

void FaTcpServer::sendTransferReadyNotify(FaClientConnection *connection,
                                          const FaTransferTaskService::TransferInfo &transferInfo,
                                          const QString &requestId)
{
    if (!connection) {
        return;
    }

    QJsonArray relayPath;
    relayPath.append(transferInfo.sourceNodeId);
    relayPath.append(QStringLiteral("cloud"));
    relayPath.append(transferInfo.targetNodeId);

    QJsonObject transfer;
    transfer.insert(QStringLiteral("transfer_id"), transferInfo.transferId);
    transfer.insert(QStringLiteral("transfer_mode"), transferInfo.transferMode);
    transfer.insert(QStringLiteral("direction"), transferInfo.direction);
    transfer.insert(QStringLiteral("source_node_id"), transferInfo.sourceNodeId);
    transfer.insert(QStringLiteral("target_node_id"), transferInfo.targetNodeId);
    transfer.insert(QStringLiteral("relay_path"), relayPath);
    transfer.insert(QStringLiteral("task_status"), QStringLiteral("READY"));
    transfer.insert(QStringLiteral("file_name"), transferInfo.fileName);
    transfer.insert(QStringLiteral("source_path"), transferInfo.sourcePath);
    transfer.insert(QStringLiteral("target_path"), transferInfo.targetPath);
    transfer.insert(QStringLiteral("file_size"), QString::number(transferInfo.fileSize));
    transfer.insert(QStringLiteral("chunk_size"), transferInfo.chunkSize);

    Protocol::MessageEnvelope notify;
    notify.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                           QString::fromLatin1(Protocol::Command::TransferStatusNotify),
                                           QStringLiteral("cloud"),
                                           transferInfo.sourceNodeId,
                                           false);
    notify.header.requestId = requestId;
    notify.header.sessionId = connection->sessionId();
    notify.header.routePath = QStringList() << QStringLiteral("cloud") << transferInfo.sourceNodeId;
    notify.body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("repo download ready"));
    notify.body.insert(QStringLiteral("transfer"), transfer);
    connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(notify));
}

bool FaTcpServer::sendServerCacheDownloadChunk(FaClientConnection *connection,
                                               const FaTransferTaskService::TransferInfo &transferInfo,
                                               const QByteArray &payload,
                                               int chunkIndex,
                                               quint64 offset,
                                               bool isLastChunk,
                                               const QString &requestId)
{
    if (!connection) {
        return false;
    }

    const QByteArray checksum = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();
    if (!m_pTransferTaskService->recordServerCacheDownloadChunkSent(transferInfo.transferId,
                                                                   chunkIndex,
                                                                   offset,
                                                                   payload.size(),
                                                                   QString::fromLatin1(checksum))) {
        return false;
    }

    Protocol::MessageEnvelope chunk;
    chunk.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                          QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk),
                                          QStringLiteral("cloud"),
                                          connection->nodeId(),
                                          false);
    if (!requestId.isEmpty()) {
        chunk.header.requestId = requestId;
    }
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
    connection->sendBinaryFrame(Protocol::FaBinaryFrameCodec::ServerCacheDownloadChunk, chunk, payload);
    return true;
}

bool FaTcpServer::resendServerCacheDownloadChunk(const FaTransferTaskService::ChunkRetryInfo &retryInfo)
{
    FaClientConnection *targetConnection = m_mapNodeConnections.value(retryInfo.targetNodeId, nullptr);
    if (!targetConnection) {
        return false;
    }

    QFile file(retryInfo.serverCachePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    if (!file.seek(static_cast<qint64>(retryInfo.chunkOffset))) {
        return false;
    }

    const QByteArray payload = file.read(retryInfo.chunkSize);
    if (payload.isEmpty()) {
        return false;
    }

    FaTransferTaskService::TransferInfo transferInfo;
    transferInfo.transferId = retryInfo.transferId;
    transferInfo.transferMode = QStringLiteral("SERVER_CACHE");
    transferInfo.sourceNodeId = retryInfo.sourceNodeId;
    transferInfo.targetNodeId = retryInfo.targetNodeId;
    transferInfo.direction = QStringLiteral("UPLOAD");
    transferInfo.fileName = retryInfo.fileName;
    transferInfo.sourcePath = retryInfo.sourcePath;
    transferInfo.targetPath = retryInfo.targetPath;
    transferInfo.fileSize = retryInfo.fileSize;
    transferInfo.chunkSize = retryInfo.transferChunkSize;
    transferInfo.taskStatus = QStringLiteral("TRANSFERRING");
    transferInfo.serverCacheToken = retryInfo.serverCacheToken;
    transferInfo.serverCachePath = retryInfo.serverCachePath;

    const bool isLastChunk = retryInfo.chunkOffset + static_cast<quint64>(payload.size()) >= retryInfo.fileSize;
    return sendServerCacheDownloadChunk(targetConnection,
                                        transferInfo,
                                        payload,
                                        retryInfo.chunkIndex,
                                        retryInfo.chunkOffset,
                                        isLastChunk,
                                        QString());
}

void FaTcpServer::sendAckToConnection(FaClientConnection *connection,
                                      const Protocol::MessageEnvelope &ack) const
{
    if (!connection) {
        return;
    }

    if (!connection->supportsBinaryAck()) {
        connection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(ack));
        return;
    }

    Protocol::MessageEnvelope frameAck = ack;
    QByteArray payload;
    if (m_pNodeRegistryService->ackProtocolVersion() >= Protocol::AckProtocol::LegacyJsonRemoveInVersion) {
        payload = Protocol::FaBinaryFrameCodec::encodeChunkAckPayloadV2(ack.body);
        frameAck.body = QJsonObject();
    }
    connection->sendBinaryFrame(Protocol::FaBinaryFrameCodec::FileChunkAck, frameAck, payload);
}

Protocol::MessageEnvelope FaTcpServer::makeChunkRetryNotify(const FaTransferTaskService::ChunkRetryInfo &retryInfo) const
{
    Protocol::MessageEnvelope notify;
    notify.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                           QString::fromLatin1(Protocol::Command::FileChunkRetryNotify),
                                           QStringLiteral("cloud"),
                                           retryInfo.sourceNodeId,
                                           false);
    notify.header.routePath = QStringList() << QStringLiteral("cloud") << retryInfo.sourceNodeId;
    notify.body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("retry chunk"));
    notify.body.insert(QStringLiteral("transfer_id"), retryInfo.transferId);
    notify.body.insert(QStringLiteral("transfer_mode"), retryInfo.transferMode.isEmpty() ? QStringLiteral("RELAY") : retryInfo.transferMode);
    if (!retryInfo.retryStage.isEmpty()) {
        notify.body.insert(QStringLiteral("retry_stage"), retryInfo.retryStage);
    }
    notify.body.insert(QStringLiteral("source_node_id"), retryInfo.sourceNodeId);
    notify.body.insert(QStringLiteral("target_node_id"), retryInfo.targetNodeId);
    notify.body.insert(QStringLiteral("source_path"), retryInfo.sourcePath);
    notify.body.insert(QStringLiteral("target_path"), retryInfo.targetPath);
    notify.body.insert(QStringLiteral("file_name"), retryInfo.fileName);
    if (!retryInfo.serverCacheToken.isEmpty()) {
        notify.body.insert(QStringLiteral("cache_token"), retryInfo.serverCacheToken);
    }
    notify.body.insert(QStringLiteral("file_size"), QString::number(retryInfo.fileSize));
    notify.body.insert(QStringLiteral("transfer_chunk_size"), retryInfo.transferChunkSize);
    notify.body.insert(QStringLiteral("chunk_index"), retryInfo.chunkIndex);
    notify.body.insert(QStringLiteral("chunk_offset"), QString::number(retryInfo.chunkOffset));
    notify.body.insert(QStringLiteral("chunk_size"), retryInfo.chunkSize);
    notify.body.insert(QStringLiteral("retry_count"), retryInfo.retryCount + 1);
    notify.body.insert(QStringLiteral("max_retry_count"), retryInfo.maxRetryCount);
    return notify;
}

Protocol::MessageEnvelope FaTcpServer::makeTransferFailedNotify(const FaTransferTaskService::ChunkRetryInfo &retryInfo,
                                                                const QString &toNodeId) const
{
    const QString failedReason = retryInfo.failedReason.isEmpty()
        ? QStringLiteral("chunk %1 retry exceeded max count %2")
              .arg(retryInfo.chunkIndex)
              .arg(retryInfo.maxRetryCount)
        : retryInfo.failedReason;

    QJsonArray relayPath;
    relayPath.append(retryInfo.sourceNodeId);
    relayPath.append(QStringLiteral("cloud"));
    relayPath.append(retryInfo.targetNodeId);

    QJsonObject transfer;
    transfer.insert(QStringLiteral("transfer_id"), retryInfo.transferId);
    transfer.insert(QStringLiteral("transfer_mode"), retryInfo.transferMode.isEmpty() ? QStringLiteral("RELAY") : retryInfo.transferMode);
    transfer.insert(QStringLiteral("direction"), QStringLiteral("UPLOAD"));
    transfer.insert(QStringLiteral("source_node_id"), retryInfo.sourceNodeId);
    transfer.insert(QStringLiteral("target_node_id"), retryInfo.targetNodeId);
    transfer.insert(QStringLiteral("relay_path"), relayPath);
    transfer.insert(QStringLiteral("task_status"), QStringLiteral("FAILED"));
    transfer.insert(QStringLiteral("file_name"), retryInfo.fileName);
    transfer.insert(QStringLiteral("source_path"), retryInfo.sourcePath);
    transfer.insert(QStringLiteral("target_path"), retryInfo.targetPath);
    transfer.insert(QStringLiteral("file_size"), QString::number(retryInfo.fileSize));
    transfer.insert(QStringLiteral("chunk_size"), retryInfo.transferChunkSize);
    transfer.insert(QStringLiteral("failed_reason"), failedReason);

    QJsonObject failedChunk;
    failedChunk.insert(QStringLiteral("chunk_index"), retryInfo.chunkIndex);
    failedChunk.insert(QStringLiteral("chunk_offset"), QString::number(retryInfo.chunkOffset));
    failedChunk.insert(QStringLiteral("chunk_size"), retryInfo.chunkSize);
    failedChunk.insert(QStringLiteral("retry_count"), retryInfo.retryCount);
    failedChunk.insert(QStringLiteral("max_retry_count"), retryInfo.maxRetryCount);

    Protocol::MessageEnvelope notify;
    notify.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                           QString::fromLatin1(Protocol::Command::TransferStatusNotify),
                                           QStringLiteral("cloud"),
                                           toNodeId,
                                           false);
    notify.header.routePath = QStringList() << QStringLiteral("cloud") << toNodeId;
    notify.body = Protocol::makeResultBody(Protocol::ErrorCode::TransferTimeout, failedReason);
    notify.body.insert(QStringLiteral("transfer"), transfer);
    notify.body.insert(QStringLiteral("failed_chunk"), failedChunk);
    return notify;
}

void FaTcpServer::notifyTransferFailed(const FaTransferTaskService::TransferInfo &transferInfo,
                                       int chunkIndex,
                                       quint64 offset,
                                       int chunkSize,
                                       const QString &reason)
{
    FaTransferTaskService::ChunkRetryInfo failedInfo;
    failedInfo.transferId = transferInfo.transferId;
    failedInfo.transferMode = transferInfo.transferMode;
    failedInfo.sourceNodeId = transferInfo.sourceNodeId;
    failedInfo.targetNodeId = transferInfo.targetNodeId;
    failedInfo.sourcePath = transferInfo.sourcePath;
    failedInfo.targetPath = transferInfo.targetPath;
    failedInfo.fileName = transferInfo.fileName;
    failedInfo.fileSize = transferInfo.fileSize;
    failedInfo.transferChunkSize = transferInfo.chunkSize;
    failedInfo.chunkIndex = chunkIndex;
    failedInfo.chunkOffset = offset;
    failedInfo.chunkSize = chunkSize;
    failedInfo.failedReason = reason;

    FaClientConnection *sourceConnection = m_mapNodeConnections.value(transferInfo.sourceNodeId, nullptr);
    if (sourceConnection) {
        sourceConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(
            makeTransferFailedNotify(failedInfo, transferInfo.sourceNodeId)));
    }

    if (transferInfo.targetNodeId != transferInfo.sourceNodeId) {
        FaClientConnection *targetConnection = m_mapNodeConnections.value(transferInfo.targetNodeId, nullptr);
        if (targetConnection) {
            targetConnection->sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(
                makeTransferFailedNotify(failedInfo, transferInfo.targetNodeId)));
        }
    }
}

} // 命名空间 Server
} // 命名空间 FileAuto
