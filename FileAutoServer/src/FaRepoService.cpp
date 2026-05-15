#include "FaRepoService.h"

#include "log/FaLogger.h"

#include <QtCore/QDateTime>
#include <QtCore/QRegExp>
#include <QtCore/QStringList>
#include <QtCore/QVariant>
#include <QtSql/QSqlError>
#include <QtSql/QSqlQuery>

namespace FileAuto {
namespace Server {

namespace {

QString stringValue(const QJsonObject &object, const QString &key, const QString &fallback = QString())
{
    const QString value = object.value(key).toString();
    return value.isEmpty() ? fallback : value;
}

} // 匿名命名空间

FaRepoService::FaRepoService(const FaDatabaseConfig &config, QObject *parent)
    : QObject(parent)
    , m_dbConfig(config)
    , m_strConnectionName(QStringLiteral("FileAutoRepoService"))
{
}

FaRepoService::~FaRepoService()
{
    const QString connectionName = m_strConnectionName;
    if (m_db.isValid()) {
        m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
    }
}

bool FaRepoService::open()
{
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

    FaLogger::info(QStringLiteral("repo database connection ready"));
    return true;
}

QString FaRepoService::lastError() const
{
    return m_strLastError;
}

bool FaRepoService::handleRepoRegister(const Protocol::MessageEnvelope &request,
                                       const QString &boundNodeId,
                                       Protocol::MessageEnvelope *response)
{
    const QString ownerNodeId = stringValue(request.body, QStringLiteral("owner_node_id"), boundNodeId);
    const QString repoName = request.body.value(QStringLiteral("repo_name")).toString();
    const QString sharePath = stringValue(request.body, QStringLiteral("share_path"),
                                          request.body.value(QStringLiteral("local_path")).toString());

    if (ownerNodeId.isEmpty() || ownerNodeId != boundNodeId) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::RepoRegisterRsp),
                                      Protocol::ErrorCode::InvalidSession,
                                      QStringLiteral("owner node must match current session"));
        return true;
    }
    if (repoName.isEmpty() || sharePath.isEmpty()) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::RepoRegisterRsp),
                                      Protocol::ErrorCode::InvalidParam,
                                      QStringLiteral("repo_name and share_path are required"));
        return true;
    }

    const quint64 repoId = createRepoId();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_repo (repo_id, repo_name, owner_node_id, local_path, description, scope_type, scope_value, status) "
        "VALUES (:repo_id, :repo_name, :owner_node_id, :local_path, :description, :scope_type, :scope_value, 1) "
        "ON DUPLICATE KEY UPDATE repo_name=VALUES(repo_name), local_path=VALUES(local_path), description=VALUES(description), "
        "scope_type=VALUES(scope_type), scope_value=VALUES(scope_value), status=1, updated_at=NOW()"));
    query.bindValue(QStringLiteral(":repo_id"), QString::number(repoId));
    query.bindValue(QStringLiteral(":repo_name"), repoName);
    query.bindValue(QStringLiteral(":owner_node_id"), ownerNodeId);
    query.bindValue(QStringLiteral(":local_path"), sharePath);
    query.bindValue(QStringLiteral(":description"), request.body.value(QStringLiteral("description")).toString());
    query.bindValue(QStringLiteral(":scope_type"), stringValue(request.body, QStringLiteral("scope_type"), QStringLiteral("ALL")));
    query.bindValue(QStringLiteral(":scope_value"), stringValue(request.body, QStringLiteral("scope_value"), request.body.value(QStringLiteral("access_scope")).toString()));
    if (!execPrepared(&query, QStringLiteral("register repo"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::RepoRegisterRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    insertRepoAccessLog(repoId, ownerNodeId, QStringLiteral("REGISTER"), request.header.requestId, QString(), Protocol::ErrorCode::Success, QStringLiteral("ok"));

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("repo_id"), QString::number(repoId));
    body.insert(QStringLiteral("repo_status"), QStringLiteral("enabled"));
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::RepoRegisterRsp), body);
    return true;
}

