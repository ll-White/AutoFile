#include "FaNodeRegistryService.h"

#include "log/FaLogger.h"

#include <QtCore/QDateTime>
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

const char kDriverName[] = "QMYSQL";
const char kHostName[] = "127.0.0.1";
const int kPort = 3306;
const char kUserName[] = "root";
const char kPassword[] = "123123";
const char kDatabaseName[] = "FileAuto";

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

} // namespace

FaNodeRegistryService::FaNodeRegistryService(QObject *parent)
    : QObject(parent)
    , m_connectionName(QStringLiteral("FileAutoNodeRegistry"))
{
}

FaNodeRegistryService::~FaNodeRegistryService()
{
    const QString connectionName = m_connectionName;
    if (m_database.isValid()) {
        m_database.close();
        m_database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
    }
}

bool FaNodeRegistryService::open()
{
    m_lastError.clear();
    m_database = QSqlDatabase::addDatabase(QString::fromLatin1(kDriverName), m_connectionName);
    m_database.setHostName(QString::fromLatin1(kHostName));
    m_database.setPort(kPort);
    m_database.setDatabaseName(QString::fromLatin1(kDatabaseName));
    m_database.setUserName(QString::fromLatin1(kUserName));
    m_database.setPassword(QString::fromLatin1(kPassword));

    if (!m_database.open()) {
        m_lastError = m_database.lastError().text();
        return false;
    }

    FaLogger::info(QStringLiteral("node registry database connection ready"));
    return true;
}

QString FaNodeRegistryService::lastError() const
{
    return m_lastError;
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
                                      m_lastError);
        return true;
    }

    const QString sessionId = QStringLiteral("sess_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!insertSession(sessionId, node, remoteIp, remotePort)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeRegisterRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_lastError);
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

    QSqlQuery updateNode(m_database);
    updateNode.prepare(QStringLiteral(
        "UPDATE ft_node "
        "SET node_status='online', last_heartbeat_at=NOW(), last_online_at=NOW(), updated_at=NOW() "
        "WHERE node_id=:node_id"));
    updateNode.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!execPrepared(&updateNode, QStringLiteral("update heartbeat node"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeHeartbeatRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_lastError);
        return true;
    }

    QSqlQuery updateSession(m_database);
    updateSession.prepare(QStringLiteral(
        "UPDATE ft_node_session SET last_active_at=NOW() "
        "WHERE session_id=:session_id AND node_id=:node_id AND session_status='active'"));
    updateSession.bindValue(QStringLiteral(":session_id"), sessionId);
    updateSession.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!execPrepared(&updateSession, QStringLiteral("update heartbeat session"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeHeartbeatRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_lastError);
        return true;
    }

    if (!insertHeartbeatLog(request, nodeId, sessionId)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeHeartbeatRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_lastError);
        return true;
    }

    const QJsonArray children = valueArray(request.body, QStringLiteral("children"));
    if (!upsertChildNodes(nodeId, children)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::NodeHeartbeatRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_lastError);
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

    QSqlQuery closeSession(m_database);
    closeSession.prepare(QStringLiteral(
        "UPDATE ft_node_session "
        "SET session_status='closed', disconnect_time=NOW(), close_reason=:reason "
        "WHERE session_id=:session_id"));
    closeSession.bindValue(QStringLiteral(":reason"), reason);
    closeSession.bindValue(QStringLiteral(":session_id"), sessionId);
    execPrepared(&closeSession, QStringLiteral("close session"));

    QSqlQuery activeCount(m_database);
    activeCount.prepare(QStringLiteral(
        "SELECT COUNT(*) FROM ft_node_session "
        "WHERE node_id=:node_id AND session_status='active'"));
    activeCount.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!execPrepared(&activeCount, QStringLiteral("count active sessions"))) {
        return;
    }

    int count = 0;
    if (activeCount.next()) {
        count = activeCount.value(0).toInt();
    }

    if (count == 0) {
        QSqlQuery updateNode(m_database);
        updateNode.prepare(QStringLiteral(
            "UPDATE ft_node SET node_status='offline', updated_at=NOW() "
            "WHERE node_id=:node_id OR parent_node_id=:node_id OR root_gateway_id=:node_id"));
        updateNode.bindValue(QStringLiteral(":node_id"), nodeId);
        execPrepared(&updateNode, QStringLiteral("mark node offline"));
    }
}

