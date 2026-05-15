#include "FaNodeRegistryService.h"

#include "log/FaLogger.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QJsonDocument>
#include <QtCore/QList>
#include <QtCore/QPair>
#include <QtCore/QUuid>
#include <QtCore/QVariant>
#include <QtSql/QSqlError>
#include <QtSql/QSqlQuery>
#include <QtSql/QSqlRecord>

namespace FileAuto {
namespace Server {

namespace {

QString valueString(const QJsonObject &object, const QString &key, const QString &defaultValue = QString())
{
    const QString value = object.value(key).toString();
    return value.isEmpty() ? defaultValue : value;
}

QJsonArray valueArray(const QJsonObject &object, const QString &key)
{
    const QJsonValue value = object.value(key);
    return value.isArray() ? value.toArray() : QJsonArray();
}

int statusCode(const QString &status)
{
    return status.compare(QStringLiteral("online"), Qt::CaseInsensitive) == 0 ? 1 : 0;
}

QString statusName(int status)
{
    return status == 1 ? QStringLiteral("online") : QStringLiteral("offline");
}

QString routePathForNode(const QJsonObject &node)
{
    QString routePath = node.value(QStringLiteral("route_path")).toString();
    if (!routePath.isEmpty()) {
        return routePath;
    }

    const QString nodeId = node.value(QStringLiteral("node_id")).toString();
    const QString parentNodeId = valueString(node, QStringLiteral("parent_node_id"), QStringLiteral("cloud"));
    if (parentNodeId == QStringLiteral("cloud")) {
        return QStringLiteral("cloud/%1").arg(nodeId);
    }
    return QStringLiteral("cloud/%1/%2").arg(parentNodeId, nodeId);
}

} // 匿名命名空间

FaNodeRegistryService::FaNodeRegistryService(const FaDatabaseConfig &config, QObject *parent)
    : QObject(parent)
    , m_dbConfig(config)
    , m_strConnectionName(QStringLiteral("FileAutoNodeRegistry"))
    , m_strExpectedAuthToken(QStringLiteral("pre_shared_token"))
{
}

FaNodeRegistryService::~FaNodeRegistryService()
{
    const QString connectionName = m_strConnectionName;
    if (m_db.isValid()) {
        m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
    }
}

bool FaNodeRegistryService::open()
{
    m_strLastError.clear();
    m_db = QSqlDatabase::addDatabase(m_dbConfig.driverName, m_strConnectionName);
    m_db.setHostName(m_dbConfig.hostName);
    m_db.setPort(m_dbConfig.port);
    m_db.setDatabaseName(m_dbConfig.databaseName);
    m_db.setUserName(m_dbConfig.userName);
    m_db.setPassword(m_dbConfig.password);

    if (!m_db.open()) {
        m_strLastError = m_db.lastError().text();
        return false;
    }

    FaLogger::info(QStringLiteral("node registry database connection ready"));
    return true;
}

QString FaNodeRegistryService::lastError() const
{
    return m_strLastError;
}

void FaNodeRegistryService::setExpectedAuthToken(const QString &token)
{
    const QString trimmed = token.trimmed();
    if (!trimmed.isEmpty()) {
        m_strExpectedAuthToken = trimmed;
    }
}

void FaNodeRegistryService::setAckProtocolVersion(int version)
{
    m_nAckProtocolVersion = qMax(Protocol::AckProtocol::CurrentVersion, version);
}

int FaNodeRegistryService::ackProtocolVersion() const
{
    return m_nAckProtocolVersion;
}

bool FaNodeRegistryService::handleRegister(const Protocol::MessageEnvelope &request,
                                           const QString &remoteIp,
                                           quint16 remotePort,
                                           Protocol::MessageEnvelope *response,
                                           QString *registeredNodeId,
                                           QString *registeredSessionId)
{
    const QJsonObject auth = request.body.value(QStringLiteral("auth")).toObject();
    const QJsonObject node = request.body.value(QStringLiteral("node")).toObject();
    const QString nodeId = node.value(QStringLiteral("node_id")).toString();

    if (!validateToken(auth)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeRegisterRsp),
                                      Protocol::ErrorCode::InvalidToken,
                                      QStringLiteral("invalid token"));
        return true;
    }