bool FaRepoService::handleRepoDisable(const Protocol::MessageEnvelope &request,
                                      const QString &boundNodeId,
                                      Protocol::MessageEnvelope *response)
{
    const quint64 repoId = request.body.value(QStringLiteral("repo_id")).toVariant().toULongLong();
    if (repoId == 0) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::RepoDisableRsp),
                                      Protocol::ErrorCode::InvalidParam,
                                      QStringLiteral("repo_id is required"));
        return true;
    }

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE ft_repo SET status=0, updated_at=NOW() "
        "WHERE repo_id=:repo_id AND owner_node_id=:owner_node_id"));
    query.bindValue(QStringLiteral(":repo_id"), QString::number(repoId));
    query.bindValue(QStringLiteral(":owner_node_id"), boundNodeId);
    if (!execPrepared(&query, QStringLiteral("disable repo"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::RepoDisableRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    const int result = query.numRowsAffected() > 0 ? Protocol::ErrorCode::Success : Protocol::ErrorCode::RepoNotFound;
    const QString message = result == Protocol::ErrorCode::Success ? QStringLiteral("ok") : QStringLiteral("repo not found");
    insertRepoAccessLog(repoId, boundNodeId, QStringLiteral("DISABLE"), request.header.requestId, QString(), result, message);
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::RepoDisableRsp), Protocol::makeResultBody(result, message));
    return true;
}

bool FaRepoService::handleRepoList(const Protocol::MessageEnvelope &request,
                                   const QString &operatorNodeId,
                                   Protocol::MessageEnvelope *response)
{
    const bool onlyOnline = request.body.value(QStringLiteral("only_online")).toBool(true);
    const QString keyword = request.body.value(QStringLiteral("keyword")).toString();

    QString sql = QStringLiteral(
        "SELECT r.repo_id, r.repo_name, r.owner_node_id, n.display_name AS owner_node_name, "
        "r.local_path, r.status, r.description, r.scope_type, r.scope_value "
        "FROM ft_repo r LEFT JOIN ft_node n ON r.owner_node_id=n.node_id "
        "WHERE r.status=1");
    if (onlyOnline) {
        sql.append(QStringLiteral(" AND n.status=1"));
    }
    if (!keyword.isEmpty()) {
        sql.append(QStringLiteral(" AND r.repo_name LIKE :keyword"));
    }
    sql.append(QStringLiteral(" ORDER BY r.updated_at DESC LIMIT 200"));

    QSqlQuery query(m_db);
    query.prepare(sql);
    if (!keyword.isEmpty()) {
        query.bindValue(QStringLiteral(":keyword"), QStringLiteral("%%1%").arg(keyword));
    }

    QJsonArray repos;
    if (!execPrepared(&query, QStringLiteral("list repos"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::RepoListRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    while (query.next()) {
        if (rowVisibleToNode(query, operatorNodeId)) {
            repos.append(repoRowToJson(query));
        }
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("repos"), repos);
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::RepoListRsp), body);
    return true;
}

bool FaRepoService::findRepo(quint64 repoId, RepoInfo *repoInfo)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT r.repo_id, r.repo_name, r.owner_node_id, n.display_name AS owner_node_name, "
        "r.local_path, r.status, r.description, r.scope_type, r.scope_value "
        "FROM ft_repo r LEFT JOIN ft_node n ON r.owner_node_id=n.node_id "
        "WHERE r.repo_id=:repo_id LIMIT 1"));
    query.bindValue(QStringLiteral(":repo_id"), QString::number(repoId));
    if (!execPrepared(&query, QStringLiteral("find repo"))) {
        return false;
    }
    if (!query.next()) {
        m_strLastError = QStringLiteral("repo not found");
        return false;
    }

    if (repoInfo) {
        repoInfo->repoId = query.value(QStringLiteral("repo_id")).toULongLong();
        repoInfo->repoName = query.value(QStringLiteral("repo_name")).toString();
        repoInfo->ownerNodeId = query.value(QStringLiteral("owner_node_id")).toString();
        repoInfo->ownerNodeName = query.value(QStringLiteral("owner_node_name")).toString();
        repoInfo->sharePath = query.value(QStringLiteral("local_path")).toString();
        repoInfo->repoStatus = query.value(QStringLiteral("status")).toInt() == 1 ? QStringLiteral("enabled") : QStringLiteral("disabled");
        repoInfo->scopeType = query.value(QStringLiteral("scope_type")).toString();
        repoInfo->isPublic = repoInfo->scopeType.compare(QStringLiteral("ALL"), Qt::CaseInsensitive) == 0;
        repoInfo->description = query.value(QStringLiteral("description")).toString();
        repoInfo->accessScope = query.value(QStringLiteral("scope_value")).toString();
    }
    return true;
}

