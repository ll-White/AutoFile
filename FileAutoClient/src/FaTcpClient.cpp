#include "FaTcpClient.h"

#include "log/FaLogger.h"
#include "protocol/FaJsonUtil.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonArray>
#include <QtCore/QRegExp>
#include <QtCore/QSysInfo>
#include <QtCore/QVariant>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkInterface>

namespace FileAuto {
namespace Client {

FaTcpClient::FaTcpClient(QObject *parent)
    : QObject(parent)
    , m_strAuthToken(QStringLiteral("pre_shared_token"))
    , m_listCapabilities(QStringList() << QStringLiteral("browse")
                                   << QStringLiteral("upload")
                                   << QStringLiteral("download")
                                   << QStringLiteral("relay")
                                   << QStringLiteral("repo"))
{
    QString hostName = QSysInfo::machineHostName().toLower();
    if (hostName.isEmpty()) {
        hostName = QStringLiteral("local");
    }
    hostName.replace(' ', '-');
    m_strNodeId = QStringLiteral("edge-%1").arg(hostName);

    m_timerReconnect.setInterval(3000);
    m_timerReconnectCountdown.setInterval(1000);
    m_timerHeartbeat.setInterval(m_nHeartbeatIntervalSec * 1000);
    connect(&m_timerReconnect, &QTimer::timeout, this, &FaTcpClient::slotConnectToServer);
    connect(&m_timerReconnectCountdown, &QTimer::timeout, this, &FaTcpClient::slotReconnectCountdown);
    connect(&m_timerHeartbeat, &QTimer::timeout, this, &FaTcpClient::slotSendHeartbeat);
    connect(&m_tcpSocket, &QTcpSocket::connected, this, &FaTcpClient::slotConnected);
    connect(&m_tcpSocket, &QTcpSocket::disconnected, this, &FaTcpClient::slotDisconnected);
    connect(&m_tcpSocket, QOverload<QAbstractSocket::SocketError>::of(&QTcpSocket::error),
            this, &FaTcpClient::slotError);
    connect(&m_tcpSocket, &QTcpSocket::readyRead, this, &FaTcpClient::slotReadyRead);

    const QString envRoots = qEnvironmentVariable("FILEAUTO_BROWSE_ROOTS");
    bool hasConfiguredBrowseRoot = false;
    for (const QString &root : envRoots.split(QRegExp(QStringLiteral("[,;|]+")), QString::SkipEmptyParts)) {
        const int beforeCount = m_listAllowedBrowseRoots.size();
        addAllowedBrowseRoot(root.trimmed());
        hasConfiguredBrowseRoot = hasConfiguredBrowseRoot || m_listAllowedBrowseRoots.size() > beforeCount;
    }
    if (!hasConfiguredBrowseRoot) {
        addAllowedBrowseRoot(QDir::currentPath());
    }
    m_bEnableChecksumFailureInjection = qEnvironmentVariable("FILEAUTO_TEST_CHECKSUM_FAIL").trimmed() == QStringLiteral("1");
    m_bReportBinaryAckSupport = qEnvironmentVariable("FILEAUTO_TEST_DISABLE_BINARY_ACK").trimmed() != QStringLiteral("1");
    m_bUseLegacyJsonAckForTest = qEnvironmentVariable("FILEAUTO_TEST_LEGACY_JSON_ACK").trimmed() == QStringLiteral("1");
    const QString envAuthToken = qEnvironmentVariable("FILEAUTO_AUTH_TOKEN").trimmed();
    if (!envAuthToken.isEmpty()) {
        m_strAuthToken = envAuthToken;
    }
    const QString envCapabilities = qEnvironmentVariable("FILEAUTO_CAPABILITIES").trimmed();
    if (!envCapabilities.isEmpty()) {
        m_listCapabilities = envCapabilities.split(QRegExp(QStringLiteral("[,;|\\s]+")), QString::SkipEmptyParts);
    }
}

void FaTcpClient::start(const QString &host,
                        quint16 port,
                        bool reportDemoChildren,
                        const QString &nodeIdOverride,
                        const QString &transferTargetNodeId,
                        bool enableDemoTransfer,
                        bool enableServerCacheDemo,
                        bool enableResumeDemo,
                        bool enableSparseResumeDemo,
                        bool enableReconnectResumeDemo,
                        bool enableRetryDemo,
                        bool enableRetryFailDemo,
                        bool enableServerCacheRetryDemo,
                        bool enableServerCacheUploadRetryDemo,
                        bool enableRepoDemoFlow,
                        const QString &authToken,
                        const QString &capabilities)
{
    m_strHost = host;
    m_nPort = port;
    m_bReportDemoChildren = reportDemoChildren;
    if (!nodeIdOverride.isEmpty()) {
        m_strNodeId = nodeIdOverride;
    }
    m_strTransferTargetNodeId = transferTargetNodeId;
    m_bEnableDemoTransfer = enableDemoTransfer;
    m_bEnableServerCacheDemo = enableServerCacheDemo || enableServerCacheRetryDemo || enableServerCacheUploadRetryDemo;
    m_bEnableResumeDemo = enableResumeDemo;
    m_bEnableSparseResumeDemo = enableSparseResumeDemo;
    m_bEnableReconnectResumeDemo = enableReconnectResumeDemo;
    m_bEnableRetryDemo = enableRetryDemo;
    m_bEnableRetryFailDemo = enableRetryFailDemo;
    m_bEnableServerCacheRetryDemo = enableServerCacheRetryDemo;
    m_bEnableServerCacheUploadRetryDemo = enableServerCacheUploadRetryDemo;
    m_bEnableRepoDemoFlow = enableRepoDemoFlow;
    if (!authToken.trimmed().isEmpty()) {
        m_strAuthToken = authToken.trimmed();
    }
    if (!capabilities.trimmed().isEmpty()) {
        m_listCapabilities = capabilities.split(QRegExp(QStringLiteral("[,;|\\s]+")), QString::SkipEmptyParts);
    }
    emit sigStatusChanged(QStringLiteral("准备连接 %1:%2").arg(m_strHost).arg(m_nPort));
    emit sigLogMessage(QStringLiteral("client node_id=%1").arg(m_strNodeId));
    slotConnectToServer();
    m_timerReconnect.start();
}

void FaTcpClient::sendJsonLine(const QByteArray &jsonLine)
{
    if (m_tcpSocket.state() != QAbstractSocket::ConnectedState) {
        return;
    }

    QByteArray line = jsonLine;
    if (!line.endsWith('\n')) {
        line.append('\n');
    }
    m_tcpSocket.write(line);
}

void FaTcpClient::sendBinaryFrame(Protocol::FaBinaryFrameCodec::FrameType frameType,
                                  const Protocol::MessageEnvelope &envelope,
                                  const QByteArray &payload)
{
    if (m_tcpSocket.state() != QAbstractSocket::ConnectedState) {
        return;
    }

    m_tcpSocket.write(Protocol::FaBinaryFrameCodec::encode(frameType, envelope, payload));
}

void FaTcpClient::requestOnlineNodes()
{
    slotSendOnlineNodeListRequest();
}

void FaTcpClient::requestNodeTree()
{
    slotSendNodeTreeRequest();
}

void FaTcpClient::requestBrowseRoots(const QString &targetNodeId)
{
    slotSendBrowseRootsRequest(targetNodeId);
}

void FaTcpClient::requestBrowseList(const QString &targetNodeId, const QString &path)
{
    slotSendBrowseListRequest(targetNodeId, path);
}

void FaTcpClient::registerRepository(const QString &repoName,
                                     const QString &sharePath,
                                     const QString &scopeType,
                                     const QString &scopeValue)
{
    slotSendRepoRegisterRequest(repoName, sharePath, scopeType, scopeValue);
}

void FaTcpClient::requestRepoList(const QString &keyword)
{
    slotSendRepoListRequest(keyword);
}

void FaTcpClient::requestRepoBrowse(quint64 repoId, const QString &path)
{
    slotSendRepoBrowseRequest(repoId, path);
}

void FaTcpClient::disableRepository(quint64 repoId)
{
    slotSendRepoDisableRequest(repoId);
}

void FaTcpClient::createDemoTransfer(const QString &targetNodeId, bool serverCacheMode)
{
    if (!targetNodeId.isEmpty()) {
        m_strTransferTargetNodeId = targetNodeId;
    }
    m_bEnableServerCacheDemo = serverCacheMode;
    slotSendTransferCreateRequest(true);
}

void FaTcpClient::createTransfer(const QString &targetNodeId,
                                 const QString &sourcePath,
                                 const QString &targetPath,
                                 const QString &transferMode,
                                 int chunkSize)
{
    slotSendTransferCreateRequest(targetNodeId, sourcePath, targetPath, transferMode, chunkSize, true);
}

void FaTcpClient::createRepoDownload(quint64 repoId,
                                     const QString &repoPath,
                                     const QString &targetPath,
                                     const QString &transferMode,
                                     int chunkSize)
{
    if (m_strSessionId.isEmpty() || repoId == 0 || targetPath.trimmed().isEmpty()) {
        emit sigLogMessage(QStringLiteral("repo download skipped because repo_id or target_path is missing"));
        return;
    }

    const QString effectiveMode = transferMode.compare(QStringLiteral("SERVER_CACHE"), Qt::CaseInsensitive) == 0
        ? QStringLiteral("SERVER_CACHE")
        : QStringLiteral("RELAY");
    const int effectiveChunkSize = qBound(1024, chunkSize, 16 * 1024 * 1024);
    const QString effectiveRepoPath = repoPath.trimmed().isEmpty() ? QStringLiteral("/") : repoPath.trimmed();
    const QString effectiveTargetPath = QDir::toNativeSeparators(targetPath.trimmed());

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::TransferCreateReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("repo_id"), QString::number(repoId));
    envelope.body.insert(QStringLiteral("repo_path"), effectiveRepoPath);
    envelope.body.insert(QStringLiteral("target_node_id"), m_strNodeId);
    envelope.body.insert(QStringLiteral("direction"), QStringLiteral("DOWNLOAD"));
    envelope.body.insert(QStringLiteral("transfer_mode"), effectiveMode);
    envelope.body.insert(QStringLiteral("target_path"), effectiveTargetPath);
    envelope.body.insert(QStringLiteral("chunk_size"), effectiveChunkSize);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
    emit sigLogMessage(QStringLiteral("repo download create sent repo_id=%1 path=%2 target=%3")
                        .arg(repoId)
                        .arg(effectiveRepoPath, effectiveTargetPath));
}

void FaTcpClient::requestCancelTransfer(const QString &transferId)
{
    if (m_strSessionId.isEmpty() || transferId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::TransferCancelReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("transfer_id"), transferId);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
    emit sigLogMessage(QStringLiteral("cancel transfer request sent transfer_id=%1").arg(transferId));
}

void FaTcpClient::slotConnectToServer()
{
    if (m_tcpSocket.state() == QAbstractSocket::ConnectedState ||
        m_tcpSocket.state() == QAbstractSocket::ConnectingState) {
        return;
    }

    FaLogger::info(QStringLiteral("connect to server %1:%2").arg(m_strHost).arg(m_nPort));
    emit sigStatusChanged(QStringLiteral("正在连接 %1:%2").arg(m_strHost).arg(m_nPort));
    emit sigLogMessage(QStringLiteral("connect to server %1:%2").arg(m_strHost).arg(m_nPort));
    m_tcpSocket.connectToHost(m_strHost, m_nPort);
}

void FaTcpClient::slotConnected()
{
    FaLogger::info(QStringLiteral("connected to server"));
    emit sigStatusChanged(QStringLiteral("已连接，正在注册"));
    emit sigLogMessage(QStringLiteral("connected to server"));
    sendRegister();
}

void FaTcpClient::slotDisconnected()
{
    FaLogger::warn(QStringLiteral("server disconnected"));
    emit sigStatusChanged(QStringLiteral("连接断开"));
    emit sigLogMessage(QStringLiteral("server disconnected"));
    m_timerHeartbeat.stop();
    m_strSessionId.clear();

    // 启动重连倒计时
    m_nReconnectCountdown = 3;
    m_timerReconnectCountdown.start();
    emit sigReconnectState(true, m_nReconnectCountdown);
}

void FaTcpClient::slotDisconnect()
{
    // 手动断开：停止所有定时器，断开 socket
    m_timerReconnect.stop();
    m_timerReconnectCountdown.stop();
    m_timerHeartbeat.stop();
    m_nReconnectCountdown = 0;
    emit sigReconnectState(false, 0);

    if (m_tcpSocket.state() != QAbstractSocket::UnconnectedState) {
        m_tcpSocket.disconnectFromHost();
    }
    emit sigStatusChanged(QStringLiteral("已断开"));
    emit sigLogMessage(QStringLiteral("user disconnected"));
    m_strSessionId.clear();
}

void FaTcpClient::slotReconnectCountdown()
{
    if (m_nReconnectCountdown > 0) {
        --m_nReconnectCountdown;
        emit sigReconnectState(true, m_nReconnectCountdown);
    }
    if (m_nReconnectCountdown <= 0) {
        m_timerReconnectCountdown.stop();
        emit sigReconnectState(false, 0);
    }
}

void FaTcpClient::slotError(QAbstractSocket::SocketError)
{
    FaLogger::warn(QStringLiteral("tcp client error: %1").arg(m_tcpSocket.errorString()));
    emit sigStatusChanged(QStringLiteral("连接错误：%1").arg(m_tcpSocket.errorString()));
    emit sigLogMessage(QStringLiteral("tcp client error: %1").arg(m_tcpSocket.errorString()));
}

void FaTcpClient::slotReadyRead()
{
    m_byteBuffer.append(m_tcpSocket.readAll());
    while (!m_byteBuffer.isEmpty()) {
        if (Protocol::FaBinaryFrameCodec::startsWithMagic(m_byteBuffer)) {
            Protocol::FaBinaryFrameCodec::FrameType frameType;
            Protocol::MessageEnvelope envelope;
            QByteArray payload;
            QString errorMessage;
            if (!Protocol::FaBinaryFrameCodec::tryDecode(&m_byteBuffer,
                                                         &frameType,
                                                         &envelope,
                                                         &payload,
                                                         &errorMessage)) {
                if (!errorMessage.isEmpty()) {
                    FaLogger::warn(QStringLiteral("bad binary frame from server: %1").arg(errorMessage));
                    m_byteBuffer.clear();
                }
                break;
            }
            if (frameType == Protocol::FaBinaryFrameCodec::FileChunkAck &&
                !payload.isEmpty() &&
                !decodeBinaryAckPayload(&envelope, payload, envelope.header.cmd)) {
                m_byteBuffer.clear();
                break;
            }

            FaLogger::info(QStringLiteral("recv bin cmd=%1 request_id=%2 from=%3 size=%4")
                               .arg(envelope.header.cmd,
                                    envelope.header.requestId,
                                    envelope.header.fromNodeId)
                               .arg(payload.size()));

            if (frameType == Protocol::FaBinaryFrameCodec::FileChunkAck &&
                envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunkAck)) {
                handleFileChunkAck(envelope);
            } else if (frameType == Protocol::FaBinaryFrameCodec::FileChunkAck &&
                       envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheUploadAck)) {
                handleServerCacheUploadAck(envelope);
            } else if (frameType == Protocol::FaBinaryFrameCodec::FileChunk &&
                envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunk)) {
                handleBinaryFileChunk(envelope, payload);
            } else if (frameType == Protocol::FaBinaryFrameCodec::ServerCacheDownloadChunk &&
                       envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk)) {
                handleBinaryServerCacheDownloadChunk(envelope, payload);
            } else {
                FaLogger::warn(QStringLiteral("unsupported binary frame cmd=%1").arg(envelope.header.cmd));
            }
            continue;
        }

        const int newlineIndex = m_byteBuffer.indexOf('\n');
        if (newlineIndex < 0) {
            break;
        }
        const QByteArray line = m_byteBuffer.left(newlineIndex).trimmed();
        m_byteBuffer.remove(0, newlineIndex + 1);
        if (line.isEmpty()) {
            continue;
        }

        Protocol::MessageEnvelope envelope;
        QString errorMessage;
        if (!Protocol::FaJsonUtil::parseEnvelope(line, &envelope, &errorMessage)) {
            FaLogger::warn(QStringLiteral("bad packet from server: %1").arg(errorMessage));
            continue;
        }

        handleEnvelope(envelope);
    }
}