void FaNodeRegistryService::markHeartbeatTimeouts(int timeoutSeconds)
{
    QSqlQuery timeoutSessions(m_database);
    timeoutSessions.prepare(QStringLiteral(
        "SELECT session_id, node_id FROM ft_node_session "
        "WHERE session_status='active' AND last_active_at < DATE_SUB(NOW(), INTERVAL %1 SECOND)")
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
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_browse_log (request_id, operator_node_id, target_node_id, browse_cmd, path, result_code, message) "
        "VALUES (:request_id, :operator_node_id, :target_node_id, :browse_cmd, :path, :result_code, :message)"));
    query.bindValue(QStringLiteral(":request_id"), requestId);
    query.bindValue(QStringLiteral(":operator_node_id"), operatorNodeId);
    query.bindValue(QStringLiteral(":target_node_id"), targetNodeId);
    query.bindValue(QStringLiteral(":browse_cmd"), browseCmd);
    query.bindValue(QStringLiteral(":path"), path);
    query.bindValue(QStringLiteral(":result_code"), resultCode);
    query.bindValue(QStringLiteral(":message"), message);
    execPrepared(&query, QStringLiteral("insert browse log"));
}

void FaNodeRegistryService::insertCommandLog(const Protocol::MessageEnvelope &request,
                                             int resultCode,
                                             const QString &message)
{
    const QString requestJson = QString::fromUtf8(QJsonDocument(Protocol::envelopeToJson(request)).toJson(QJsonDocument::Compact));
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_command_log (request_id, session_id, from_node_id, to_node_id, cmd, route_path, result_code, message, request_json) "
        "VALUES (:request_id, :session_id, :from_node_id, :to_node_id, :cmd, :route_path, :result_code, :message, :request_json)"));
    query.bindValue(QStringLiteral(":request_id"), request.header.requestId);
    query.bindValue(QStringLiteral(":session_id"), request.header.sessionId);
    query.bindValue(QStringLiteral(":from_node_id"), request.header.fromNodeId);
    query.bindValue(QStringLiteral(":to_node_id"), request.header.toNodeId);
    query.bindValue(QStringLiteral(":cmd"), request.header.cmd);
    query.bindValue(QStringLiteral(":route_path"), request.header.routePath.join(QStringLiteral("/")));
    query.bindValue(QStringLiteral(":result_code"), resultCode);
    query.bindValue(QStringLiteral(":message"), message);
    query.bindValue(QStringLiteral(":request_json"), requestJson);
    execPrepared(&query, QStringLiteral("insert command log"));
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

    QSqlQuery closeOldSessions(m_database);
    closeOldSessions.prepare(QStringLiteral(
        "UPDATE ft_node_session SET session_status='closed', disconnect_time=NOW(), close_reason='replaced by new session' "
        "WHERE node_id=:node_id AND session_status='active'"));
    closeOldSessions.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!execPrepared(&closeOldSessions, QStringLiteral("close old sessions"))) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_node ("
        "node_id, node_name, node_type, parent_node_id, root_gateway_id, route_path, "
        "os_type, client_version, lan_ip, wan_ip, listen_port, capability_json, node_status, "
        "last_heartbeat_at, last_online_at"
        ") VALUES ("
        ":node_id, :node_name, :node_type, :parent_node_id, :root_gateway_id, :route_path, "
        ":os_type, :client_version, :lan_ip, :wan_ip, :listen_port, :capability_json, 'online', "
        "NOW(), NOW()"
        ") ON DUPLICATE KEY UPDATE "
        "node_name=VALUES(node_name), node_type=VALUES(node_type), parent_node_id=VALUES(parent_node_id), "
        "root_gateway_id=VALUES(root_gateway_id), route_path=VALUES(route_path), os_type=VALUES(os_type), "
        "client_version=VALUES(client_version), lan_ip=VALUES(lan_ip), wan_ip=VALUES(wan_ip), "
        "listen_port=VALUES(listen_port), capability_json=VALUES(capability_json), node_status='online', "
        "last_heartbeat_at=NOW(), last_online_at=NOW(), updated_at=NOW()"));
    query.bindValue(QStringLiteral(":node_id"), nodeId);
    query.bindValue(QStringLiteral(":node_name"), node.value(QStringLiteral("node_name")).toString());
    query.bindValue(QStringLiteral(":node_type"), valueString(node, QStringLiteral("node_type"), QStringLiteral("edge")));
    query.bindValue(QStringLiteral(":parent_node_id"), parentNodeId);
    query.bindValue(QStringLiteral(":root_gateway_id"), rootGatewayId);
    query.bindValue(QStringLiteral(":route_path"), routePath);
    query.bindValue(QStringLiteral(":os_type"), node.value(QStringLiteral("os_type")).toString());
    query.bindValue(QStringLiteral(":client_version"), node.value(QStringLiteral("client_version")).toString());
    query.bindValue(QStringLiteral(":lan_ip"), node.value(QStringLiteral("lan_ip")).toString());
    query.bindValue(QStringLiteral(":wan_ip"), node.value(QStringLiteral("wan_ip")).toString());
    query.bindValue(QStringLiteral(":listen_port"), node.value(QStringLiteral("listen_port")).toInt());
    query.bindValue(QStringLiteral(":capability_json"), jsonArrayToCompactString(capabilities));
    return execPrepared(&query, QStringLiteral("upsert node"));
}