bool FaRepoService::canAccessRepo(const RepoInfo &repoInfo, const QString &operatorNodeId) const
{
    if (operatorNodeId.isEmpty()) {
        return false;
    }
    if (operatorNodeId == repoInfo.ownerNodeId) {
        return true;
    }

    const QString scopeType = repoInfo.scopeType.trimmed().toUpper();
    if (scopeType.isEmpty() ||
        scopeType == QStringLiteral("ALL") ||
        scopeType == QStringLiteral("ALL_ONLINE_NODES")) {
        return true;
    }
    if (scopeType == QStringLiteral("OWNER")) {
        return false;
    }
    if (scopeType == QStringLiteral("TENANT") ||
        scopeType == QStringLiteral("SAME_TENANT")) {
        return repoScopeMatchesNodeField(repoInfo,
                                         operatorNodeId,
                                         QStringLiteral("tenant_code"));
    }
    if (scopeType == QStringLiteral("ROOT_GATEWAY") ||
        scopeType == QStringLiteral("SAME_ROOT_GATEWAY") ||
        scopeType == QStringLiteral("GATEWAY")) {
        return repoScopeMatchesNodeField(repoInfo,
                                         operatorNodeId,
                                         QStringLiteral("root_gateway_id"));
    }
    if (scopeType == QStringLiteral("NODE") ||
        scopeType == QStringLiteral("NODES") ||
        scopeType == QStringLiteral("WHITELIST") ||
        scopeType == QStringLiteral("NODE_WHITELIST")) {
        const QStringList nodeIds = repoInfo.accessScope.split(QRegExp(QStringLiteral("[,;|\\s]+")), QString::SkipEmptyParts);
        for (const QString &nodeId : nodeIds) {
            if (nodeId.compare(operatorNodeId, Qt::CaseInsensitive) == 0) {
                return true;
            }
        }
        return false;
    }
    return false;
}

void FaRepoService::insertRepoAccessLog(quint64 repoId,
                                        const QString &operatorNodeId,
                                        const QString &actionType,
                                        const QString &requestId,
                                        const QString &path,
                                        int resultCode,
                                        const QString &message)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_repo_access_log (repo_id, operator_node_id, access_type, request_id, access_path, result_code, message) "
        "VALUES (:repo_id, :operator_node_id, :access_type, :request_id, :access_path, :result_code, :message)"));
    query.bindValue(QStringLiteral(":repo_id"), QString::number(repoId));
    query.bindValue(QStringLiteral(":operator_node_id"), operatorNodeId);
    query.bindValue(QStringLiteral(":access_type"), actionType);
    query.bindValue(QStringLiteral(":request_id"), requestId);
    query.bindValue(QStringLiteral(":access_path"), path);
    query.bindValue(QStringLiteral(":result_code"), resultCode);
    query.bindValue(QStringLiteral(":message"), message);
    execPrepared(&query, QStringLiteral("insert repo access log"));
}

Protocol::MessageEnvelope FaRepoService::makeResponse(const Protocol::MessageEnvelope &request,
                                                      const QString &rspCmd,
                                                      const QJsonObject &body) const
{
    Protocol::MessageEnvelope response;
    response.header = request.header;
    response.header.msgType = QString::fromLatin1(Protocol::MessageType::Rsp);
    response.header.cmd = rspCmd;
    response.header.fromNodeId = QStringLiteral("cloud");
    response.header.toNodeId = request.header.fromNodeId;
    response.header.timestamp = QDateTime::currentSecsSinceEpoch();
    response.header.needAck = false;
    response.body = body;
    return response;
}

