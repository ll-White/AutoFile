#include "FaTcpClient.h"

#include "log/FaLogger.h"
#include "protocol/FaJsonUtil.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonArray>
#include <QtCore/QSysInfo>
#include <QtCore/QVariant>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkInterface>

namespace FileAuto {
namespace Client {

FaTcpClient::FaTcpClient(QObject *parent)
    : QObject(parent)
{
    QString hostName = QSysInfo::machineHostName().toLower();
    if (hostName.isEmpty()) {
        hostName = QStringLiteral("local");
    }
    hostName.replace(' ', '-');
    m_nodeId = QStringLiteral("edge-%1").arg(hostName);

    m_reconnectTimer.setInterval(3000);
    m_heartbeatTimer.setInterval(m_heartbeatIntervalSec * 1000);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &FaTcpClient::connectToServer);
    connect(&m_heartbeatTimer, &QTimer::timeout, this, &FaTcpClient::sendHeartbeat);
    connect(&m_socket, &QTcpSocket::connected, this, &FaTcpClient::onConnected);
    connect(&m_socket, &QTcpSocket::disconnected, this, &FaTcpClient::onDisconnected);
    connect(&m_socket, QOverload<QAbstractSocket::SocketError>::of(&QTcpSocket::error),
            this, &FaTcpClient::onError);
    connect(&m_socket, &QTcpSocket::readyRead, this, &FaTcpClient::onReadyRead);
}

void FaTcpClient::start(const QString &host,
                        quint16 port,
                        bool reportDemoChildren,
                        const QString &nodeIdOverride,
                        const QString &transferTargetNodeId,
                        bool enableDemoTransfer,
                        bool enableServerCacheDemo,
                        bool enableResumeDemo)
{
    m_host = host;
    m_port = port;
    m_reportDemoChildren = reportDemoChildren;
    if (!nodeIdOverride.isEmpty()) {
        m_nodeId = nodeIdOverride;
    }
    m_transferTargetNodeId = transferTargetNodeId;
    m_enableDemoTransfer = enableDemoTransfer;
    m_enableServerCacheDemo = enableServerCacheDemo;
    m_enableResumeDemo = enableResumeDemo;
    connectToServer();
    m_reconnectTimer.start();
}

void FaTcpClient::sendJsonLine(const QByteArray &jsonLine)
{
    if (m_socket.state() != QAbstractSocket::ConnectedState) {
        return;
    }

    QByteArray line = jsonLine;
    if (!line.endsWith('\n')) {
        line.append('\n');
    }
    m_socket.write(line);
}

void FaTcpClient::connectToServer()
{
    if (m_socket.state() == QAbstractSocket::ConnectedState ||
        m_socket.state() == QAbstractSocket::ConnectingState) {
        return;
    }

    FaLogger::info(QStringLiteral("connect to server %1:%2").arg(m_host).arg(m_port));
    m_socket.connectToHost(m_host, m_port);
}

void FaTcpClient::onConnected()
{
    FaLogger::info(QStringLiteral("connected to server"));
    sendRegister();
}

void FaTcpClient::onDisconnected()
{
    FaLogger::warn(QStringLiteral("server disconnected"));
    m_heartbeatTimer.stop();
    m_sessionId.clear();
}

void FaTcpClient::onError(QAbstractSocket::SocketError)
{
    FaLogger::warn(QStringLiteral("tcp client error: %1").arg(m_socket.errorString()));
}

void FaTcpClient::onReadyRead()
{
    m_buffer.append(m_socket.readAll());
    int newlineIndex = -1;
    while ((newlineIndex = m_buffer.indexOf('\n')) >= 0) {
        const QByteArray line = m_buffer.left(newlineIndex).trimmed();
        m_buffer.remove(0, newlineIndex + 1);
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

void FaTcpClient::sendHeartbeat()
{
    if (m_sessionId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::NodeHeartbeatReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");

    QJsonObject load;
    load.insert(QStringLiteral("cpu"), 0);
    load.insert(QStringLiteral("memory"), 0);
    load.insert(QStringLiteral("disk_free_mb"), 0);
    load.insert(QStringLiteral("uploading_tasks"), 0);
    load.insert(QStringLiteral("downloading_tasks"), 0);

    envelope.body.insert(QStringLiteral("node_id"), m_nodeId);
    envelope.body.insert(QStringLiteral("session_id"), m_sessionId);
    envelope.body.insert(QStringLiteral("load"), load);
    envelope.body.insert(QStringLiteral("children"), m_reportDemoChildren ? buildDemoChildren() : QJsonArray());

    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::sendOnlineNodeListRequest()
{
    if (m_sessionId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::OnlineNodeListReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");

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

void FaTcpClient::sendNodeTreeRequest()
{
    if (m_sessionId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::NodeTreeReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");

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
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");

    QJsonObject auth;
    auth.insert(QStringLiteral("auth_type"), QStringLiteral("token"));
    auth.insert(QStringLiteral("token"), QStringLiteral("pre_shared_token"));

    envelope.body.insert(QStringLiteral("auth"), auth);
    envelope.body.insert(QStringLiteral("node"), buildNodeJson());
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::handleEnvelope(const Protocol::MessageEnvelope &envelope)
{
    FaLogger::info(QStringLiteral("recv cmd=%1 request_id=%2")
                       .arg(envelope.header.cmd, envelope.header.requestId));

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeRegisterRsp)) {
        if (envelope.body.value(QStringLiteral("result")).toInt() != Protocol::ErrorCode::Success) {
            FaLogger::error(QStringLiteral("register failed: %1").arg(envelope.body.value(QStringLiteral("message")).toString()));
            return;
        }

        const QJsonObject session = envelope.body.value(QStringLiteral("session")).toObject();
        m_sessionId = session.value(QStringLiteral("session_id")).toString();
        m_heartbeatIntervalSec = session.value(QStringLiteral("heartbeat_interval_sec")).toInt(3);
        m_heartbeatTimer.setInterval(m_heartbeatIntervalSec * 1000);
        m_heartbeatTimer.start();

        FaLogger::info(QStringLiteral("register success, session_id=%1").arg(m_sessionId));
        sendHeartbeat();
        sendOnlineNodeListRequest();
        sendNodeTreeRequest();
        sendBrowseRootsRequest();
        sendRepoRegisterRequest();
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
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::NodeTreeRsp)) {
        FaLogger::info(QStringLiteral("node tree total=%1")
                           .arg(envelope.body.value(QStringLiteral("total")).toInt()));
        return;
    }

    if (isBrowseResponse(envelope.header.cmd)) {
        FaLogger::info(QStringLiteral("browse response cmd=%1 result=%2 entries=%3")
                           .arg(envelope.header.cmd)
                           .arg(envelope.body.value(QStringLiteral("result")).toInt())
                           .arg(envelope.body.value(QStringLiteral("entries")).toArray().size()));
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoRegisterRsp)) {
        if (envelope.body.value(QStringLiteral("result")).toInt() == Protocol::ErrorCode::Success) {
            m_lastRepoId = envelope.body.value(QStringLiteral("repo_id")).toVariant().toULongLong();
            FaLogger::info(QStringLiteral("repo registered repo_id=%1").arg(m_lastRepoId));
            sendRepoListRequest();
        } else {
            FaLogger::warn(QStringLiteral("repo register failed: %1").arg(envelope.body.value(QStringLiteral("message")).toString()));
        }
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoListRsp)) {
        const QJsonArray repos = envelope.body.value(QStringLiteral("repos")).toArray();
        FaLogger::info(QStringLiteral("repo list total=%1").arg(repos.size()));
        if (!repos.isEmpty()) {
            const quint64 repoId = repos.at(0).toObject().value(QStringLiteral("repo_id")).toVariant().toULongLong();
            if (repoId > 0) {
                sendRepoBrowseRequest(repoId);
            }
        }
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoBrowseRsp)) {
        FaLogger::info(QStringLiteral("repo browse result=%1 entries=%2")
                           .arg(envelope.body.value(QStringLiteral("result")).toInt())
                           .arg(envelope.body.value(QStringLiteral("entries")).toArray().size()));
        if (envelope.body.value(QStringLiteral("result")).toInt() == Protocol::ErrorCode::Success) {
            const quint64 repoId = envelope.body.value(QStringLiteral("repo_id")).toVariant().toULongLong();
            sendRepoDisableRequest(repoId);
        }
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::RepoDisableRsp)) {
        FaLogger::info(QStringLiteral("repo disable result=%1 message=%2")
                           .arg(envelope.body.value(QStringLiteral("result")).toInt())
                           .arg(envelope.body.value(QStringLiteral("message")).toString()));
        if (m_enableDemoTransfer) {
            sendTransferCreateRequest();
        }
        return;
    }

    if (envelope.header.cmd == QString::fromLatin1(Protocol::Command::TransferCreateRsp)) {
        const QJsonObject transfer = envelope.body.value(QStringLiteral("transfer")).toObject();
        if (envelope.body.value(QStringLiteral("result")).toInt() == Protocol::ErrorCode::Success) {
            TransferRuntime runtime;
            runtime.transferId = transfer.value(QStringLiteral("transfer_id")).toString();
            runtime.sourcePath = transfer.value(QStringLiteral("source_path")).toString();
            runtime.targetPath = transfer.value(QStringLiteral("target_path")).toString();
            runtime.fileSize = transfer.value(QStringLiteral("file_size")).toVariant().toULongLong();
            runtime.chunkSize = transfer.value(QStringLiteral("chunk_size")).toInt(1024);
            runtime.totalChunks = runtime.fileSize == 0 ? 0 : static_cast<int>((runtime.fileSize + runtime.chunkSize - 1) / runtime.chunkSize);
            runtime.transferMode = transfer.value(QStringLiteral("transfer_mode")).toString();
            runtime.serverCacheToken = transfer.value(QStringLiteral("server_cache_token")).toString();
            m_transfers.insert(runtime.transferId, runtime);
            if (runtime.transferMode == QStringLiteral("SERVER_CACHE") && transfer.value(QStringLiteral("task_status")).toString() == QStringLiteral("READY")) {
                sendServerCacheUploadChunks(runtime.transferId);
            }
        }
        FaLogger::info(QStringLiteral("transfer create result=%1 transfer_id=%2 status=%3")
                           .arg(envelope.body.value(QStringLiteral("result")).toInt())
                           .arg(transfer.value(QStringLiteral("transfer_id")).toString(),
                                transfer.value(QStringLiteral("task_status")).toString()));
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
        if (status == QStringLiteral("READY")) {
            if (m_enableResumeDemo) {
                sendFileChunksFrom(transferId, 0, 2);
            } else {
                sendFileChunks(transferId);
            }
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
    capabilities.append(QStringLiteral("browse"));
    capabilities.append(QStringLiteral("upload"));
    capabilities.append(QStringLiteral("download"));
    capabilities.append(QStringLiteral("relay"));
    capabilities.append(QStringLiteral("repo"));

    QJsonObject node;
    node.insert(QStringLiteral("node_id"), m_nodeId);
    node.insert(QStringLiteral("node_name"), hostName);
    node.insert(QStringLiteral("node_type"), QStringLiteral("edge"));
    node.insert(QStringLiteral("parent_node_id"), QStringLiteral("cloud"));
    node.insert(QStringLiteral("root_gateway_id"), m_nodeId);
    node.insert(QStringLiteral("route_path"), QStringLiteral("cloud/%1").arg(m_nodeId));
    node.insert(QStringLiteral("os_type"), QStringLiteral("windows"));
    node.insert(QStringLiteral("client_version"), QStringLiteral("0.1.0"));
    node.insert(QStringLiteral("lan_ip"), localLanIp());
    node.insert(QStringLiteral("wan_ip"), QString());
    node.insert(QStringLiteral("listen_port"), 29301);
    node.insert(QStringLiteral("capabilities"), capabilities);
    return node;
}

QJsonArray FaTcpClient::buildDemoChildren() const
{
    QJsonArray capabilities;
    capabilities.append(QStringLiteral("browse"));
    capabilities.append(QStringLiteral("download"));

    QJsonArray children;
    for (int i = 1; i <= 2; ++i) {
        const QString childId = QStringLiteral("%1-sub-%2").arg(m_nodeId).arg(i);
        QJsonObject child;
        child.insert(QStringLiteral("node_id"), childId);
        child.insert(QStringLiteral("node_name"), QStringLiteral("Demo Sub Node %1").arg(i));
        child.insert(QStringLiteral("parent_node_id"), m_nodeId);
        child.insert(QStringLiteral("root_gateway_id"), m_nodeId);
        child.insert(QStringLiteral("route_path"), QStringLiteral("cloud/%1/%2").arg(m_nodeId, childId));
        child.insert(QStringLiteral("node_type"), QStringLiteral("sub"));
        child.insert(QStringLiteral("status"), QStringLiteral("online"));
        child.insert(QStringLiteral("lan_ip"), QStringLiteral("10.0.0.%1").arg(20 + i));
        child.insert(QStringLiteral("listen_port"), 29310 + i);
        child.insert(QStringLiteral("capabilities"), capabilities);
        children.append(child);
    }
    return children;
}

void FaTcpClient::sendBrowseRootsRequest()
{
    if (m_sessionId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::BrowseRootsReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud") << m_nodeId;
    envelope.body.insert(QStringLiteral("target_node_id"), m_nodeId);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::sendRepoRegisterRequest()
{
    if (m_sessionId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::RepoRegisterReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("repo_name"), QStringLiteral("Demo Repo %1").arg(m_nodeId));
    envelope.body.insert(QStringLiteral("owner_node_id"), m_nodeId);
    envelope.body.insert(QStringLiteral("share_path"), QDir::currentPath());
    envelope.body.insert(QStringLiteral("is_public"), true);
    envelope.body.insert(QStringLiteral("description"), QStringLiteral("Auto registered demo repository"));
    envelope.body.insert(QStringLiteral("access_scope"), QStringLiteral("all_online_nodes"));
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::sendRepoListRequest()
{
    if (m_sessionId.isEmpty()) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::RepoListReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("only_online"), true);
    envelope.body.insert(QStringLiteral("keyword"), QString());
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::sendRepoBrowseRequest(quint64 repoId)
{
    if (m_sessionId.isEmpty() || repoId == 0) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::RepoBrowseReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("repo_id"), QString::number(repoId));
    envelope.body.insert(QStringLiteral("path"), QStringLiteral("/"));
    QJsonObject page;
    page.insert(QStringLiteral("page_no"), 1);
    page.insert(QStringLiteral("page_size"), 500);
    envelope.body.insert(QStringLiteral("page"), page);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::sendRepoDisableRequest(quint64 repoId)
{
    if (m_sessionId.isEmpty() || repoId == 0) {
        return;
    }

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::RepoDisableReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("repo_id"), QString::number(repoId));
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::sendTransferCreateRequest()
{
    if (m_sessionId.isEmpty() || m_transferCreateSent) {
        return;
    }
    m_transferCreateSent = true;
    const QString targetNodeId = m_transferTargetNodeId.isEmpty() ? m_nodeId : m_transferTargetNodeId;
    const QString prefix = m_enableServerCacheDemo ? QStringLiteral("phase9-cache") :
        (m_enableResumeDemo ? QStringLiteral("phase10-resume") : QStringLiteral("phase8-demo"));
    const QString sourcePath = QDir::toNativeSeparators(QDir::current().absoluteFilePath(QStringLiteral("%1.%2.txt").arg(prefix, m_nodeId)));
    const QString targetPath = QDir::toNativeSeparators(QDir::current().absoluteFilePath(QStringLiteral("%1.%2.received.txt").arg(prefix, targetNodeId)));
    const quint64 fileSize = 4096;
    createDemoSourceFile(sourcePath, fileSize);
    QFile::remove(targetPath);

    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::TransferCreateReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("source_node_id"), m_nodeId);
    envelope.body.insert(QStringLiteral("target_node_id"), targetNodeId);
    envelope.body.insert(QStringLiteral("direction"), QStringLiteral("UPLOAD"));
    envelope.body.insert(QStringLiteral("transfer_mode"), m_enableServerCacheDemo ? QStringLiteral("SERVER_CACHE") : QStringLiteral("RELAY"));
    envelope.body.insert(QStringLiteral("file_name"), QFileInfo(sourcePath).fileName());
    envelope.body.insert(QStringLiteral("source_path"), sourcePath);
    envelope.body.insert(QStringLiteral("target_path"), targetPath);
    envelope.body.insert(QStringLiteral("file_size"), QString::number(fileSize));
    envelope.body.insert(QStringLiteral("chunk_size"), 1024);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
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
    Protocol::MessageEnvelope response;
    response.header = request.header;
    response.header.msgType = QString::fromLatin1(Protocol::MessageType::Rsp);
    response.header.cmd = QString::fromLatin1(Protocol::Command::TransferAcceptRsp);
    response.header.sessionId = m_sessionId;
    response.header.fromNodeId = m_nodeId;
    response.header.toNodeId = QStringLiteral("cloud");
    response.header.timestamp = QDateTime::currentSecsSinceEpoch();
    response.header.needAck = false;
    response.body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("accepted"));
    response.body.insert(QStringLiteral("transfer_id"), request.body.value(QStringLiteral("transfer_id")).toString());
    response.body.insert(QStringLiteral("accept"), true);
    response.body.insert(QStringLiteral("target_path"), request.body.value(QStringLiteral("target_path")).toString());
    response.body.insert(QStringLiteral("overwrite_policy"), QStringLiteral("rename"));
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(response));
}

void FaTcpClient::handleFileChunk(const Protocol::MessageEnvelope &chunk)
{
    const QString transferId = chunk.body.value(QStringLiteral("transfer_id")).toString();
    const QString targetPath = chunk.body.value(QStringLiteral("target_path")).toString();
    const QByteArray payload = QByteArray::fromBase64(chunk.body.value(QStringLiteral("payload_base64")).toString().toUtf8());
    const quint64 offset = chunk.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkIndex = chunk.body.value(QStringLiteral("chunk_index")).toInt();
    const bool isLastChunk = chunk.body.value(QStringLiteral("is_last_chunk")).toBool(false);

    QFile file(targetPath);
    if (!file.open(QIODevice::ReadWrite)) {
        FaLogger::warn(QStringLiteral("open target file failed: %1").arg(targetPath));
        return;
    }
    file.seek(static_cast<qint64>(offset));
    file.write(payload);
    file.close();

    Protocol::MessageEnvelope ack;
    ack.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                        QString::fromLatin1(Protocol::Command::FileChunkAck),
                                        m_nodeId,
                                        QStringLiteral("cloud"),
                                        false);
    ack.header.sessionId = m_sessionId;
    ack.header.requestId = chunk.header.requestId;
    ack.body.insert(QStringLiteral("transfer_id"), transferId);
    ack.body.insert(QStringLiteral("chunk_index"), chunkIndex);
    ack.body.insert(QStringLiteral("chunk_offset"), QString::number(offset));
    ack.body.insert(QStringLiteral("received_size"), payload.size());
    ack.body.insert(QStringLiteral("is_last_chunk"), isLastChunk);
    ack.body.insert(QStringLiteral("chunk_checksum_ok"), true);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(ack));
}

void FaTcpClient::handleFileChunkAck(const Protocol::MessageEnvelope &ack)
{
    const QString transferId = ack.body.value(QStringLiteral("transfer_id")).toString();
    if (!m_transfers.contains(transferId)) {
        return;
    }

    TransferRuntime runtime = m_transfers.value(transferId);
    runtime.ackedChunks += 1;
    m_transfers.insert(transferId, runtime);
    FaLogger::info(QStringLiteral("file chunk ack transfer_id=%1 chunk=%2 acked=%3/%4")
                       .arg(transferId)
                       .arg(ack.body.value(QStringLiteral("chunk_index")).toInt())
                       .arg(runtime.ackedChunks)
                       .arg(runtime.totalChunks));

    if (m_enableResumeDemo && !runtime.resumeQuerySent && runtime.ackedChunks >= 2 && runtime.ackedChunks < runtime.totalChunks) {
        runtime.resumeQuerySent = true;
        m_transfers.insert(transferId, runtime);
        sendResumeQuery(transferId);
    }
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
    FaLogger::info(QStringLiteral("resume point transfer_id=%1 chunk=%2 offset=%3")
                       .arg(transferId)
                       .arg(resumeFromChunk)
                       .arg(resumeFromOffset));
    sendFileChunksFrom(transferId, resumeFromChunk);
}

void FaTcpClient::handleServerCacheUploadAck(const Protocol::MessageEnvelope &ack)
{
    const QString transferId = ack.body.value(QStringLiteral("transfer_id")).toString();
    if (!m_transfers.contains(transferId)) {
        return;
    }

    TransferRuntime runtime = m_transfers.value(transferId);
    runtime.uploadedChunks += 1;
    if (runtime.serverCacheToken.isEmpty()) {
        runtime.serverCacheToken = ack.body.value(QStringLiteral("cache_token")).toString();
    }
    m_transfers.insert(transferId, runtime);

    FaLogger::info(QStringLiteral("server cache upload ack transfer_id=%1 chunk=%2 uploaded=%3/%4 status=%5")
                       .arg(transferId)
                       .arg(ack.body.value(QStringLiteral("chunk_index")).toInt())
                       .arg(runtime.uploadedChunks)
                       .arg(runtime.totalChunks)
                       .arg(ack.body.value(QStringLiteral("cache_status")).toString()));

    if (ack.body.value(QStringLiteral("is_last_chunk")).toBool(false)) {
        sendServerCacheDownloadRequest(transferId);
    }
}

void FaTcpClient::handleServerCacheDownloadChunk(const Protocol::MessageEnvelope &chunk)
{
    if (chunk.body.value(QStringLiteral("result")).toInt(Protocol::ErrorCode::Success) != Protocol::ErrorCode::Success) {
        FaLogger::warn(QStringLiteral("server cache download failed: %1").arg(chunk.body.value(QStringLiteral("message")).toString()));
        return;
    }

    const QString transferId = chunk.body.value(QStringLiteral("transfer_id")).toString();
    const QString targetPath = chunk.body.value(QStringLiteral("target_path")).toString();
    const QByteArray payload = QByteArray::fromBase64(chunk.body.value(QStringLiteral("payload_base64")).toString().toUtf8());
    const quint64 offset = chunk.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkIndex = chunk.body.value(QStringLiteral("chunk_index")).toInt();
    const bool isLastChunk = chunk.body.value(QStringLiteral("is_last_chunk")).toBool(false);

    QFile file(targetPath);
    if (!file.open(QIODevice::ReadWrite)) {
        FaLogger::warn(QStringLiteral("open server cache download target failed: %1").arg(targetPath));
        return;
    }
    file.seek(static_cast<qint64>(offset));
    file.write(payload);
    file.close();

    Protocol::MessageEnvelope ack;
    ack.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                        QString::fromLatin1(Protocol::Command::ServerCacheDownloadAck),
                                        m_nodeId,
                                        QStringLiteral("cloud"),
                                        false);
    ack.header.sessionId = m_sessionId;
    ack.header.requestId = chunk.header.requestId;
    ack.body.insert(QStringLiteral("transfer_id"), transferId);
    ack.body.insert(QStringLiteral("cache_token"), chunk.body.value(QStringLiteral("cache_token")).toString());
    ack.body.insert(QStringLiteral("chunk_index"), chunkIndex);
    ack.body.insert(QStringLiteral("chunk_offset"), QString::number(offset));
    ack.body.insert(QStringLiteral("received_size"), payload.size());
    ack.body.insert(QStringLiteral("is_last_chunk"), isLastChunk);
    ack.body.insert(QStringLiteral("chunk_checksum_ok"), true);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(ack));