bool FaNodeRegistryService::upsertChildNodes(const QString &parentNodeId, const QJsonArray &children)
{
    for (const QJsonValue &value : children) {
        if (!value.isObject()) {
            m_lastError = QStringLiteral("child node summary is not object");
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
        m_lastError = QStringLiteral("child node_id is required");
        return false;
    }

    QSqlQuery parentQuery(m_database);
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

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_node ("
        "node_id, node_name, node_type, parent_node_id, root_gateway_id, route_path, "
        "os_type, client_version, lan_ip, wan_ip, listen_port, capability_json, node_status, "
        "last_heartbeat_at, last_online_at"
        ") VALUES ("
        ":node_id, :node_name, 'sub', :parent_node_id, :root_gateway_id, :route_path, "
        ":os_type, :client_version, :lan_ip, :wan_ip, :listen_port, :capability_json, :node_status, "
        "NOW(), NOW()"
        ") ON DUPLICATE KEY UPDATE "
        "node_name=VALUES(node_name), node_type='sub', parent_node_id=VALUES(parent_node_id), "
        "root_gateway_id=VALUES(root_gateway_id), route_path=VALUES(route_path), os_type=VALUES(os_type), "
        "client_version=VALUES(client_version), lan_ip=VALUES(lan_ip), wan_ip=VALUES(wan_ip), "
        "listen_port=VALUES(listen_port), capability_json=VALUES(capability_json), node_status=VALUES(node_status), "
        "last_heartbeat_at=NOW(), last_online_at=IF(VALUES(node_status)='online', NOW(), last_online_at), updated_at=NOW()"));
    query.bindValue(QStringLiteral(":node_id"), childNodeId);
    query.bindValue(QStringLiteral(":node_name"), valueString(child, QStringLiteral("node_name"), childNodeId));
    query.bindValue(QStringLiteral(":parent_node_id"), parentNodeId);
    query.bindValue(QStringLiteral(":root_gateway_id"), rootGatewayId);
    query.bindValue(QStringLiteral(":route_path"), routePath);
    query.bindValue(QStringLiteral(":os_type"), child.value(QStringLiteral("os_type")).toString());
    query.bindValue(QStringLiteral(":client_version"), child.value(QStringLiteral("client_version")).toString());
    query.bindValue(QStringLiteral(":lan_ip"), child.value(QStringLiteral("lan_ip")).toString());
    query.bindValue(QStringLiteral(":wan_ip"), child.value(QStringLiteral("wan_ip")).toString());
    query.bindValue(QStringLiteral(":listen_port"), child.value(QStringLiteral("listen_port")).toInt());
    query.bindValue(QStringLiteral(":capability_json"), jsonArrayToCompactString(capabilities));
    query.bindValue(QStringLiteral(":node_status"), status);
    return execPrepared(&query, QStringLiteral("upsert child node"));
}