void FaTcpClient::slotSendHeartbeat()
{
    if (m_strSessionId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::NodeHeartbeatReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");

    QJsonObject load;
    load.insert(QStringLiteral("cpu"), 0);
    load.insert(QStringLiteral("memory"), 0);
    load.insert(QStringLiteral("disk_free_mb"), 0);
    load.insert(QStringLiteral("uploading_tasks"), 0);
    load.insert(QStringLiteral("downloading_tasks"), 0);

    envelope.body.insert(QStringLiteral("node_id"), m_strNodeId);
    envelope.body.insert(QStringLiteral("session_id"), m_strSessionId);
    envelope.body.insert(QStringLiteral("load"), load);
    envelope.body.insert(QStringLiteral("children"), m_bReportDemoChildren ? buildDemoChildren() : QJsonArray());

    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::slotSendOnlineNodeListRequest()
{
    if (m_strSessionId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::OnlineNodeListReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");

    QJsonObject filter;
    filter.insert(QStringLiteral("only_online"), true);
    filter.insert(QStringLiteral("node_name_like"), QString());
    filter.insert(QStringLiteral("capability"), QString());

    QJsonObject page;
    page.insert(QStringLiteral("page_no"), 1);
    page.insert(QStringLiteral("page_size"), 200);

    envelope.body.insert(QStringLiteral("filter"), filter);
    envelope.body.insert(QStringLiteral("page"), page);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::slotSendNodeTreeRequest()
{
    if (m_strSessionId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::NodeTreeReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");

    QJsonObject filter;
    filter.insert(QStringLiteral("include_offline"), true);
    envelope.body.insert(QStringLiteral("filter"), filter);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::sendRegister()
{
    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::NodeRegisterReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");

    QJsonObject auth;
    auth.insert(QStringLiteral("auth_type"), QStringLiteral("token"));
    auth.insert(QStringLiteral("token"), m_strAuthToken);

    envelope.body.insert(QStringLiteral("auth"), auth);
    envelope.body.insert(QStringLiteral("node"), buildNodeJson());
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::handleEnvelope(const Protocol::MessageEnvelope &envelope)
{
    FaLogger::info(QStringLiteral("recv cmd=%1 request_id=%2")
                       .arg(envelope.header.cmd, envelope.header.requestId));
    emit sigLogMessage(QStringLiteral("recv %1 request_id=%2").arg(envelope.header.cmd, envelope.header.requestId));

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeRegisterRsp)) {
        if (envelope.body.value(QStringLiteral("result")).toInt() != Protocol::ErrorCode::Success) {
            FaLogger::error(QStringLiteral("register failed: %1").arg(envelope.body.value(QStringLiteral("message")).toString()));
            emit sigStatusChanged(QStringLiteral("注册失败"));
            emit sigLogMessage(QStringLiteral("register failed: %1").arg(envelope.body.value(QStringLiteral("message")).toString()));
            return;
        }

        const QJsonObject session = envelope.body.value(QStringLiteral("session")).toObject();
        m_strSessionId = session.value(QStringLiteral("session_id")).toString();
        m_nHeartbeatIntervalSec = session.value(QStringLiteral("heartbeat_interval_sec")).toInt(3);
        const QJsonObject protocol = envelope.body.value(QStringLiteral("protocol")).toObject();
        const QString ackTransport = protocol.value(QStringLiteral("ack_transport")).toString(
            QString::fromLatin1(Protocol::AckTransport::BinaryFrame));
        const int ackProtocolVersion = protocol.value(QStringLiteral("ack_protocol_version")).toInt(1);
        const int legacyJsonAckRemoveInVersion = protocol.value(
            QStringLiteral("legacy_json_ack_remove_in_protocol_version")).toInt(0);
        const QString binaryAckPayloadFormat = protocol.value(QStringLiteral("binary_ack_payload_format")).toString();
        m_nAckProtocolVersion = ackProtocolVersion;
        m_bEnableBinaryAck = ackTransport != QString::fromLatin1(Protocol::AckTransport::LegacyJson);
        m_timerHeartbeat.setInterval(m_nHeartbeatIntervalSec * 1000);
        m_timerHeartbeat.start();

        FaLogger::info(QStringLiteral("register success, session_id=%1 ack_transport=%2 ack_protocol_version=%3 legacy_json_ack_remove_in_protocol_version=%4 binary_ack_payload_format=%5")
                           .arg(m_strSessionId,
                                ackTransport,
                                QString::number(ackProtocolVersion),
                                QString::number(legacyJsonAckRemoveInVersion),
                                binaryAckPayloadFormat));
        emit sigStatusChanged(QStringLiteral("已注册，心跳间隔 %1 秒").arg(m_nHeartbeatIntervalSec));
        m_timerReconnectCountdown.stop();
        m_nReconnectCountdown = 0;
        emit sigReconnectState(false, 0);
        emit sigRegistered(m_strNodeId, m_strSessionId);
        emit sigLogMessage(QStringLiteral("register success session_id=%1").arg(m_strSessionId));
        slotSendHeartbeat();
        slotSendOnlineNodeListRequest();
        slotSendNodeTreeRequest();
        slotSendBrowseRootsRequest();
        slotSendRepoRegisterRequest();
        const QList<QString> pendingTransferIds = m_setReconnectResumePendingTransfers.values();
        for (const QString &transferId : pendingTransferIds) {
            if (!m_mapTransfers.contains(transferId)) {
                m_setReconnectResumePendingTransfers.remove(transferId);
                continue;
            }
            FaLogger::info(QStringLiteral("reconnect resume query transfer_id=%1").arg(transferId));
            emit sigLogMessage(QStringLiteral("reconnect resume query transfer_id=%1").arg(transferId));
            m_setReconnectResumePendingTransfers.remove(transferId);
            sendResumeQuery(transferId);
        }
        return;
    }

    if (isBrowseRequest(envelope.header.cmd)) {
        handleBrowseRequest(envelope);
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::OnlineNodeListRsp) ||
        envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeListRsp)) {
        FaLogger::info(QStringLiteral("online node total=%1")
                           .arg(envelope.body.value(QStringLiteral("total")).toInt()));
        emit sigNodeListUpdated(envelope.body.value(QStringLiteral("nodes")).toArray());
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeTreeRsp)) {
        FaLogger::info(QStringLiteral("node tree total=%1")
                           .arg(envelope.body.value(QStringLiteral("total")).toInt()));
        emit sigNodeTreeUpdated(envelope.body.value(QStringLiteral("nodes")).toArray());
        return;
    }

    if (isBrowseResponse(envelope.header.cmd)) {
        FaLogger::info(QStringLiteral("browse response cmd=%1 result=%2 entries=%3")
                           .arg(envelope.header.cmd)
                           .arg(envelope.body.value(QStringLiteral("result")).toInt())
                           .arg(envelope.body.value(QStringLiteral("entries")).toArray().size()));
        emit sigBrowseResultUpdated(envelope.header.cmd, envelope.body.value(QStringLiteral("entries")).toArray());
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoRegisterRsp)) {
        if (envelope.body.value(QStringLiteral("result")).toInt() == Protocol::ErrorCode::Success) {
            m_nLastRepoId = envelope.body.value(QStringLiteral("repo_id")).toVariant().toULongLong();
            FaLogger::info(QStringLiteral("repo registered repo_id=%1").arg(m_nLastRepoId));
            emit sigLogMessage(QStringLiteral("repo registered repo_id=%1").arg(m_nLastRepoId));
            if (m_bEnableRepoDemoFlow) {
                slotSendRepoListRequest();
            }
        } else {
            FaLogger::warn(QStringLiteral("repo register failed: %1").arg(envelope.body.value(QStringLiteral("message")).toString()));
            emit sigLogMessage(QStringLiteral("repo register failed: %1").arg(envelope.body.value(QStringLiteral("message")).toString()));
        }
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoListRsp)) {
        const QJsonArray repos = envelope.body.value(QStringLiteral("repos")).toArray();
        FaLogger::info(QStringLiteral("repo list total=%1").arg(repos.size()));
        emit sigRepoListUpdated(repos);
        if (m_bEnableRepoDemoFlow && !repos.isEmpty()) {
            const quint64 repoId = repos.at(0).toObject().value(QStringLiteral("repo_id")).toVariant().toULongLong();
            if (repoId > 0) {
                slotSendRepoBrowseRequest(repoId);
            }
        }
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoBrowseRsp)) {
        FaLogger::info(QStringLiteral("repo browse result=%1 entries=%2")
                           .arg(envelope.body.value(QStringLiteral("result")).toInt())
                           .arg(envelope.body.value(QStringLiteral("entries")).toArray().size()));
        emit sigRepoBrowseUpdated(envelope.body.value(QStringLiteral("entries")).toArray());
        if (m_bEnableRepoDemoFlow &&
            envelope.body.value(QStringLiteral("result")).toInt() == Protocol::ErrorCode::Success) {
            const quint64 repoId = envelope.body.value(QStringLiteral("repo_id")).toVariant().toULongLong();
            slotSendRepoDisableRequest(repoId);
        }
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoDisableRsp)) {
        FaLogger::info(QStringLiteral("repo disable result=%1 message=%2")
                           .arg(envelope.body.value(QStringLiteral("result")).toInt())
                           .arg(envelope.body.value(QStringLiteral("message")).toString()));
        emit sigLogMessage(QStringLiteral("repo disable result=%1").arg(envelope.body.value(QStringLiteral("result")).toInt()));
        if (m_bEnableRepoDemoFlow && m_bEnableDemoTransfer) {
            slotSendTransferCreateRequest();
        }
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::TransferCreateRsp)) {
        const QJsonObject transfer = envelope.body.value(QStringLiteral("transfer")).toObject();
        if (envelope.body.value(QStringLiteral("result")).toInt() == Protocol::ErrorCode::Success) {
            TransferRuntime runtime;
            runtime.transferId = transfer.value(QStringLiteral("transfer_id")).toString();
            runtime.targetNodeId = transfer.value(QStringLiteral("target_node_id")).toString();
            runtime.sourcePath = transfer.value(QStringLiteral("source_path")).toString();
            runtime.targetPath = transfer.value(QStringLiteral("target_path")).toString();
            runtime.fileSize = transfer.value(QStringLiteral("file_size")).toVariant().toULongLong();
            runtime.chunkSize = transfer.value(QStringLiteral("chunk_size")).toInt(1024);
            runtime.totalChunks = runtime.fileSize == 0 ? 0 : static_cast<int>((runtime.fileSize + runtime.chunkSize - 1) / runtime.chunkSize);
            runtime.transferMode = transfer.value(QStringLiteral("transfer_mode")).toString();
            runtime.serverCacheToken = transfer.value(QStringLiteral("server_cache_token")).toString();
            m_mapTransfers.insert(runtime.transferId, runtime);
            if (runtime.transferMode == QStringLiteral("SERVER_CACHE") && transfer.value(QStringLiteral("task_status")).toString() == QStringLiteral("READY")) {
                sendServerCacheUploadChunks(runtime.transferId);
            }
        }
        FaLogger::info(QStringLiteral("transfer create result=%1 transfer_id=%2 status=%3")
                           .arg(envelope.body.value(QStringLiteral("result")).toInt())
                           .arg(transfer.value(QStringLiteral("transfer_id")).toString(),
                                transfer.value(QStringLiteral("task_status")).toString()));
        emit sigTransferUpdated(transfer);
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::TransferAcceptReq)) {
        handleTransferAcceptRequest(envelope);
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::TransferStatusNotify)) {
        const QJsonObject transfer = envelope.body.value(QStringLiteral("transfer")).toObject();
        const QString transferId = transfer.value(QStringLiteral("transfer_id")).toString();
        const QString status = transfer.value(QStringLiteral("task_status")).toString();
        FaLogger::info(QStringLiteral("transfer status notify transfer_id=%1 status=%2")
                           .arg(transferId, status));
        emit sigTransferUpdated(transfer);
        if (status == QStringLiteral("READY")) {
            const QString transferMode = transfer.value(QStringLiteral("transfer_mode")).toString();
            if (!m_mapTransfers.contains(transferId)) {
                TransferRuntime runtime;
                runtime.transferId = transferId;
                runtime.targetNodeId = transfer.value(QStringLiteral("target_node_id")).toString();
                runtime.sourcePath = transfer.value(QStringLiteral("source_path")).toString();
                runtime.targetPath = transfer.value(QStringLiteral("target_path")).toString();
                runtime.fileSize = transfer.value(QStringLiteral("file_size")).toVariant().toULongLong();
                runtime.chunkSize = transfer.value(QStringLiteral("chunk_size")).toInt(1024);
                runtime.totalChunks = runtime.fileSize == 0 ? 0 : static_cast<int>((runtime.fileSize + runtime.chunkSize - 1) / runtime.chunkSize);
                runtime.transferMode = transferMode;
                runtime.serverCacheToken = transfer.value(QStringLiteral("server_cache_token")).toString();
                m_mapTransfers.insert(transferId, runtime);
            }
            if (transferMode == QStringLiteral("SERVER_CACHE")) {
                // SERVER_CACHE 下载续传：检查是否有未完成的 .part 文件
                TransferRuntime &runtime = m_mapTransfers[transferId];
                const QString partPath = runtime.targetPath + QStringLiteral(".part");
                if (QFile::exists(partPath) && !runtime.resumeQuerySent) {
                    runtime.resumeQuerySent = true;
                    sendResumeQuery(transferId);
                } else {
                    sendServerCacheDownloadRequest(transferId);
                }
            } else if (m_bEnableReconnectResumeDemo) {
                sendFileChunksFrom(transferId, 0, 2);
            } else if (m_bEnableSparseResumeDemo) {
                sendFileChunksFrom(transferId, 0, 1);
                sendFileChunksFrom(transferId, 2, 1);
            } else if (m_bEnableResumeDemo) {
                sendFileChunksFrom(transferId, 0, 2);
            } else {
                sendFileChunks(transferId);
            }
        } else if (status == QStringLiteral("FAILED")) {
            FaLogger::warn(QStringLiteral("transfer failed transfer_id=%1 reason=%2")
                               .arg(transferId,
                                    transfer.value(QStringLiteral("failed_reason")).toString(
                                        envelope.body.value(QStringLiteral("message")).toString())));
        }
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunk)) {
        handleFileChunk(envelope);
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunkAck)) {
        handleFileChunkAck(envelope);
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileChunkRetryNotify)) {
        handleFileChunkRetryNotify(envelope);
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::FileTransferResumeQueryRsp)) {
        handleResumeQueryResponse(envelope);
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheUploadAck)) {
        handleServerCacheUploadAck(envelope);
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk)) {
        handleServerCacheDownloadChunk(envelope);
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::TransferCancelRsp)) {
        const QString transferId = envelope.body.value(QStringLiteral("transfer_id")).toString();
        const int result = envelope.body.value(QStringLiteral("result")).toInt();
        if (result == Protocol::ErrorCode::Success) {
            emit sigLogMessage(QStringLiteral("transfer cancelled transfer_id=%1").arg(transferId));
        } else {
            emit sigLogMessage(QStringLiteral("cancel transfer failed transfer_id=%1: %2")
                                   .arg(transferId, envelope.body.value(QStringLiteral("message")).toString()));
        }
        return;
    }
}