    FaLogger::info(QStringLiteral("server cache download chunk transfer_id=%1 chunk=%2 size=%3 last=%4")
                       .arg(transferId)
                       .arg(chunkIndex)
                       .arg(payload.size())
                       .arg(isLastChunk));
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
    if (!m_transfers.contains(transferId)) {
        return;
    }

    TransferRuntime runtime = m_transfers.value(transferId);
    QFile file(runtime.sourcePath);
    if (!file.open(QIODevice::ReadOnly)) {
        FaLogger::warn(QStringLiteral("open source file failed: %1").arg(runtime.sourcePath));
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
        const QByteArray checksum = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();

        Protocol::MessageEnvelope chunk;
        chunk.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                              QString::fromLatin1(Protocol::Command::FileChunk),
                                              m_nodeId,
                                              QStringLiteral("cloud"),
                                              false);
        chunk.header.sessionId = m_sessionId;
        chunk.body.insert(QStringLiteral("transfer_id"), transferId);
        chunk.body.insert(QStringLiteral("from_node_id"), m_nodeId);
        chunk.body.insert(QStringLiteral("to_node_id"), m_nodeId);
        chunk.body.insert(QStringLiteral("target_path"), runtime.targetPath);
        chunk.body.insert(QStringLiteral("chunk_index"), chunkIndex);
        chunk.body.insert(QStringLiteral("chunk_offset"), QString::number(offset));
        chunk.body.insert(QStringLiteral("chunk_size"), payload.size());
        chunk.body.insert(QStringLiteral("file_size"), QString::number(runtime.fileSize));
        chunk.body.insert(QStringLiteral("is_last_chunk"), isLastChunk);
        chunk.body.insert(QStringLiteral("chunk_checksum"), QString::fromLatin1(checksum));
        chunk.body.insert(QStringLiteral("payload_base64"), QString::fromLatin1(payload.toBase64()));
        sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(chunk));

        offset += static_cast<quint64>(payload.size());
        ++chunkIndex;
        ++sentChunks;
    }
    FaLogger::info(QStringLiteral("file chunks sent transfer_id=%1 start_chunk=%2 sent=%3")
                       .arg(transferId)
                       .arg(startChunk)
                       .arg(sentChunks));
}