    if (nodeId.isEmpty() || node.value(QStringLiteral("node_name")).toString().isEmpty()) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeRegisterRsp),
                                      Protocol::ErrorCode::InvalidParam,
                                      QStringLiteral("node_id and node_name are required"));
        return true;
    }

    if (!upsertNode(node)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeRegisterRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    const QString sessionId = QStringLiteral("sess_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!insertSession(sessionId, node, remoteIp, remotePort)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeRegisterRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    QJsonObject session;
    session.insert(QStringLiteral("session_id"), sessionId);
    session.insert(QStringLiteral("heartbeat_interval_sec"), 3);
    session.insert(QStringLiteral("heartbeat_timeout_sec"), 10);
    session.insert(QStringLiteral("server_time"), QString::number(QDateTime::currentSecsSinceEpoch()));

    QJsonObject responseNode;
    responseNode.insert(QStringLiteral("node_id"), nodeId);
    responseNode.insert(QStringLiteral("accepted"), true);
    responseNode.insert(QStringLiteral("status"), QStringLiteral("online"));

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("session"), session);
    body.insert(QStringLiteral("node"), responseNode);

    const QJsonObject protocolFeatures = node.value(QStringLiteral("protocol_features")).toObject();
    const bool supportsBinaryAck = protocolFeatures.value(
        QString::fromLatin1(Protocol::ProtocolFeature::BinaryChunkAck)).toBool(false);
    const bool acceptsLegacyJsonAck = Protocol::AckProtocol::acceptsLegacyJsonAck(m_nAckProtocolVersion);
    if (!supportsBinaryAck && !acceptsLegacyJsonAck) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeRegisterRsp),
                                      Protocol::ErrorCode::InvalidParam,
                                      QStringLiteral("binary ACK is required by ACK protocol version %1")
                                          .arg(m_nAckProtocolVersion));
        return true;
    }

    QJsonObject protocol;
    protocol.insert(QStringLiteral("ack_protocol_version"), m_nAckProtocolVersion);
    protocol.insert(QStringLiteral("ack_transport"),
                    QString::fromLatin1(supportsBinaryAck ? Protocol::AckTransport::BinaryFrame
                                                           : Protocol::AckTransport::LegacyJson));
    protocol.insert(QStringLiteral("binary_ack_frame_type"), QStringLiteral("FileChunkAck"));
    protocol.insert(QStringLiteral("binary_ack_payload_format"),
                    QString::fromLatin1(Protocol::AckProtocol::binaryPayloadFormat(m_nAckProtocolVersion)));
    protocol.insert(QStringLiteral("legacy_json_ack_accepted"), acceptsLegacyJsonAck);
    protocol.insert(QStringLiteral("legacy_json_ack_deprecated"), true);
    protocol.insert(QStringLiteral("legacy_json_ack_deprecated_since_protocol_version"),
                    Protocol::AckProtocol::LegacyJsonDeprecatedSinceVersion);
    protocol.insert(QStringLiteral("legacy_json_ack_remove_in_protocol_version"),
                    Protocol::AckProtocol::LegacyJsonRemoveInVersion);
    protocol.insert(QStringLiteral("legacy_json_ack_deprecation_note"),
                    QStringLiteral("legacy JSON chunk ACK is accepted only for protocol v1 compatibility and will be rejected when ACK protocol v2 is required"));
    body.insert(QStringLiteral("protocol"), protocol);
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::NodeRegisterRsp), body);

    if (registeredNodeId) {
        *registeredNodeId = nodeId;
    }
    if (registeredSessionId) {
        *registeredSessionId = sessionId;
    }

    FaLogger::info(QStringLiteral("node registered: node_id=%1 session_id=%2").arg(nodeId, sessionId));
    return true;
}