bool FaNodeRegistryService::insertSession(const QString &sessionId,
                                          const QJsonObject &node,
                                          const QString &remoteIp,
                                          quint16 remotePort)
{
    const QString nodeId = node.value(QStringLiteral("node_id")).toString();
    const QString parentNodeId = valueString(node, QStringLiteral("parent_node_id"), QStringLiteral("cloud"));
    const QString rootGatewayId = valueString(node, QStringLiteral("root_gateway_id"), nodeId);

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_node_session ("
        "session_id, node_id, parent_node_id, root_gateway_id, remote_ip, remote_port, "
        "local_ip, local_port, login_time, last_active_at, session_status, auth_type, auth_result"
        ") VALUES ("
        ":session_id, :node_id, :parent_node_id, :root_gateway_id, :remote_ip, :remote_port, "
        "'0.0.0.0', 29300, NOW(), NOW(), 'active', 'token', 1"
        ")"));
    query.bindValue(QStringLiteral(":session_id"), sessionId);
    query.bindValue(QStringLiteral(":node_id"), nodeId);
    query.bindValue(QStringLiteral(":parent_node_id"), parentNodeId);
    query.bindValue(QStringLiteral(":root_gateway_id"), rootGatewayId);
    query.bindValue(QStringLiteral(":remote_ip"), remoteIp);
    query.bindValue(QStringLiteral(":remote_port"), remotePort);
    return execPrepared(&query, QStringLiteral("insert node session"));
}

bool FaNodeRegistryService::insertHeartbeatLog(const Protocol::MessageEnvelope &request,
                                               const QString &nodeId,
                                               const QString &sessionId)
{
    const QJsonObject load = request.body.value(QStringLiteral("load")).toObject();
    const QJsonArray children = valueArray(request.body, QStringLiteral("children"));
    const QString rawJson = QString::fromUtf8(QJsonDocument(Protocol::envelopeToJson(request)).toJson(QJsonDocument::Compact));

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_node_heartbeat_log ("
        "node_id, session_id, heartbeat_time, cpu_usage, memory_usage, disk_free_mb, "
        "uploading_tasks, downloading_tasks, child_count, raw_json"
        ") VALUES ("
        ":node_id, :session_id, NOW(), :cpu_usage, :memory_usage, :disk_free_mb, "
        ":uploading_tasks, :downloading_tasks, :child_count, :raw_json"
        ")"));
    query.bindValue(QStringLiteral(":node_id"), nodeId);
    query.bindValue(QStringLiteral(":session_id"), sessionId);
    query.bindValue(QStringLiteral(":cpu_usage"), load.value(QStringLiteral("cpu")).toDouble());
    query.bindValue(QStringLiteral(":memory_usage"), load.value(QStringLiteral("memory")).toDouble());
    query.bindValue(QStringLiteral(":disk_free_mb"), static_cast<qlonglong>(load.value(QStringLiteral("disk_free_mb")).toDouble()));
    query.bindValue(QStringLiteral(":uploading_tasks"), load.value(QStringLiteral("uploading_tasks")).toInt());
    query.bindValue(QStringLiteral(":downloading_tasks"), load.value(QStringLiteral("downloading_tasks")).toInt());
    query.bindValue(QStringLiteral(":child_count"), children.size());
    query.bindValue(QStringLiteral(":raw_json"), rawJson);
    return execPrepared(&query, QStringLiteral("insert heartbeat log"));
}