void FaTcpClient::sendResumeQuery(const QString &transferId)
{
    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::FileTransferResumeQueryReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");
    envelope.body.insert(QStringLiteral("transfer_id"), transferId);
    sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(envelope));
}

void FaTcpClient::sendServerCacheUploadChunks(const QString &transferId)
{
    if (!m_transfers.contains(transferId)) {
        return;
    }

    TransferRuntime runtime = m_transfers.value(transferId);
    QFile file(runtime.sourcePath);
    if (!file.open(QIODevice::ReadOnly)) {
        FaLogger::warn(QStringLiteral("open server cache source failed: %1").arg(runtime.sourcePath));
        return;
    }

    int chunkIndex = 0;
    quint64 offset = 0;
    while (!file.atEnd()) {
        const QByteArray payload = file.read(runtime.chunkSize);
        const bool isLastChunk = file.atEnd();
        const QByteArray checksum = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();

        Protocol::MessageEnvelope chunk;
        chunk.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                              QString::fromLatin1(Protocol::Command::ServerCacheUploadChunk),
                                              m_nodeId,
                                              QStringLiteral("cloud"),
                                              false);
        chunk.header.sessionId = m_sessionId;
        chunk.body.insert(QStringLiteral("transfer_id"), transferId);
        chunk.body.insert(QStringLiteral("cache_token"), runtime.serverCacheToken);
        chunk.body.insert(QStringLiteral("chunk_index"), chunkIndex);
        chunk.body.insert(QStringLiteral("chunk_offset"), QString::number(offset));
        chunk.body.insert(QStringLiteral("chunk_size"), payload.size());
        chunk.body.insert(QStringLiteral("file_size"), QString::number(runtime.fileSize));
        chunk.body.insert(QStringLiteral("is_last_chunk"), isLastChunk);
        chunk.body.insert(QStringLiteral("chunk_checksum"), QString::fromLatin1(checksum));
        chunk.body.insert(QStringLiteral("payload_base64"), QString::fromLatin1(payload.toBase64()));
        sendJsonLine(Protocol::FaJsonUtil::serializeEnvelopeLine(chunk));

        offset += static_cast<quint64>(payload.size());
        ++chunkIndex;
    }
    FaLogger::info(QStringLiteral("server cache upload chunks sent transfer_id=%1 chunks=%2").arg(transferId).arg(chunkIndex));
}