QString FaTcpClient::localLanIp() const
{
    const QList<QHostAddress> addresses = QNetworkInterface::allAddresses();
    for (const QHostAddress &address : addresses) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback()) {
            return address.toString();
        }
    }
    return QStringLiteral("127.0.0.1");
}

QJsonObject FaTcpClient::buildNodeJson() const
{
    QString hostName = QSysInfo::machineHostName();
    if (hostName.isEmpty()) {
        hostName = QStringLiteral("FileAutoClient");
    }

    QJsonArray capabilities;
    for (const QString &capability : m_listCapabilities) {
        const QString trimmed = capability.trimmed();
        if (!trimmed.isEmpty()) {
            capabilities.append(trimmed.toLower());
        }
    }
    QJsonArray browseRoots;
    for (const QString &rootPath : m_listAllowedBrowseRoots) {
        browseRoots.append(QDir::toNativeSeparators(rootPath));
    }

    QJsonObject node;
    node.insert(QStringLiteral("node_id"), m_strNodeId);
    node.insert(QStringLiteral("node_name"), hostName);
    node.insert(QStringLiteral("node_type"), QStringLiteral("edge"));
    node.insert(QStringLiteral("parent_node_id"), QStringLiteral("cloud"));
    node.insert(QStringLiteral("root_gateway_id"), m_strNodeId);
    node.insert(QStringLiteral("route_path"), QStringLiteral("cloud/%1").arg(m_strNodeId));
    node.insert(QStringLiteral("os_type"), QStringLiteral("windows"));
    node.insert(QStringLiteral("client_version"), QStringLiteral("0.1.0"));
    node.insert(QStringLiteral("lan_ip"), localLanIp());
    node.insert(QStringLiteral("wan_ip"), QString());
    node.insert(QStringLiteral("listen_port"), 29301);
    node.insert(QStringLiteral("capabilities"), capabilities);
    node.insert(QStringLiteral("browse_roots"), browseRoots);

    QJsonObject protocolFeatures;
    protocolFeatures.insert(QStringLiteral("ack_protocol_version"), Protocol::AckProtocol::CurrentVersion);
    protocolFeatures.insert(QString::fromLatin1(Protocol::ProtocolFeature::BinaryChunkAck), m_bReportBinaryAckSupport);
    protocolFeatures.insert(QString::fromLatin1(Protocol::ProtocolFeature::LegacyJsonChunkAck), true);
    protocolFeatures.insert(QStringLiteral("binary_frame_version"), 1);
    protocolFeatures.insert(QStringLiteral("legacy_json_ack_compat"), true);
    node.insert(QStringLiteral("protocol_features"), protocolFeatures);
    return node;
}