QJsonArray FaNodeRegistryService::queryOnlineNodes(const QJsonObject &filter, int *total)
{
    const bool onlyOnline = filter.value(QStringLiteral("only_online")).toBool(true);
    const QString nodeNameLike = filter.value(QStringLiteral("node_name_like")).toString();

    QString sql = QStringLiteral(
        "SELECT node_id, node_name, node_type, parent_node_id, root_gateway_id, route_path, "
        "node_status, capability_json FROM ft_node WHERE 1=1");
    if (onlyOnline) {
        sql.append(QStringLiteral(" AND node_status='online'"));
    }
    if (!nodeNameLike.isEmpty()) {
        sql.append(QStringLiteral(" AND node_name LIKE :node_name_like"));
    }
    sql.append(QStringLiteral(" ORDER BY node_type, node_name LIMIT 200"));

    QSqlQuery query(m_database);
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
        m_lastError = QStringLiteral("query online nodes failed: %1").arg(query.lastError().text());
        FaLogger::error(m_lastError);
        if (total) {
            *total = 0;
        }
        return nodes;
    }

    while (query.next()) {
        QJsonObject node;
        node.insert(QStringLiteral("node_id"), query.value(QStringLiteral("node_id")).toString());
        node.insert(QStringLiteral("node_name"), query.value(QStringLiteral("node_name")).toString());
        node.insert(QStringLiteral("node_type"), query.value(QStringLiteral("node_type")).toString());
        node.insert(QStringLiteral("parent_node_id"), query.value(QStringLiteral("parent_node_id")).toString());
        node.insert(QStringLiteral("root_gateway_id"), query.value(QStringLiteral("root_gateway_id")).toString());
        node.insert(QStringLiteral("route_path"), query.value(QStringLiteral("route_path")).toString());
        node.insert(QStringLiteral("status"), query.value(QStringLiteral("node_status")).toString());
        node.insert(QStringLiteral("capabilities"), compactStringToJsonArray(query.value(QStringLiteral("capability_json")).toString()));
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
        "SELECT node_id, node_name, node_type, parent_node_id, root_gateway_id, route_path, "
        "node_status, capability_json FROM ft_node");
    if (!includeOffline) {
        sql.append(QStringLiteral(" WHERE node_status='online'"));
    }
    sql.append(QStringLiteral(" ORDER BY route_path, node_id"));

    QSqlQuery query(m_database);
    QJsonArray nodes;
    if (!query.exec(sql)) {
        m_lastError = QStringLiteral("query node tree failed: %1").arg(query.lastError().text());
        FaLogger::error(m_lastError);
        if (total) {
            *total = 0;
        }
        return nodes;
    }

    while (query.next()) {
        QJsonObject node;
        node.insert(QStringLiteral("node_id"), query.value(QStringLiteral("node_id")).toString());
        node.insert(QStringLiteral("node_name"), query.value(QStringLiteral("node_name")).toString());
        node.insert(QStringLiteral("node_type"), query.value(QStringLiteral("node_type")).toString());
        node.insert(QStringLiteral("parent_node_id"), query.value(QStringLiteral("parent_node_id")).toString());
        node.insert(QStringLiteral("root_gateway_id"), query.value(QStringLiteral("root_gateway_id")).toString());
        node.insert(QStringLiteral("route_path"), query.value(QStringLiteral("route_path")).toString());
        node.insert(QStringLiteral("status"), query.value(QStringLiteral("node_status")).toString());
        node.insert(QStringLiteral("capabilities"), compactStringToJsonArray(query.value(QStringLiteral("capability_json")).toString()));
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
    return token == QStringLiteral("pre_shared_token") ||
           token == QStringLiteral("pre_shared_token_or_temp_token");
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

bool FaNodeRegistryService::execPrepared(QSqlQuery *query, const QString &context)
{
    if (!query->exec()) {
        m_lastError = QStringLiteral("%1 failed: %2").arg(context, query->lastError().text());
        FaLogger::error(m_lastError);
        return false;
    }
    return true;
}

} // namespace Server
} // namespace FileAuto