Protocol::MessageEnvelope FaRepoService::makeErrorResponse(const Protocol::MessageEnvelope &request,
                                                           const QString &rspCmd,
                                                           int result,
                                                           const QString &message) const
{
    return makeResponse(request, rspCmd, Protocol::makeResultBody(result, message));
}

bool FaRepoService::execPrepared(QSqlQuery *query, const QString &context)
{
    if (!query->exec()) {
        m_strLastError = QStringLiteral("%1 failed: %2").arg(context, query->lastError().text());
        FaLogger::error(m_strLastError);
        return false;
    }
    return true;
}

bool FaRepoService::rowVisibleToNode(const QSqlQuery &query, const QString &operatorNodeId) const
{
    RepoInfo repoInfo;
    repoInfo.ownerNodeId = query.value(QStringLiteral("owner_node_id")).toString();
    repoInfo.scopeType = query.value(QStringLiteral("scope_type")).toString();
    repoInfo.accessScope = query.value(QStringLiteral("scope_value")).toString();
    return canAccessRepo(repoInfo, operatorNodeId);
}

bool FaRepoService::nodeFieldValue(const QString &nodeId, const QString &fieldName, QString *value) const
{
    if (nodeId.isEmpty() || !value) {
        return false;
    }
    if (fieldName != QStringLiteral("tenant_code") &&
        fieldName != QStringLiteral("root_gateway_id")) {
        return false;
    }

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT %1 FROM ft_node WHERE node_id=:node_id LIMIT 1").arg(fieldName));
    query.bindValue(QStringLiteral(":node_id"), nodeId);
    if (!query.exec() || !query.next()) {
        return false;
    }

    *value = query.value(0).toString().trimmed();
    return !value->isEmpty();
}

bool FaRepoService::repoScopeMatchesNodeField(const RepoInfo &repoInfo,
                                              const QString &operatorNodeId,
                                              const QString &fieldName) const
{
    QString operatorValue;
    if (!nodeFieldValue(operatorNodeId, fieldName, &operatorValue)) {
        return false;
    }

    const QString configuredValue = repoInfo.accessScope.trimmed();
    if (!configuredValue.isEmpty()) {
        const QStringList values = configuredValue.split(QRegExp(QStringLiteral("[,;|\\s]+")), QString::SkipEmptyParts);
        for (const QString &value : values) {
            if (value.compare(operatorValue, Qt::CaseInsensitive) == 0) {
                return true;
            }
        }
        return false;
    }

    QString ownerValue;
    if (!nodeFieldValue(repoInfo.ownerNodeId, fieldName, &ownerValue)) {
        return false;
    }
    return ownerValue.compare(operatorValue, Qt::CaseInsensitive) == 0;
}

QJsonObject FaRepoService::repoRowToJson(const QSqlQuery &query) const
{
    QJsonObject repo;
    repo.insert(QStringLiteral("repo_id"), QString::number(query.value(QStringLiteral("repo_id")).toULongLong()));
    repo.insert(QStringLiteral("repo_name"), query.value(QStringLiteral("repo_name")).toString());
    repo.insert(QStringLiteral("owner_node_id"), query.value(QStringLiteral("owner_node_id")).toString());
    repo.insert(QStringLiteral("owner_node_name"), query.value(QStringLiteral("owner_node_name")).toString());
    repo.insert(QStringLiteral("repo_status"), query.value(QStringLiteral("status")).toInt() == 1 ? QStringLiteral("enabled") : QStringLiteral("disabled"));
    repo.insert(QStringLiteral("scope_type"), query.value(QStringLiteral("scope_type")).toString());
    repo.insert(QStringLiteral("is_public"), query.value(QStringLiteral("scope_type")).toString().compare(QStringLiteral("ALL"), Qt::CaseInsensitive) == 0);
    repo.insert(QStringLiteral("description"), query.value(QStringLiteral("description")).toString());
    repo.insert(QStringLiteral("access_scope"), query.value(QStringLiteral("scope_value")).toString());
    repo.insert(QStringLiteral("share_path"), query.value(QStringLiteral("local_path")).toString());
    return repo;
}

quint64 FaRepoService::createRepoId() const
{
    return static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
}

} // 命名空间 Server
} // 命名空间 FileAuto