QJsonArray FaTcpClient::buildDemoChildren() const
{
    QJsonArray capabilities;
    capabilities.append(QStringLiteral("browse"));
    capabilities.append(QStringLiteral("download"));

    QJsonArray children;
    for (int i = 1; i <= 2; ++i) {
        const QString childId = QStringLiteral("%1-sub-%2").arg(m_strNodeId).arg(i);
        QJsonObject child;
        child.insert(QStringLiteral("node_id"), childId);
        child.insert(QStringLiteral("node_name"), QStringLiteral("Demo Sub Node %1").arg(i));
        child.insert(QStringLiteral("parent_node_id"), m_strNodeId);
        child.insert(QStringLiteral("root_gateway_id"), m_strNodeId);
        child.insert(QStringLiteral("route_path"), QStringLiteral("cloud/%1/%2").arg(m_strNodeId, childId));
        child.insert(QStringLiteral("node_type"), QStringLiteral("sub"));
        child.insert(QStringLiteral("status"), QStringLiteral("online"));
        child.insert(QStringLiteral("lan_ip"), QStringLiteral("10.0.0.%1").arg(20 + i));
        child.insert(QStringLiteral("listen_port"), 29310 + i);
        child.insert(QStringLiteral("capabilities"), capabilities);
        children.append(child);
    }
    return children;
}