bool FaNodeRegistryService::handleHeartbeat(const Protocol::MessageEnvelope &request,
                                            const QString &boundNodeId,
                                            const QString &boundSessionId,
                                            Protocol::MessageEnvelope *response)
{
    const QString nodeId = request.body.value(QStringLiteral("node_id")).toString();
    const QString sessionId = request.body.value(QStringLiteral("session_id")).toString();

    if (nodeId.isEmpty() || sessionId.isEmpty() || nodeId != boundNodeId || sessionId != boundSessionId) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeHeartbeatRsp),
                                      Protocol::ErrorCode::InvalidSession,
                                      QStringLiteral("invalid heartbeat session"));
        return true;
    }

    QSqlQuery updateNode(m_db);
    updateNode.prepare(QStringLiteral(
        "UPDATE ft_node "
        "SET status=1, last_heartbeat_at=NOW(), last_online_at=NOW(), updated_at=NOW() "
        "WHERE node_id=:node_id"));
    updateNode.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!execPrepared(&updateNode, QStringLiteral("update heartbeat node"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeHeartbeatRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    QSqlQuery updateSession(m_db);
    updateSession.prepare(QStringLiteral(
        "UPDATE ft_node_session SET updated_at=NOW() "
        "WHERE session_id=:session_id AND node_id=:node_id AND is_active=1"));
    updateSession.bindValue(QStringLiteral(":session_id"), sessionId);
    updateSession.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!execPrepared(&updateSession, QStringLiteral("update heartbeat session"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeHeartbeatRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    if (!insertHeartbeatLog(request, nodeId, sessionId)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeHeartbeatRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    const QJsonArray children = valueArray(request.body, QStringLiteral("children"));
    if (!upsertChildNodes(nodeId, children)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeHeartbeatRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("server_time"), QString::number(QDateTime::currentSecsSinceEpoch()));
    body.insert(QStringLiteral("commands"), QJsonArray());
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::NodeHeartbeatRsp), body);
    return true;
}

bool FaNodeRegistryService::handleOnlineNodeList(const Protocol::MessageEnvelope &request,
                                                 Protocol::MessageEnvelope *response)
{
    int total = 0;
    const QJsonObject filter = request.body.value(QStringLiteral("filter")).toObject();
    const QJsonArray nodes = queryOnlineNodes(filter, &total);
    FaLogger::info(QStringLiteral("online node list queried: total=%1").arg(total));

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("total"), total);
    body.insert(QStringLiteral("nodes"), nodes);

    const QString rspCmd = request.header.cmd == QString::fromLatin1(Protocol::Command::NodeListReq)
        ? QString::fromLatin1(Protocol::Command::NodeListRsp)
        : QString::fromLatin1(Protocol::Command::OnlineNodeListRsp);
    *response = makeResponse(request, rspCmd, body);
    return true;
}

bool FaNodeRegistryService::handleNodeTree(const Protocol::MessageEnvelope &request,
                                           Protocol::MessageEnvelope *response)
{
    const QJsonObject filter = request.body.value(QStringLiteral("filter")).toObject();
    const bool includeOffline = filter.value(QStringLiteral("include_offline")).toBool(true);

    int total = 0;
    const QJsonArray nodes = queryTreeNodes(includeOffline, &total);

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("total"), total);
    body.insert(QStringLiteral("nodes"), nodes);
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::NodeTreeRsp), body);
    return true;
}

void FaNodeRegistryService::markOffline(const QString &nodeId, const QString &sessionId, const QString &reason)
{
    if (nodeId.isEmpty() || sessionId.isEmpty()) {
        return;
    }

    QSqlQuery closeSession(m_db);
    closeSession.prepare(QStringLiteral(
        "UPDATE ft_node_session "
        "SET is_active=0, disconnected_at=NOW(), updated_at=NOW() "
        "WHERE session_id=:session_id"));
    Q_UNUSED(reason);
    closeSession.bindValue(QStringLiteral(":session_id"), sessionId);
    execPrepared(&closeSession, QStringLiteral("close session"));

    QSqlQuery activeCount(m_db);
    activeCount.prepare(QStringLiteral(
        "SELECT COUNT(*) FROM ft_node_session "
        "WHERE node_id=:node_id AND is_active=1"));
    activeCount.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!execPrepared(&activeCount, QStringLiteral("count active sessions"))) {
        return;
    }

    int count = 0;
    if (activeCount.next()) {
        count = activeCount.value(0).toInt();
    }

    if (count == 0) {
        QSqlQuery updateNode(m_db);
        updateNode.prepare(QStringLiteral(
            "UPDATE ft_node SET status=0, updated_at=NOW() "
            "WHERE node_id=:node_id OR parent_node_id=:node_id OR root_gateway_id=:node_id"));
        updateNode.bindValue(QStringLiteral(":node_id"), nodeId);
        execPrepared(&updateNode, QStringLiteral("mark node offline"));
    }
}

void FaNodeRegistryService::markHeartbeatTimeouts(int timeoutSeconds)
{
    QSqlQuery timeoutSessions(m_db);
    timeoutSessions.prepare(QStringLiteral(
        "SELECT session_id, node_id FROM ft_node_session "
        "WHERE is_active=1 AND updated_at < DATE_SUB(NOW(), INTERVAL %1 SECOND)")
                                .arg(qMax(1, timeoutSeconds)));
    if (!execPrepared(&timeoutSessions, QStringLiteral("query heartbeat timeouts"))) {
        return;
    }

    QList<QPair<QString, QString> > expiredSessions;
    while (timeoutSessions.next()) {
        expiredSessions.append(qMakePair(timeoutSessions.value(QStringLiteral("node_id")).toString(),
                                         timeoutSessions.value(QStringLiteral("session_id")).toString()));
    }

    for (const QPair<QString, QString> &session : expiredSessions) {
        markOffline(session.first, session.second, QStringLiteral("heartbeat timeout"));
    }
}