void FaTcpClient::sendServerCacheDownloadRequest(const QString &transferId)
{
    if (!m_transfers.contains(transferId)) {
        return;
    }

    const TransferRuntime runtime = m_transfers.value(transferId);
    Protocol::MessageEnvelope envelope;
    envelope.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                             QString::fromLatin1(Protocol::Command::ServerCacheDownloadReq),
                                             m_nodeId,
                                             QStringLiteral("cloud"),
                                             true);
    envelope.header.sessionId = m_sessionId;
    envelope.header.routePath = QStringList() << m_nodeId << QStringLiteral("cloud");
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
    response.header.sessionId = m_sessionId;
    response.header.fromNodeId = m_nodeId;
    response.header.toNodeId = QStringLiteral("cloud");
    response.header.timestamp = QDateTime::currentSecsSinceEpoch();
    response.header.needAck = false;
    response.body = body;
    return response;
}

QJsonObject FaTcpClient::fileInfoToEntry(const QFileInfo &fileInfo) const
{
    QJsonObject entry;
    entry.insert(QStringLiteral("entry_name"), fileInfo.fileName().isEmpty() ? fileInfo.absoluteFilePath() : fileInfo.fileName());
    entry.insert(QStringLiteral("entry_path"), QDir::toNativeSeparators(fileInfo.absoluteFilePath()));
    entry.insert(QStringLiteral("entry_type"), fileInfo.isDir() ? QStringLiteral("dir") : QStringLiteral("file"));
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
    const QFileInfoList drives = QDir::drives();
    for (const QFileInfo &drive : drives) {
        QJsonObject entry;
        entry.insert(QStringLiteral("entry_name"), QDir::toNativeSeparators(drive.absoluteFilePath()));
        entry.insert(QStringLiteral("entry_path"), QDir::toNativeSeparators(drive.absoluteFilePath()));
        entry.insert(QStringLiteral("entry_type"), QStringLiteral("drive"));
        entry.insert(QStringLiteral("size"), 0);
        entry.insert(QStringLiteral("modify_time"), QString());
        entry.insert(QStringLiteral("can_read"), drive.isReadable());
        entry.insert(QStringLiteral("can_write"), drive.isWritable());
        entry.insert(QStringLiteral("hidden"), false);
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
    QFileInfo fileInfo(path);
    if (!fileInfo.exists()) {
        return Protocol::makeResultBody(1202, QStringLiteral("path not found"));
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("target_node_id"), request.body.value(QStringLiteral("target_node_id")).toString());
    body.insert(QStringLiteral("entry"), fileInfoToEntry(fileInfo));
    return body;
}

} // namespace Client
} // namespace FileAuto