void FaTcpClient::slotSendBrowseRootsRequest(const QString &targetNodeId)
{
    if (m_strSessionId.isEmpty()) {
        return;
    }
    const QString target = targetNodeId.isEmpty() ? m_strNodeId : targetNodeId;

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::BrowseRootsReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud") << target;
    envelope.body.insert(QStringLiteral("target_node_id"), target);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::slotSendBrowseListRequest(const QString &targetNodeId, const QString &path)
{
    if (m_strSessionId.isEmpty() || targetNodeId.trimmed().isEmpty() || path.trimmed().isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::BrowseListReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud") << targetNodeId;
    envelope.body.insert(QStringLiteral("target_node_id"), targetNodeId);
    envelope.body.insert(QStringLiteral("path"), QDir::toNativeSeparators(path));
    envelope.body.insert(QStringLiteral("show_hidden"), false);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::slotSendRepoRegisterRequest(const QString &repoName,
                                          const QString &sharePath,
                                          const QString &scopeType,
                                          const QString &scopeValue)
{
    if (m_strSessionId.isEmpty()) {
        return;
    }
    const QString effectivePath = sharePath.isEmpty() ? QDir::currentPath() : sharePath;
    const QString effectiveName = repoName.isEmpty()
        ? QStringLiteral("Demo Repo %1").arg(m_strNodeId)
        : repoName;
    const QString effectiveScopeType = scopeType.trimmed().isEmpty()
        ? QStringLiteral("ALL")
        : scopeType.trimmed().toUpper();
    const QString effectiveScopeValue = scopeValue.trimmed().isEmpty()
        ? QStringLiteral("all_online_nodes")
        : scopeValue.trimmed();

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::RepoRegisterReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("repo_name"), effectiveName);
    envelope.body.insert(QStringLiteral("owner_node_id"), m_strNodeId);
    envelope.body.insert(QStringLiteral("share_path"), QDir::toNativeSeparators(effectivePath));
    envelope.body.insert(QStringLiteral("is_public"), effectiveScopeType == QStringLiteral("ALL"));
    envelope.body.insert(QStringLiteral("description"), QStringLiteral("Client sigRegistered repository"));
    envelope.body.insert(QStringLiteral("scope_type"), effectiveScopeType);
    envelope.body.insert(QStringLiteral("scope_value"), effectiveScopeValue);
    envelope.body.insert(QStringLiteral("access_scope"), effectiveScopeValue);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
    addAllowedBrowseRoot(effectivePath);
}

void FaTcpClient::slotSendRepoListRequest(const QString &keyword)
{
    if (m_strSessionId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::RepoListReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("only_online"), true);
    envelope.body.insert(QStringLiteral("keyword"), keyword);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::slotSendRepoBrowseRequest(quint64 repoId, const QString &path)
{
    if (m_strSessionId.isEmpty() || repoId == 0) {
        return;
    }
    const QString browsePath = path.isEmpty() ? QStringLiteral("/") : path;

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::RepoBrowseReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("repo_id"), QString::number(repoId));
    envelope.body.insert(QStringLiteral("path"), browsePath);
    QJsonObject page;
    page.insert(QStringLiteral("page_no"), 1);
    page.insert(QStringLiteral("page_size"), 500);
    envelope.body.insert(QStringLiteral("page"), page);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::slotSendRepoDisableRequest(quint64 repoId)
{
    if (m_strSessionId.isEmpty() || repoId == 0) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::RepoDisableReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("repo_id"), QString::number(repoId));
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::slotSendTransferCreateRequest(bool allowDuplicate)
{
    if (m_strSessionId.isEmpty() || (!allowDuplicate && m_bTransferCreateSent)) {
        return;
    }
    m_bTransferCreateSent = true;
    const QString targetNodeId = m_strTransferTargetNodeId.isEmpty() ? m_strNodeId : m_strTransferTargetNodeId;
    const QString prefix = m_bEnableServerCacheUploadRetryDemo ? QStringLiteral("phase10-cache-upload-retry") :
        (m_bEnableServerCacheRetryDemo ? QStringLiteral("phase10-cache-retry") :
        (m_bEnableServerCacheDemo ? QStringLiteral("phase9-cache") :
        (m_bEnableSparseResumeDemo ? QStringLiteral("phase10-sparse-resume") :
         (m_bEnableResumeDemo ? QStringLiteral("phase10-resume") :
         (m_bEnableRetryFailDemo ? QStringLiteral("phase10-retry-fail") :
          (m_bEnableRetryDemo ? QStringLiteral("phase10-retry") : QStringLiteral("phase8-demo")))))));
    const QString sourcePath = QDir::toNativeSeparators(QDir::current().absoluteFilePath(QStringLiteral("%1.%2.txt").arg(prefix, m_strNodeId)));
    const QString targetPath = QDir::toNativeSeparators(QDir::current().absoluteFilePath(QStringLiteral("%1.%2.received.txt").arg(prefix, targetNodeId)));
    const quint64 fileSize = 4096;
    createDemoSourceFile(sourcePath, fileSize);
    QFile::remove(targetPath);

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::TransferCreateReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("source_node_id"), m_strNodeId);
    envelope.body.insert(QStringLiteral("target_node_id"), targetNodeId);
    envelope.body.insert(QStringLiteral("direction"), QStringLiteral("UPLOAD"));
    envelope.body.insert(QStringLiteral("transfer_mode"), m_bEnableServerCacheDemo ? QStringLiteral("SERVER_CACHE") : QStringLiteral("RELAY"));
    envelope.body.insert(QStringLiteral("file_name"), QFileInfo(sourcePath).fileName());
    envelope.body.insert(QStringLiteral("source_path"), sourcePath);
    envelope.body.insert(QStringLiteral("target_path"), targetPath);
    envelope.body.insert(QStringLiteral("file_size"), QString::number(fileSize));
    envelope.body.insert(QStringLiteral("chunk_size"), 1024);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::slotSendTransferCreateRequest(const QString &targetNodeId,
                                            const QString &sourcePath,
                                            const QString &targetPath,
                                            const QString &transferMode,
                                            int chunkSize,
                                            bool allowDuplicate)
{
    if (m_strSessionId.isEmpty() || (!allowDuplicate && m_bTransferCreateSent)) {
        return;
    }

    const QFileInfo sourceInfo(sourcePath);
    if (!sourceInfo.exists() || !sourceInfo.isFile() || !sourceInfo.isReadable()) {
        emit sigLogMessage(QStringLiteral("source file is not readable: %1").arg(sourcePath));
        return;
    }

    const QString effectiveTargetNodeId = targetNodeId.isEmpty() ? m_strNodeId : targetNodeId;
    const QString effectiveTargetPath = targetPath.isEmpty()
        ? QDir::toNativeSeparators(QDir::current().absoluteFilePath(sourceInfo.fileName()))
        : QDir::toNativeSeparators(targetPath);
    const QString effectiveMode = transferMode.compare(QStringLiteral("SERVER_CACHE"), Qt::CaseInsensitive) == 0
        ? QStringLiteral("SERVER_CACHE")
        : QStringLiteral("RELAY");
    const int effectiveChunkSize = qBound(1024, chunkSize, 16 * 1024 * 1024);

    m_bTransferCreateSent = true;

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::TransferCreateReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("source_node_id"), m_strNodeId);
    envelope.body.insert(QStringLiteral("target_node_id"), effectiveTargetNodeId);
    envelope.body.insert(QStringLiteral("direction"), QStringLiteral("UPLOAD"));
    envelope.body.insert(QStringLiteral("transfer_mode"), effectiveMode);
    envelope.body.insert(QStringLiteral("file_name"), sourceInfo.fileName());
    envelope.body.insert(QStringLiteral("source_path"), QDir::toNativeSeparators(sourceInfo.absoluteFilePath()));
    envelope.body.insert(QStringLiteral("target_path"), effectiveTargetPath);
    envelope.body.insert(QStringLiteral("file_size"), QString::number(static_cast<quint64>(sourceInfo.size())));
    envelope.body.insert(QStringLiteral("chunk_size"), effectiveChunkSize);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
    emit sigLogMessage(QStringLiteral("transfer create sent mode=%1 target=%2 file=%3")
                        .arg(effectiveMode, effectiveTargetNodeId, sourceInfo.fileName()));
}

bool FaTcpClient::isBrowseRequest(const QString &cmd) const
{
    return cmd == QString::fromLatin1(Protocol::Command::BrowseRootsReq) ||
           cmd == QString::fromLatin1(Protocol::Command::BrowseListReq) ||
           cmd == QString::fromLatin1(Protocol::Command::BrowseStatReq);
}

bool FaTcpClient::isBrowseResponse(const QString &cmd) const
{
    return cmd == QString::fromLatin1(Protocol::Command::BrowseRootsRsp) ||
           cmd == QString::fromLatin1(Protocol::Command::BrowseListRsp) ||
           cmd == QString::fromLatin1(Protocol::Command::BrowseStatRsp);
}

void FaTcpClient::addAllowedBrowseRoot(const QString &path)
{
    const QString normalized = normalizedExistingPath(path);
    if (normalized.isEmpty()) {
        return;
    }

    for (const QString &root : m_listAllowedBrowseRoots) {
        if (QString::compare(root, normalized, Qt::CaseInsensitive) == 0) {
            return;
        }
    }
    m_listAllowedBrowseRoots.append(normalized);
}

QString FaTcpClient::normalizedExistingPath(const QString &path) const
{
    if (path.trimmed().isEmpty()) {
        return QString();
    }

    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    const QString normalized = canonical.isEmpty() ? info.absoluteFilePath() : canonical;
    return QDir::cleanPath(normalized);
}

bool FaTcpClient::isPathAllowed(const QString &path) const
{
    const QString normalized = normalizedExistingPath(path);
    if (normalized.isEmpty()) {
        return false;
    }

    const QString candidate = QDir::fromNativeSeparators(normalized);
    for (const QString &rootPath : m_listAllowedBrowseRoots) {
        const QString root = QDir::fromNativeSeparators(rootPath);
        if (QString::compare(candidate, root, Qt::CaseInsensitive) == 0 ||
            candidate.startsWith(root.endsWith('/') ? root : root + '/', Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

bool FaTcpClient::isTargetPathAllowed(const QString &targetPath) const
{
    if (targetPath.trimmed().isEmpty()) {
        return false;
    }

    const QFileInfo targetInfo(targetPath);
    const QDir parentDir = targetInfo.absoluteDir();
    if (!parentDir.exists()) {
        return false;
    }
    return isPathAllowed(parentDir.absolutePath());
}

bool FaTcpClient::writeTransferChunkToTempFile(const QString &targetPath,
                                               quint64 offset,
                                               const QByteArray &payload,
                                               bool isLastChunk)
{
    if (!isTargetPathAllowed(targetPath)) {
        FaLogger::warn(QStringLiteral("target path is outside allowed roots: %1").arg(targetPath));
        return false;
    }

    const QString tempPath = targetPath + QStringLiteral(".part");
    if (offset == 0) {
        QFile::remove(tempPath);
    }

    QFile file(tempPath);
    if (!file.open(QIODevice::ReadWrite)) {
        FaLogger::warn(QStringLiteral("open transfer temp file failed: %1").arg(tempPath));
        return false;
    }
    if (!file.seek(static_cast<qint64>(offset))) {
        FaLogger::warn(QStringLiteral("seek transfer temp file failed: %1").arg(tempPath));
        return false;
    }
    if (file.write(payload) != payload.size()) {
        FaLogger::warn(QStringLiteral("write transfer temp file failed: %1").arg(tempPath));
        return false;
    }
    file.close();

    if (isLastChunk) {
        QFile::remove(targetPath);
        if (!QFile::rename(tempPath, targetPath)) {
            FaLogger::warn(QStringLiteral("rename transfer temp file failed: %1 -> %2").arg(tempPath, targetPath));
            return false;
        }
    }
    return true;
}

void FaTcpClient::handleBrowseRequest(const Protocol::MessageEnvelope &request)
{
    Protocol::MessageEnvelope response;
    if (request.header.cmd == QString::fromLatin1(Protocol::Command::BrowseRootsReq)) {
        response = makeBrowseResponse(request,
                                      QString::fromLatin1(Protocol::Command::BrowseRootsRsp),
                                      handleBrowseRootsBody(request));
    } else if (request.header.cmd == QString::fromLatin1(Protocol::Command::BrowseListReq)) {
        response = makeBrowseResponse(request,
                                      QString::fromLatin1(Protocol::Command::BrowseListRsp),
                                      handleBrowseListBody(request));
    } else {
        response = makeBrowseResponse(request,
                                      QString::fromLatin1(Protocol::Command::BrowseStatRsp),
                                      handleBrowseStatBody(request));
    }

    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(response));
}

void FaTcpClient::handleTransferAcceptRequest(const Protocol::MessageEnvelope &request)
{
    const QString targetPath = request.body.value(QStringLiteral("target_path")).toString();
    const bool accept = isTargetPathAllowed(targetPath);

    Protocol::MessageEnvelope response;
    response.header = request.header;
    response.header.msgType = QString::fromLatin1(Protocol::MessageType::Rsp);
    response.header.cmd = QString::fromLatin1(Protocol::Command::TransferAcceptRsp);
    response.header.sessionId = m_strSessionId;
    response.header.fromNodeId = m_strNodeId;
    response.header.toNodeId = QStringLiteral("cloud");
    response.header.timestamp = QDateTime::currentSecsSinceEpoch();
    response.header.needAck = false;
    response.body = Protocol::makeResultBody(accept ? Protocol::ErrorCode::Success : Protocol::ErrorCode::InvalidParam,
                                             accept ? QStringLiteral("accepted") : QStringLiteral("target path is not allowed"));
    response.body.insert(QStringLiteral("transfer_id"), request.body.value(QStringLiteral("transfer_id")).toString());
    response.body.insert(QStringLiteral("accept"), accept);
    response.body.insert(QStringLiteral("target_path"), targetPath);
    response.body.insert(QStringLiteral("overwrite_policy"), QStringLiteral("rename"));
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(response));
}

void FaTcpClient::handleFileChunk(const Protocol::MessageEnvelope &chunk)
{
    const QByteArray payload = QByteArray::fromBase64(chunk.body.value(QStringLiteral("payload_base64")).toString().toUtf8());
    handleBinaryFileChunk(chunk, payload);
}

void FaTcpClient::handleBinaryFileChunk(const Protocol::MessageEnvelope &chunk, const QByteArray &payload)
{
    const QString transferId = chunk.body.value(QStringLiteral("transfer_id")).toString();
    const QString targetPath = chunk.body.value(QStringLiteral("target_path")).toString();
    const quint64 offset = chunk.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkIndex = chunk.body.value(QStringLiteral("chunk_index")).toInt();
    const bool isLastChunk = chunk.body.value(QStringLiteral("is_last_chunk")).toBool(false);
    const QString expectedChecksum = chunk.body.value(QStringLiteral("chunk_checksum")).toString();
    const QString actualChecksum = QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());

    if (!expectedChecksum.isEmpty() &&
        expectedChecksum.compare(actualChecksum, Qt::CaseInsensitive) != 0) {
        FaLogger::warn(QStringLiteral("chunk checksum mismatch transfer_id=%1 chunk=%2").arg(transferId).arg(chunkIndex));
        sendFileChunkAck(chunk,
                         chunkIndex,
                         offset,
                         payload.size(),
                         isLastChunk,
                         false,
                         QStringLiteral("chunk checksum mismatch"));
        return;
    }

    if (!writeTransferChunkToTempFile(targetPath, offset, payload, isLastChunk)) {
        return;
    }

    const QString retryDemoAckKey = QStringLiteral("%1:%2").arg(transferId).arg(chunkIndex);
    if (m_bEnableRetryFailDemo && chunkIndex == 0) {
        FaLogger::warn(QStringLiteral("retry fail demo drop ack transfer_id=%1 chunk=%2")
                           .arg(transferId)
                           .arg(chunkIndex));
        return;
    }

    if (m_bEnableRetryDemo && chunkIndex == 0 && !m_setRetryDemoDroppedAcks.contains(retryDemoAckKey)) {
        m_setRetryDemoDroppedAcks.insert(retryDemoAckKey);
        FaLogger::warn(QStringLiteral("retry demo drop first ack transfer_id=%1 chunk=%2")
                           .arg(transferId)
                           .arg(chunkIndex));
        return;
    }

    sendFileChunkAck(chunk, chunkIndex, offset, payload.size(), isLastChunk, true);
}

void FaTcpClient::sendFileChunkAck(const Protocol::MessageEnvelope &chunk,
                                   int chunkIndex,
                                   quint64 offset,
                                   int receivedSize,
                                   bool isLastChunk,
                                   bool checksumOk,
                                   const QString &message)
{
    Protocol::MessageEnvelope ack;
    ack.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                        QString::fromLatin1(Protocol::Command::FileChunkAck),
                                        m_strNodeId,
                                        QStringLiteral("cloud"),
                                        false);
    ack.header.sessionId = m_strSessionId;
    ack.header.requestId = chunk.header.requestId;
    const QString ackMessage = message.isEmpty() ? QStringLiteral("ok") : message;
    ack.body = Protocol::makeChunkAckBody(checksumOk ? Protocol::ErrorCode::Success : Protocol::ErrorCode::ChunkMismatch,
                                          ackMessage,
                                          chunk.body.value(QStringLiteral("transfer_id")).toString(),
                                          chunkIndex,
                                          offset,
                                          receivedSize,
                                          isLastChunk,
                                          checksumOk);
    sendChunkAckEnvelope(ack);
}

bool FaTcpClient::decodeBinaryAckPayload(Protocol::MessageEnvelope *ack,
                                         const QByteArray &payload,
                                         const QString &context)
{
    if (!ack || payload.isEmpty()) {
        return true;
    }

    QJsonObject body;
    QString errorMessage;
    if (!Protocol::FaBinaryFrameCodec::decodeChunkAckPayloadV2(payload, &body, &errorMessage)) {
        FaLogger::warn(QStringLiteral("bad binary ACK payload cmd=%1: %2").arg(context, errorMessage));
        return false;
    }
    ack->body = body;
    return true;
}

void FaTcpClient::sendChunkAckEnvelope(const Protocol::MessageEnvelope &ack)
{
    if (m_bUseLegacyJsonAckForTest || !m_bEnableBinaryAck) {
        sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(ack));
        return;
    }

    Protocol::MessageEnvelope frameAck = ack;
    QByteArray payload;
    if (m_nAckProtocolVersion >= Protocol::AckProtocol::LegacyJsonRemoveInVersion) {
        payload = Protocol::FaBinaryFrameCodec::encodeChunkAckPayloadV2(ack.body);
        frameAck.body = QJsonObject();
    }
    sendBinaryFrame(Protocol::FaBinaryFrameCodec::FileChunkAck, frameAck, payload);
}

void FaTcpClient::handleFileChunkAck(const Protocol::MessageEnvelope &ack)
{
    const QString transferId = ack.body.value(QStringLiteral("transfer_id")).toString();
    if (!m_mapTransfers.contains(transferId)) {
        return;
    }

    TransferRuntime runtime = m_mapTransfers.value(transferId);
    runtime.ackedChunks += 1;
    m_mapTransfers.insert(transferId, runtime);
    FaLogger::info(QStringLiteral("file chunk ack transfer_id=%1 chunk=%2 acked=%3/%4")
                       .arg(transferId)
                       .arg(ack.body.value(QStringLiteral("chunk_index")).toInt())
                       .arg(runtime.ackedChunks)
                       .arg(runtime.totalChunks));

    if ((m_bEnableResumeDemo || m_bEnableSparseResumeDemo) &&
        !runtime.resumeQuerySent &&
        runtime.ackedChunks >= 2 &&
        runtime.ackedChunks < runtime.totalChunks) {
        runtime.resumeQuerySent = true;
        m_mapTransfers.insert(transferId, runtime);
        sendResumeQuery(transferId);
    }
    if (m_bEnableReconnectResumeDemo &&
        !runtime.resumeQuerySent &&
        runtime.ackedChunks >= 2 &&
        runtime.ackedChunks < runtime.totalChunks) {
        runtime.resumeQuerySent = true;
        m_mapTransfers.insert(transferId, runtime);
        m_setReconnectResumePendingTransfers.insert(transferId);
        FaLogger::warn(QStringLiteral("reconnect resume demo disconnect transfer_id=%1").arg(transferId));
        emit sigLogMessage(QStringLiteral("reconnect resume demo disconnect transfer_id=%1").arg(transferId));
        m_tcpSocket.abort();
    }
}

void FaTcpClient::handleFileChunkRetryNotify(const Protocol::MessageEnvelope &notify)
{
    if (notify.body.value(QStringLiteral("result")).toInt() != Protocol::ErrorCode::Success) {
        FaLogger::warn(QStringLiteral("chunk retry notify failed: %1").arg(notify.body.value(QStringLiteral("message")).toString()));
        return;
    }

    const QString transferId = notify.body.value(QStringLiteral("transfer_id")).toString();
    if (transferId.isEmpty()) {
        return;
    }

    const QString transferMode = notify.body.value(QStringLiteral("transfer_mode")).toString();
    const QString retryStage = notify.body.value(QStringLiteral("retry_stage")).toString();

    if (!m_mapTransfers.contains(transferId)) {
        TransferRuntime runtime;
        runtime.transferId = transferId;
        runtime.targetNodeId = notify.body.value(QStringLiteral("target_node_id")).toString();
        runtime.sourcePath = notify.body.value(QStringLiteral("source_path")).toString();
        runtime.targetPath = notify.body.value(QStringLiteral("target_path")).toString();
        runtime.fileSize = notify.body.value(QStringLiteral("file_size")).toVariant().toULongLong();
        runtime.chunkSize = notify.body.value(QStringLiteral("transfer_chunk_size")).toInt(1024);
        runtime.totalChunks = runtime.fileSize == 0 ? 0 : static_cast<int>((runtime.fileSize + runtime.chunkSize - 1) / runtime.chunkSize);
        runtime.transferMode = transferMode.isEmpty() ? QStringLiteral("RELAY") : transferMode;
        runtime.serverCacheToken = notify.body.value(QStringLiteral("cache_token")).toString();
        m_mapTransfers.insert(transferId, runtime);
    }

    const int chunkIndex = notify.body.value(QStringLiteral("chunk_index")).toInt();
    FaLogger::info(QStringLiteral("chunk retry notify transfer_id=%1 chunk=%2 retry=%3/%4")
                       .arg(transferId)
                       .arg(chunkIndex)
                       .arg(notify.body.value(QStringLiteral("retry_count")).toInt())
                       .arg(notify.body.value(QStringLiteral("max_retry_count")).toInt()));
    if (transferMode == QStringLiteral("SERVER_CACHE") ||
        retryStage == QStringLiteral("SERVER_CACHE_UPLOAD")) {
        sendServerCacheUploadChunksFrom(transferId, chunkIndex, 1);
        return;
    }
    sendFileChunksFrom(transferId, chunkIndex, 1);
}

void FaTcpClient::handleResumeQueryResponse(const Protocol::MessageEnvelope &response)
{
    if (response.body.value(QStringLiteral("result")).toInt() != Protocol::ErrorCode::Success) {
        FaLogger::warn(QStringLiteral("resume query failed: %1").arg(response.body.value(QStringLiteral("message")).toString()));
        return;
    }

    const QString transferId = response.body.value(QStringLiteral("transfer_id")).toString();
    const int resumeFromChunk = response.body.value(QStringLiteral("resume_from_chunk")).toInt();
    const QString resumeFromOffset = response.body.value(QStringLiteral("resume_from_offset")).toString();
    const QJsonArray missingChunks = response.body.value(QStringLiteral("missing_chunk_indexes")).toArray();
    QList<int> missingChunkIndexes;
    for (const QJsonValue &value : missingChunks) {
        missingChunkIndexes.append(value.toInt());
    }

    FaLogger::info(QStringLiteral("resume point transfer_id=%1 chunk=%2 offset=%3 missing=%4")
                       .arg(transferId)
                       .arg(resumeFromChunk)
                       .arg(resumeFromOffset)
                       .arg(missingChunkIndexes.size()));

    // SERVER_CACHE 模式：续传查询后直接发起下载请求
    if (m_mapTransfers.contains(transferId) &&
        m_mapTransfers[transferId].transferMode == QStringLiteral("SERVER_CACHE")) {
        sendServerCacheDownloadRequest(transferId);
        return;
    }

    if (!missingChunkIndexes.isEmpty()) {
        sendFileChunkIndexes(transferId, missingChunkIndexes);
        return;
    }

    sendFileChunksFrom(transferId, resumeFromChunk);
}

void FaTcpClient::handleServerCacheUploadAck(const Protocol::MessageEnvelope &ack)
{
    if (ack.body.value(QStringLiteral("result")).toInt(Protocol::ErrorCode::Success) != Protocol::ErrorCode::Success) {
        FaLogger::warn(QStringLiteral("server cache upload failed: %1")
                           .arg(ack.body.value(QStringLiteral("message")).toString()));
        return;
    }

    const QString transferId = ack.body.value(QStringLiteral("transfer_id")).toString();
    if (!m_mapTransfers.contains(transferId)) {
        return;
    }

    const int chunkIndex = ack.body.value(QStringLiteral("chunk_index")).toInt();
    const bool isLastChunk = ack.body.value(QStringLiteral("is_last_chunk")).toBool(false);
    const QString uploadRetryDemoAckKey = QStringLiteral("cache-upload:%1:%2").arg(transferId).arg(chunkIndex);
    if (m_bEnableServerCacheUploadRetryDemo && isLastChunk &&
        !m_setRetryDemoDroppedAcks.contains(uploadRetryDemoAckKey)) {
        m_setRetryDemoDroppedAcks.insert(uploadRetryDemoAckKey);
        FaLogger::warn(QStringLiteral("server cache upload retry demo ignore first final upload ack transfer_id=%1 chunk=%2")
                           .arg(transferId)
                           .arg(chunkIndex));
        return;
    }

    TransferRuntime runtime = m_mapTransfers.value(transferId);
    runtime.uploadedChunks += 1;
    if (runtime.serverCacheToken.isEmpty()) {
        runtime.serverCacheToken = ack.body.value(QStringLiteral("cache_token")).toString();
    }
    m_mapTransfers.insert(transferId, runtime);

    FaLogger::info(QStringLiteral("server cache upload ack transfer_id=%1 chunk=%2 uploaded=%3/%4 status=%5")
                       .arg(transferId)
                       .arg(chunkIndex)
                       .arg(runtime.uploadedChunks)
                       .arg(runtime.totalChunks)
                       .arg(ack.body.value(QStringLiteral("cache_status")).toString()));

    if (isLastChunk && (runtime.targetNodeId.isEmpty() || runtime.targetNodeId == m_strNodeId)) {
        sendServerCacheDownloadRequest(transferId);
    }
}

void FaTcpClient::handleServerCacheDownloadChunk(const Protocol::MessageEnvelope &chunk)
{
    const QByteArray payload = QByteArray::fromBase64(chunk.body.value(QStringLiteral("payload_base64")).toString().toUtf8());
    handleBinaryServerCacheDownloadChunk(chunk, payload);
}

void FaTcpClient::handleBinaryServerCacheDownloadChunk(const Protocol::MessageEnvelope &chunk, const QByteArray &payload)
{
    if (chunk.body.value(QStringLiteral("result")).toInt(Protocol::ErrorCode::Success) != Protocol::ErrorCode::Success) {
        FaLogger::warn(QStringLiteral("server cache download failed: %1").arg(chunk.body.value(QStringLiteral("message")).toString()));
        return;
    }

    const QString transferId = chunk.body.value(QStringLiteral("transfer_id")).toString();
    const QString targetPath = chunk.body.value(QStringLiteral("target_path")).toString();
    const quint64 offset = chunk.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkIndex = chunk.body.value(QStringLiteral("chunk_index")).toInt();
    const bool isLastChunk = chunk.body.value(QStringLiteral("is_last_chunk")).toBool(false);
    const QString expectedChecksum = chunk.body.value(QStringLiteral("chunk_checksum")).toString();
    const QString actualChecksum = QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());

    if (!expectedChecksum.isEmpty() &&
        expectedChecksum.compare(actualChecksum, Qt::CaseInsensitive) != 0) {
        FaLogger::warn(QStringLiteral("server cache download checksum mismatch transfer_id=%1 chunk=%2").arg(transferId).arg(chunkIndex));
        sendServerCacheDownloadAck(chunk,
                                   chunkIndex,
                                   offset,
                                   payload.size(),
                                   isLastChunk,
                                   false,
                                   QStringLiteral("server cache download checksum mismatch"));
        return;
    }

    if (!writeTransferChunkToTempFile(targetPath, offset, payload, isLastChunk)) {
        return;
    }

    const QString cacheRetryDemoAckKey = QStringLiteral("cache-download:%1:%2").arg(transferId).arg(chunkIndex);
    if (m_bEnableServerCacheRetryDemo && chunkIndex == 0 && !m_setRetryDemoDroppedAcks.contains(cacheRetryDemoAckKey)) {
        m_setRetryDemoDroppedAcks.insert(cacheRetryDemoAckKey);
        FaLogger::warn(QStringLiteral("server cache retry demo drop first download ack transfer_id=%1 chunk=%2")
                           .arg(transferId)
                           .arg(chunkIndex));
        return;
    }

    sendServerCacheDownloadAck(chunk, chunkIndex, offset, payload.size(), isLastChunk, true);

    FaLogger::info(QStringLiteral("server cache download chunk transfer_id=%1 chunk=%2 size=%3 last=%4")
                       .arg(transferId)
                       .arg(chunkIndex)
                       .arg(payload.size())
                       .arg(isLastChunk));
}