void FaNodeRegistryService::insertBrowseLog(const QString &requestId,
                                            const QString &operatorNodeId,
                                            const QString &targetNodeId,
                                            const QString &browseCmd,
                                            const QString &path,
                                            int resultCode,
                                            const QString &message)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_browse_log (request_id, operator_node_id, target_node_id, browse_type, browse_path, result_code, message) "
        "VALUES (:request_id, :operator_node_id, :target_node_id, :browse_type, :browse_path, :result_code, :message)"));
    query.bindValue(QStringLiteral(":request_id"), requestId);
    query.bindValue(QStringLiteral(":operator_node_id"), operatorNodeId);
    query.bindValue(QStringLiteral(":target_node_id"), targetNodeId);
    query.bindValue(QStringLiteral(":browse_type"), browseCmd);
    query.bindValue(QStringLiteral(":browse_path"), path);
    query.bindValue(QStringLiteral(":result_code"), resultCode);
    query.bindValue(QStringLiteral(":message"), message);
    execPrepared(&query, QStringLiteral("insert browse log"));
}

void FaNodeRegistryService::insertCommandLog(const Protocol::MessageEnvelope &request,
                                             int resultCode,
                                             const QString &message)
{
    Protocol::MessageEnvelope sanitized = request;
    if (sanitized.body.contains(QStringLiteral("auth"))) {
        QJsonObject auth = sanitized.body.value(QStringLiteral("auth")).toObject();
        if (auth.contains(QStringLiteral("token"))) {
            auth.insert(QStringLiteral("token"), QStringLiteral("<redacted>"));
            sanitized.body.insert(QStringLiteral("auth"), auth);
        }
    }
    const QString requestJson = QString::fromUtf8(QJsonDocument(Protocol::envelopeToJson(sanitized)).toJson(QJsonDocument::Compact));
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_command_log (request_id, session_id, from_node_id, to_node_id, msg_type, cmd, result_code, message, body_json) "
        "VALUES (:request_id, :session_id, :from_node_id, :to_node_id, :msg_type, :cmd, :result_code, :message, :body_json)"));
    query.bindValue(QStringLiteral(":request_id"), request.header.requestId);
    query.bindValue(QStringLiteral(":session_id"), request.header.sessionId);
    query.bindValue(QStringLiteral(":from_node_id"), request.header.fromNodeId);
    query.bindValue(QStringLiteral(":to_node_id"), request.header.toNodeId);
    query.bindValue(QStringLiteral(":msg_type"), request.header.msgType);
    query.bindValue(QStringLiteral(":cmd"), request.header.cmd);
    query.bindValue(QStringLiteral(":result_code"), resultCode);
    query.bindValue(QStringLiteral(":message"), message);
    query.bindValue(QStringLiteral(":body_json"), requestJson);
    execPrepared(&query, QStringLiteral("insert command log"));
}