void FaTcpClient::sendServerCacheDownloadAck(const Protocol::MessageEnvelope &chunk,
                                             int chunkIndex,
                                             quint64 offset,
                                             int receivedSize,
                                             bool isLastChunk,
                                             bool checksumOk,
                                             const QString &message)
{
    Protocol::MessageEnvelope ack;
    ack.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                        QString::fromLatin1(Protocol::Command::ServerCacheDownloadAck),
                                        m_strNodeId,
                                        QStringLiteral("cloud"),
                                        false);
    ack.header.sessionId = m_strSessionId;
    ack.header.requestId = chunk.header.requestId;
    const QString ackMessage = message.isEmpty() ? QStringLiteral("ok") : message;
    ack.body = Protocol::makeChunkAckBody(checksumOk ? Protocol::ErrorCode::Success : Protocol::ErrorCode::ChunkMismatch,
                                          ackMessage,
                                          chunk.body.value(QStringLiteral("transfer_id")).toString(),
                                          chunkIndex,
                                          offset,
                                          receivedSize,
                                          isLastChunk,
                                          checksumOk);
    ack.body.insert(QStringLiteral("cache_token"), chunk.body.value(QStringLiteral("cache_token")).toString());
    sendChunkAckEnvelope(ack);
}

bool FaTcpClient::createDemoSourceFile(const QString &path, quint64 size)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        FaLogger::warn(QStringLiteral("create demo source failed: %1").arg(path));
        return false;
    }

    QByteArray block;
    block.reserve(256);
    for (int i = 0; i < 256; ++i) {
        block.append(static_cast<char>('A' + (i % 26)));
    }

    quint64 written = 0;
    while (written < size) {
        const int toWrite = static_cast<int>(qMin<quint64>(static_cast<quint64>(block.size()), size - written));
        file.write(block.constData(), toWrite);
        written += static_cast<quint64>(toWrite);
    }
    return true;
}