bool FaNodeRegistryService::hasNodeCapability(const QString &nodeId, const QString &capability)
{
    if (nodeId.isEmpty() || capability.trimmed().isEmpty()) {
        return false;
    }

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT capabilities_json FROM ft_node WHERE node_id=:node_id AND status=1 LIMIT 1"));
    query.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!execPrepared(&query, QStringLiteral("query node capability"))) {
        return false;
    }
    if (!query.next()) {
        return false;
    }

    const QJsonArray capabilities = compactStringToJsonArray(query.value(0).toString());
    for (const QJsonValue &value : capabilities) {
        if (value.toString().compare(capability, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool FaNodeRegistryService::isBrowsePathAllowed(const QString &nodeId, const QString &path)
{
    const QString candidate = normalizedPolicyPath(path);
    if (nodeId.isEmpty() || candidate.isEmpty()) {
        return false;
    }

    const QJsonArray roots = latestBrowseRoots(nodeId);
    for (const QJsonValue &value : roots) {
        const QString root = normalizedPolicyPath(value.toString());
        if (root.isEmpty()) {
            continue;
        }
        if (QString::compare(candidate, root, Qt::CaseInsensitive) == 0 ||
            candidate.startsWith(root.endsWith('/') ? root : root + '/', Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

Protocol::MessageEnvelope FaNodeRegistryService::makeErrorResponse(const Protocol::MessageEnvelope &request,
                                                                    const QString &rspCmd,
                                                                    int result,
                                                                    const QString &message) const
{
    return makeResponse(request, rspCmd, Protocol::makeResultBody(result, message));
}

Protocol::MessageEnvelope FaNodeRegistryService::makeResponse(const Protocol::MessageEnvelope &request,
                                                              const QString &rspCmd,
                                                              const QJsonObject &body) const
{
    Protocol::MessageEnvelope response;
    response.header = request.header;
    response.header.msgType = QString::fromLatin1(Protocol::MessageType::Rsp);
    response.header.cmd = rspCmd;
    response.header.sessionId = request.header.sessionId;
    response.header.fromNodeId = QStringLiteral("cloud");
    response.header.toNodeId = request.header.fromNodeId;
    response.header.timestamp = QDateTime::currentSecsSinceEpoch();
    response.header.needAck = false;
    response.body = body;
    return response;
}

bool FaNodeRegistryService::upsertNode(const QJsonObject &node)
{
    const QString nodeId = node.value(QStringLiteral("node_id")).toString();
    const QString parentNodeId = valueString(node, QStringLiteral("parent_node_id"), QStringLiteral("cloud"));
    const QString rootGatewayId = valueString(node, QStringLiteral("root_gateway_id"), nodeId);
    const QString routePath = routePathForNode(node);
    const QJsonArray capabilities = valueArray(node, QStringLiteral("capabilities"));

    QSqlQuery closeOldSessions(m_db);
    closeOldSessions.prepare(QStringLiteral(
        "UPDATE ft_node_session SET is_active=0, disconnected_at=NOW(), updated_at=NOW() "
        "WHERE node_id=:node_id AND is_active=1"));
    closeOldSessions.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!execPrepared(&closeOldSessions, QStringLiteral("close old sessions"))) {
        return false;
    }

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_node ("
        "node_id, node_uuid, display_name, node_role, node_level, tenant_code, parent_node_id, root_gateway_id, "
        "status, ip_address, listen_port, capabilities_json, route_mode, route_path, route_hops_json, "
        "last_heartbeat_at, last_online_at"
        ") VALUES ("
        ":node_id, :node_uuid, :display_name, :node_role, :node_level, :tenant_code, :parent_node_id, :root_gateway_id, "
        "1, :ip_address, :listen_port, :capabilities_json, :route_mode, :route_path, :route_hops_json, "
        "NOW(), NOW()"
        ") ON DUPLICATE KEY UPDATE "
        "display_name=VALUES(display_name), node_role=VALUES(node_role), node_level=VALUES(node_level), tenant_code=VALUES(tenant_code), "
        "parent_node_id=VALUES(parent_node_id), root_gateway_id=VALUES(root_gateway_id), ip_address=VALUES(ip_address), "
        "listen_port=VALUES(listen_port), capabilities_json=VALUES(capabilities_json), route_mode=VALUES(route_mode), "
        "route_path=VALUES(route_path), route_hops_json=VALUES(route_hops_json), status=1, "
        "last_heartbeat_at=NOW(), last_online_at=NOW(), updated_at=NOW()"));
    query.bindValue(QStringLiteral(":node_id"), nodeId);
    query.bindValue(QStringLiteral(":node_uuid"), valueString(node, QStringLiteral("node_uuid"), nodeId));
    query.bindValue(QStringLiteral(":display_name"), node.value(QStringLiteral("node_name")).toString());
    query.bindValue(QStringLiteral(":node_role"), valueString(node, QStringLiteral("node_role"), valueString(node, QStringLiteral("node_type"), QStringLiteral("ROOT_CLIENT"))));
    query.bindValue(QStringLiteral(":node_level"), node.value(QStringLiteral("node_level")).toInt(1));
    query.bindValue(QStringLiteral(":tenant_code"), valueString(node, QStringLiteral("tenant_code"), QStringLiteral("default")));
    query.bindValue(QStringLiteral(":parent_node_id"), parentNodeId);
    query.bindValue(QStringLiteral(":root_gateway_id"), rootGatewayId);
    query.bindValue(QStringLiteral(":ip_address"), valueString(node, QStringLiteral("lan_ip"), node.value(QStringLiteral("ip_address")).toString()));
    query.bindValue(QStringLiteral(":listen_port"), node.value(QStringLiteral("listen_port")).toInt());
    query.bindValue(QStringLiteral(":capabilities_json"), jsonArrayToCompactString(capabilities));
    query.bindValue(QStringLiteral(":route_mode"), valueString(node, QStringLiteral("route_mode"), QStringLiteral("DIRECT")));
    query.bindValue(QStringLiteral(":route_path"), routePath);
    query.bindValue(QStringLiteral(":route_hops_json"), jsonArrayToCompactString(QJsonArray::fromStringList(routePath.split('/'))));
    return execPrepared(&query, QStringLiteral("upsert node"));
}

bool FaNodeRegistryService::upsertChildNodes(const QString &parentNodeId, const QJsonArray &children)
{
    for (const QJsonValue &value : children) {
        if (!value.isObject()) {
            m_strLastError = QStringLiteral("child node summary is not object");
            return false;
        }
        if (!upsertChildNode(parentNodeId, value.toObject())) {
            return false;
        }
    }
    return true;
}

bool FaNodeRegistryService::upsertChildNode(const QString &parentNodeId, const QJsonObject &child)
{
    const QString childNodeId = child.value(QStringLiteral("node_id")).toString();
    if (childNodeId.isEmpty()) {
        m_strLastError = QStringLiteral("child node_id is required");
        return false;
    }

    QSqlQuery parentQuery(m_db);
    parentQuery.prepare(QStringLiteral(
        "SELECT root_gateway_id FROM ft_node WHERE node_id=:parent_node_id LIMIT 1"));
    parentQuery.bindValue(QStringLiteral(":parent_node_id"), parentNodeId);
    if (!execPrepared(&parentQuery, QStringLiteral("query parent for child"))) {
        return false;
    }

    QString rootGatewayId = parentNodeId;
    if (parentQuery.next()) {
        const QString storedRoot = parentQuery.value(0).toString();
        if (!storedRoot.isEmpty()) {
            rootGatewayId = storedRoot;
        }
    }

    const QString routePath = valueString(child,
                                          QStringLiteral("route_path"),
                                          QStringLiteral("cloud/%1/%2").arg(parentNodeId, childNodeId));
    const QJsonArray capabilities = valueArray(child, QStringLiteral("capabilities"));
    const QString status = valueString(child, QStringLiteral("status"), QStringLiteral("online"));

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_node ("
        "node_id, node_uuid, display_name, node_role, node_level, tenant_code, parent_node_id, root_gateway_id, "
        "status, ip_address, listen_port, capabilities_json, route_mode, route_path, route_hops_json, "
        "last_heartbeat_at, last_online_at"
        ") VALUES ("
        ":node_id, :node_uuid, :display_name, 'CHILD_CLIENT', 2, 'default', :parent_node_id, :root_gateway_id, "
        ":status, :ip_address, :listen_port, :capabilities_json, 'PARENT_CHAIN', :route_path, :route_hops_json, "
        "NOW(), NOW()"
        ") ON DUPLICATE KEY UPDATE "
        "display_name=VALUES(display_name), node_role='CHILD_CLIENT', parent_node_id=VALUES(parent_node_id), "
        "root_gateway_id=VALUES(root_gateway_id), route_path=VALUES(route_path), ip_address=VALUES(ip_address), "
        "listen_port=VALUES(listen_port), capabilities_json=VALUES(capabilities_json), status=VALUES(status), "
        "last_heartbeat_at=NOW(), last_online_at=IF(VALUES(status)=1, NOW(), last_online_at), updated_at=NOW()"));
    query.bindValue(QStringLiteral(":node_id"), childNodeId);
    query.bindValue(QStringLiteral(":node_uuid"), valueString(child, QStringLiteral("node_uuid"), childNodeId));
    query.bindValue(QStringLiteral(":display_name"), valueString(child, QStringLiteral("node_name"), childNodeId));
    query.bindValue(QStringLiteral(":parent_node_id"), parentNodeId);
    query.bindValue(QStringLiteral(":root_gateway_id"), rootGatewayId);
    query.bindValue(QStringLiteral(":route_path"), routePath);
    query.bindValue(QStringLiteral(":route_hops_json"), jsonArrayToCompactString(QJsonArray::fromStringList(routePath.split('/'))));
    query.bindValue(QStringLiteral(":ip_address"), valueString(child, QStringLiteral("lan_ip"), child.value(QStringLiteral("ip_address")).toString()));
    query.bindValue(QStringLiteral(":listen_port"), child.value(QStringLiteral("listen_port")).toInt());
    query.bindValue(QStringLiteral(":capabilities_json"), jsonArrayToCompactString(capabilities));
    query.bindValue(QStringLiteral(":status"), statusCode(status));
    return execPrepared(&query, QStringLiteral("upsert child node"));
}

bool FaNodeRegistryService::insertSession(const QString &sessionId,
                                          const QJsonObject &node,
                                          const QString &remoteIp,
                                          quint16 remotePort)
{
    const QString nodeId = node.value(QStringLiteral("node_id")).toString();

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_node_session ("
        "session_id, node_id, connection_id, client_ip, client_port, is_active, connected_at"
        ") VALUES ("
        ":session_id, :node_id, :connection_id, :client_ip, :client_port, 1, NOW()"
        ")"));
    query.bindValue(QStringLiteral(":session_id"), sessionId);
    query.bindValue(QStringLiteral(":node_id"), nodeId);
    query.bindValue(QStringLiteral(":connection_id"), sessionId);
    query.bindValue(QStringLiteral(":client_ip"), remoteIp);
    query.bindValue(QStringLiteral(":client_port"), remotePort);
    return execPrepared(&query, QStringLiteral("insert node session"));
}

bool FaNodeRegistryService::insertHeartbeatLog(const Protocol::MessageEnvelope &request,
                                               const QString &nodeId,
                                               const QString &sessionId)
{
    const QJsonObject load = request.body.value(QStringLiteral("load")).toObject();
    const QJsonArray children = valueArray(request.body, QStringLiteral("children"));
    const QString rawJson = QString::fromUtf8(QJsonDocument(Protocol::envelopeToJson(request)).toJson(QJsonDocument::Compact));

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_node_heartbeat_log ("
        "node_id, session_id, heartbeat_time, status_snapshot, children_summary_json, extra_json"
        ") VALUES ("
        ":node_id, :session_id, NOW(), 1, :children_summary_json, :extra_json"
        ")"));
    query.bindValue(QStringLiteral(":node_id"), nodeId);
    query.bindValue(QStringLiteral(":session_id"), sessionId);
    query.bindValue(QStringLiteral(":children_summary_json"), QString::fromUtf8(QJsonDocument(children).toJson(QJsonDocument::Compact)));
    query.bindValue(QStringLiteral(":extra_json"), rawJson);
    return execPrepared(&query, QStringLiteral("insert heartbeat log"));
}

QJsonArray FaNodeRegistryService::queryOnlineNodes(const QJsonObject &filter, int *total)
{
    const bool onlyOnline = filter.value(QStringLiteral("only_online")).toBool(true);
    const QString nodeNameLike = filter.value(QStringLiteral("node_name_like")).toString();

    QString sql = QStringLiteral(
        "SELECT node_id, display_name, node_role, parent_node_id, root_gateway_id, route_path, "
        "status, capabilities_json FROM ft_node WHERE 1=1");
    if (onlyOnline) {
        sql.append(QStringLiteral(" AND status=1"));
    }
    if (!nodeNameLike.isEmpty()) {
        sql.append(QStringLiteral(" AND display_name LIKE :node_name_like"));
    }
    sql.append(QStringLiteral(" ORDER BY node_role, display_name LIMIT 200"));

    QSqlQuery query(m_db);
    bool queryOk = false;
    if (nodeNameLike.isEmpty()) {
        queryOk = query.exec(sql);
    } else {
        query.prepare(sql);
        query.bindValue(QStringLiteral(":node_name_like"), QStringLiteral("%%1%").arg(nodeNameLike));
        queryOk = query.exec();
    }

    QJsonArray nodes;
    if (!queryOk) {
        m_strLastError = QStringLiteral("query online nodes failed: %1").arg(query.lastError().text());
        FaLogger::error(m_strLastError);
        if (total) {
            *total = 0;
        }
        return nodes;
    }

    while (query.next()) {
        QJsonObject node;
        node.insert(QStringLiteral("node_id"), query.value(QStringLiteral("node_id")).toString());
        node.insert(QStringLiteral("node_name"), query.value(QStringLiteral("display_name")).toString());
        node.insert(QStringLiteral("node_type"), query.value(QStringLiteral("node_role")).toString());
        node.insert(QStringLiteral("parent_node_id"), query.value(QStringLiteral("parent_node_id")).toString());
        node.insert(QStringLiteral("root_gateway_id"), query.value(QStringLiteral("root_gateway_id")).toString());
        node.insert(QStringLiteral("route_path"), query.value(QStringLiteral("route_path")).toString());
        node.insert(QStringLiteral("status"), statusName(query.value(QStringLiteral("status")).toInt()));
        node.insert(QStringLiteral("capabilities"), compactStringToJsonArray(query.value(QStringLiteral("capabilities_json")).toString()));
        nodes.append(node);
    }

    if (total) {
        *total = nodes.size();
    }
    return nodes;
}

QJsonArray FaNodeRegistryService::queryTreeNodes(bool includeOffline, int *total)
{
    QString sql = QStringLiteral(
        "SELECT node_id, display_name, node_role, parent_node_id, root_gateway_id, route_path, "
        "status, capabilities_json FROM ft_node");
    if (!includeOffline) {
        sql.append(QStringLiteral(" WHERE status=1"));
    }
    sql.append(QStringLiteral(" ORDER BY route_path, node_id"));

    QSqlQuery query(m_db);
    QJsonArray nodes;
    if (!query.exec(sql)) {
        m_strLastError = QStringLiteral("query node tree failed: %1").arg(query.lastError().text());
        FaLogger::error(m_strLastError);
        if (total) {
            *total = 0;
        }
        return nodes;
    }

    while (query.next()) {
        QJsonObject node;
        node.insert(QStringLiteral("node_id"), query.value(QStringLiteral("node_id")).toString());
        node.insert(QStringLiteral("node_name"), query.value(QStringLiteral("display_name")).toString());
        node.insert(QStringLiteral("node_type"), query.value(QStringLiteral("node_role")).toString());
        node.insert(QStringLiteral("parent_node_id"), query.value(QStringLiteral("parent_node_id")).toString());
        node.insert(QStringLiteral("root_gateway_id"), query.value(QStringLiteral("root_gateway_id")).toString());
        node.insert(QStringLiteral("route_path"), query.value(QStringLiteral("route_path")).toString());
        node.insert(QStringLiteral("status"), statusName(query.value(QStringLiteral("status")).toInt()));
        node.insert(QStringLiteral("capabilities"), compactStringToJsonArray(query.value(QStringLiteral("capabilities_json")).toString()));
        nodes.append(node);
    }

    if (total) {
        *total = nodes.size();
    }
    return nodes;
}

bool FaNodeRegistryService::validateToken(const QJsonObject &auth) const
{
    const QString token = auth.value(QStringLiteral("token")).toString();
    return !m_strExpectedAuthToken.isEmpty() && token == m_strExpectedAuthToken;
}

QString FaNodeRegistryService::jsonArrayToCompactString(const QJsonArray &array) const
{
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QJsonArray FaNodeRegistryService::compactStringToJsonArray(const QString &jsonText) const
{
    const QJsonDocument document = QJsonDocument::fromJson(jsonText.toUtf8());
    return document.isArray() ? document.array() : QJsonArray();
}

QJsonArray FaNodeRegistryService::latestBrowseRoots(const QString &nodeId)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT body_json FROM ft_command_log "
        "WHERE from_node_id=:node_id AND cmd='NODE_REGISTER_REQ' "
        "ORDER BY id DESC LIMIT 1"));
    query.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!execPrepared(&query, QStringLiteral("query node browse roots"))) {
        return QJsonArray();
    }
    if (!query.next()) {
        return QJsonArray();
    }

    const QJsonDocument document = QJsonDocument::fromJson(query.value(0).toString().toUtf8());
    if (!document.isObject()) {
        return QJsonArray();
    }
    const QJsonObject body = document.object().value(QStringLiteral("body")).toObject();
    const QJsonObject node = body.value(QStringLiteral("node")).toObject();
    const QJsonValue roots = node.value(QStringLiteral("browse_roots"));
    return roots.isArray() ? roots.toArray() : QJsonArray();
}

QString FaNodeRegistryService::normalizedPolicyPath(const QString &path) const
{
    QString normalized = path.trimmed();
    if (normalized.isEmpty()) {
        return QString();
    }
    normalized.replace('\\', '/');
    normalized = QDir::cleanPath(normalized);
    if (normalized == QStringLiteral(".") || normalized == QStringLiteral("..") ||
        normalized.startsWith(QStringLiteral("../"))) {
        return QString();
    }
    return normalized;
}

bool FaNodeRegistryService::execPrepared(QSqlQuery *query, const QString &context)
{
    if (!query->exec()) {
        m_strLastError = QStringLiteral("%1 failed: %2").arg(context, query->lastError().text());
        FaLogger::error(m_strLastError);
        return false;
    }
    return true;
}

} // 命名空间 Server
} // 命名空间 FileAuto