void FaTcpClient::sendFileChunks(const QString &transferId)
{
    sendFileChunksFrom(transferId, 0);
}

void FaTcpClient::sendFileChunksFrom(const QString &transferId, int startChunk, int maxChunks)
{
    if (!m_mapTransfers.contains(transferId)) {
        return;
    }

    TransferRuntime runtime = m_mapTransfers.value(transferId);
    QFile file(runtime.sourcePath);
    if (!file.open(QIODevice::ReadOnly)) {
        FaLogger::warn(QStringLiteral("open source file failed: %1").arg(runtime.sourcePath));
        return;
    }
    if (runtime.fileSize == 0) {
        runtime.fileSize = static_cast<quint64>(file.size());
        runtime.totalChunks = runtime.fileSize == 0 ? 0 : static_cast<int>((runtime.fileSize + runtime.chunkSize - 1) / runtime.chunkSize);
        m_mapTransfers.insert(transferId, runtime);
    }

    int chunkIndex = 0;
    quint64 offset = 0;
    if (startChunk > 0) {
        chunkIndex = startChunk;
        offset = static_cast<quint64>(startChunk) * static_cast<quint64>(runtime.chunkSize);
        file.seek(static_cast<qint64>(offset));
    }
    int sentChunks = 0;
    while (!file.atEnd()) {
        if (maxChunks >= 0 && sentChunks >= maxChunks) {
            break;
        }
        const QByteArray payload = file.read(runtime.chunkSize);
        const bool isLastChunk = file.atEnd();
        QByteArray checksum = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();
        if (m_bEnableChecksumFailureInjection && chunkIndex == 0) {
            checksum = QByteArrayLiteral("bad-checksum-for-demo");
        }

        Protocol::MessageEnvelope chunk;
        chunk.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                              QString::fromLatin1(Protocol::Command::FileChunk),
                                              m_strNodeId,
                                              QStringLiteral("cloud"),
                                              false);
        chunk.header.sessionId = m_strSessionId;
        chunk.body.insert(QStringLiteral("transfer_id"), transferId);
        chunk.body.insert(QStringLiteral("from_node_id"), m_strNodeId);
        chunk.body.insert(QStringLiteral("to_node_id"), m_strNodeId);
        chunk.body.insert(QStringLiteral("target_path"), runtime.targetPath);
        chunk.body.insert(QStringLiteral("chunk_index"), chunkIndex);
        chunk.body.insert(QStringLiteral("chunk_offset"), QString::number(offset));
        chunk.body.insert(QStringLiteral("chunk_size"), payload.size());
        chunk.body.insert(QStringLiteral("file_size"), QString::number(runtime.fileSize));
        chunk.body.insert(QStringLiteral("is_last_chunk"), isLastChunk);
        chunk.body.insert(QStringLiteral("chunk_checksum"), QString::fromLatin1(checksum));
        sendBinaryFrame(Protocol::FaBinaryFrameCodec::FileChunk, chunk, payload);

        offset += static_cast<quint64>(payload.size());
        ++chunkIndex;
        ++sentChunks;
    }
    FaLogger::info(QStringLiteral("file chunks sent transfer_id=%1 start_chunk=%2 sent=%3")
                       .arg(transferId)
                       .arg(startChunk)
                       .arg(sentChunks));
}

void FaTcpClient::sendFileChunkIndexes(const QString &transferId, const QList<int> &chunkIndexes)
{
    int sentChunks = 0;
    for (int chunkIndex : chunkIndexes) {
        if (chunkIndex < 0) {
            continue;
        }
        sendFileChunksFrom(transferId, chunkIndex, 1);
        ++sentChunks;
    }
    FaLogger::info(QStringLiteral("sparse resume chunks requested transfer_id=%1 chunks=%2")
                       .arg(transferId)
                       .arg(sentChunks));
}

void FaTcpClient::sendResumeQuery(const QString &transferId)
{
    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::FileTransferResumeQueryReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("transfer_id"), transferId);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::sendServerCacheUploadChunks(const QString &transferId)
{
    sendServerCacheUploadChunksFrom(transferId, 0);
}

void FaTcpClient::sendServerCacheUploadChunksFrom(const QString &transferId, int startChunk, int maxChunks)
{
    if (!m_mapTransfers.contains(transferId)) {
        return;
    }

    TransferRuntime runtime = m_mapTransfers.value(transferId);
    QFile file(runtime.sourcePath);
    if (!file.open(QIODevice::ReadOnly)) {
        FaLogger::warn(QStringLiteral("open server cache source failed: %1").arg(runtime.sourcePath));
        return;
    }

    int chunkIndex = 0;
    quint64 offset = 0;
    if (startChunk > 0) {
        chunkIndex = startChunk;
        offset = static_cast<quint64>(startChunk) * static_cast<quint64>(runtime.chunkSize);
        file.seek(static_cast<qint64>(offset));
    }
    int sentChunks = 0;
    while (!file.atEnd()) {
        if (maxChunks >= 0 && sentChunks >= maxChunks) {
            break;
        }
        const QByteArray payload = file.read(runtime.chunkSize);
        const bool isLastChunk = file.atEnd();
        QByteArray checksum = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();
        if (m_bEnableChecksumFailureInjection && chunkIndex == 0) {
            checksum = QByteArrayLiteral("bad-checksum-for-demo");
        }

        Protocol::MessageEnvelope chunk;
        chunk.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                              QString::fromLatin1(Protocol::Command::ServerCacheUploadChunk),
                                              m_strNodeId,
                                              QStringLiteral("cloud"),
                                              false);
        chunk.header.sessionId = m_strSessionId;
        chunk.body.insert(QStringLiteral("transfer_id"), transferId);
        chunk.body.insert(QStringLiteral("cache_token"), runtime.serverCacheToken);
        chunk.body.insert(QStringLiteral("chunk_index"), chunkIndex);
        chunk.body.insert(QStringLiteral("chunk_offset"), QString::number(offset));
        chunk.body.insert(QStringLiteral("chunk_size"), payload.size());
        chunk.body.insert(QStringLiteral("file_size"), QString::number(runtime.fileSize));
        chunk.body.insert(QStringLiteral("is_last_chunk"), isLastChunk);
        chunk.body.insert(QStringLiteral("chunk_checksum"), QString::fromLatin1(checksum));
        sendBinaryFrame(Protocol::FaBinaryFrameCodec::ServerCacheUploadChunk, chunk, payload);

        offset += static_cast<quint64>(payload.size());
        ++chunkIndex;
        ++sentChunks;
    }
    FaLogger::info(QStringLiteral("server cache upload chunks sent transfer_id=%1 start_chunk=%2 sent=%3")
                       .arg(transferId)
                       .arg(startChunk)
                       .arg(sentChunks));
}

void FaTcpClient::sendServerCacheDownloadRequest(const QString &transferId)
{
    if (!m_mapTransfers.contains(transferId)) {
        return;
    }

    const TransferRuntime runtime = m_mapTransfers.value(transferId);
    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::ServerCacheDownloadReq),
                                             m_strNodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_strSessionId;
    envelope.header.routePath = QStringList() << m_strNodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("transfer_id"), transferId);
    envelope.body.insert(QStringLiteral("cache_token"), runtime.serverCacheToken);
    envelope.body.insert(QStringLiteral("target_path"), runtime.targetPath);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

Protocol::MessageEnvelope FaTcpClient::makeBrowseResponse(const Protocol::MessageEnvelope &request,
                                                          const QString &responseCmd,
                                                          const QJsonObject &body) const
{
    Protocol::MessageEnvelope response;
    response.header = request.header;
    response.header.msgType = QString::fromLatin1(Protocol::MessageType::Rsp);
    response.header.cmd = responseCmd;
    response.header.sessionId = m_strSessionId;
    response.header.fromNodeId = m_strNodeId;
    response.header.toNodeId = QStringLiteral("cloud");
    response.header.timestamp = QDateTime::currentSecsSinceEpoch();
    response.header.needAck = false;
    response.body = body;
    return response;
}

QJsonObject FaTcpClient::fileInfoToEntry(const QFileInfo &fileInfo) const
{
    QJsonObject entry;
    const QString name = fileInfo.fileName().isEmpty() ? fileInfo.absoluteFilePath() : fileInfo.fileName();
    const QString path = QDir::toNativeSeparators(fileInfo.absoluteFilePath());
    const QString type = fileInfo.isDir() ? QStringLiteral("dir") : QStringLiteral("file");
    entry.insert(QStringLiteral("entry_name"), name);
    entry.insert(QStringLiteral("entry_path"), path);
    entry.insert(QStringLiteral("entry_type"), type);
    entry.insert(QStringLiteral("name"), name);
    entry.insert(QStringLiteral("path"), path);
    entry.insert(QStringLiteral("type"), type);
    entry.insert(QStringLiteral("size"), QString::number(fileInfo.isDir() ? 0 : fileInfo.size()));
    entry.insert(QStringLiteral("modify_time"), fileInfo.lastModified().toString(Qt::ISODate));
    entry.insert(QStringLiteral("can_read"), fileInfo.isReadable());
    entry.insert(QStringLiteral("can_write"), fileInfo.isWritable());
    entry.insert(QStringLiteral("hidden"), fileInfo.isHidden());
    return entry;
}

QJsonObject FaTcpClient::handleBrowseRootsBody(const Protocol::MessageEnvelope &request) const
{
    QJsonArray entries;
    for (const QString &rootPath : m_listAllowedBrowseRoots) {
        const QFileInfo root(rootPath);
        QJsonObject entry;
        const QString path = QDir::toNativeSeparators(root.absoluteFilePath());
        entry.insert(QStringLiteral("entry_name"), root.fileName().isEmpty() ? path : root.fileName());
        entry.insert(QStringLiteral("entry_path"), path);
        entry.insert(QStringLiteral("entry_type"), QStringLiteral("root"));
        entry.insert(QStringLiteral("name"), root.fileName().isEmpty() ? path : root.fileName());
        entry.insert(QStringLiteral("path"), path);
        entry.insert(QStringLiteral("type"), QStringLiteral("root"));
        entry.insert(QStringLiteral("size"), 0);
        entry.insert(QStringLiteral("modify_time"), QString());
        entry.insert(QStringLiteral("can_read"), root.isReadable());
        entry.insert(QStringLiteral("can_write"), root.isWritable());
        entry.insert(QStringLiteral("hidden"), root.isHidden());
        entries.append(entry);
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("target_node_id"), request.body.value(QStringLiteral("target_node_id")).toString());
    body.insert(QStringLiteral("entries"), entries);
    return body;
}

QJsonObject FaTcpClient::handleBrowseListBody(const Protocol::MessageEnvelope &request) const
{
    const QString path = request.body.value(QStringLiteral("path")).toString();
    if (!isPathAllowed(path)) {
        return Protocol::makeResultBody(Protocol::ErrorCode::InvalidParam, QStringLiteral("path is not allowed"));
    }

    QDir dir(path);
    if (!dir.exists()) {
        return Protocol::makeResultBody(1202, QStringLiteral("path not found"));
    }

    const bool showHidden = request.body.value(QStringLiteral("show_hidden")).toBool(false);
    QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot;
    if (showHidden) {
        filters |= QDir::Hidden;
    }

    QJsonArray entries;
    const QFileInfoList fileInfos = dir.entryInfoList(filters, QDir::DirsFirst | QDir::Name);
    for (const QFileInfo &fileInfo : fileInfos) {
        entries.append(fileInfoToEntry(fileInfo));
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("target_node_id"), request.body.value(QStringLiteral("target_node_id")).toString());
    body.insert(QStringLiteral("path"), QDir::toNativeSeparators(dir.absolutePath()));
    body.insert(QStringLiteral("entries"), entries);
    return body;
}

QJsonObject FaTcpClient::handleBrowseStatBody(const Protocol::MessageEnvelope &request) const
{
    const QString path = request.body.value(QStringLiteral("path")).toString();
    if (!isPathAllowed(path)) {
        return Protocol::makeResultBody(Protocol::ErrorCode::InvalidParam, QStringLiteral("path is not allowed"));
    }

    QFileInfo fileInfo(path);
    if (!fileInfo.exists()) {
        return Protocol::makeResultBody(1202, QStringLiteral("path not found"));
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("target_node_id"), request.body.value(QStringLiteral("target_node_id")).toString());
    body.insert(QStringLiteral("entry"), fileInfoToEntry(fileInfo));
    return body;
}

} // 命名空间 Client
} // 命名空间 FileAuto
