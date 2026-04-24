#include "FaRepoService.h"

#include "log/FaLogger.h"

#include <QtCore/QDateTime>
#include <QtCore/QVariant>
#include <QtSql/QSqlError>
#include <QtSql/QSqlQuery>

namespace FileAuto {
namespace Server {

namespace {

const char kDriverName[] = "QMYSQL";
const char kHostName[] = "127.0.0.1";
const int kPort = 3306;
const char kUserName[] = "root";
const char kPassword[] = "123123";
const char kDatabaseName[] = "FileAuto";

QString stringValue(const QJsonObject &object, const QString &key, const QString &fallback = QString())
{
    const QString value = object.value(key).toString();
    return value.isEmpty() ? fallback : value;
}

} // namespace

FaRepoService::FaRepoService(QObject *parent)
    : QObject(parent)
    , m_connectionName(QStringLiteral("FileAutoRepoService"))
{
}

FaRepoService::~FaRepoService()
{
    const QString connectionName = m_connectionName;
    if (m_database.isValid()) {
        m_database.close();
        m_database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
    }
}

bool FaRepoService::open()
{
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

    FaLogger::info(QStringLiteral("repo database connection ready"));
    return true;
}

QString FaRepoService::lastError() const
{
    return m_lastError;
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
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_repo (repo_id, repo_name, owner_node_id, share_path, description, is_public, access_scope, repo_status, last_seen_online_at) "
        "VALUES (:repo_id, :repo_name, :owner_node_id, :share_path, :description, :is_public, :access_scope, 'enabled', NOW()) "
        "ON DUPLICATE KEY UPDATE repo_name=VALUES(repo_name), share_path=VALUES(share_path), description=VALUES(description), "
        "is_public=VALUES(is_public), access_scope=VALUES(access_scope), repo_status='enabled', last_seen_online_at=NOW(), updated_at=NOW()"));
    query.bindValue(QStringLiteral(":repo_id"), QVariant::fromValue<qulonglong>(repoId));
    query.bindValue(QStringLiteral(":repo_name"), repoName);
    query.bindValue(QStringLiteral(":owner_node_id"), ownerNodeId);
    query.bindValue(QStringLiteral(":share_path"), sharePath);
    query.bindValue(QStringLiteral(":description"), request.body.value(QStringLiteral("description")).toString());
    query.bindValue(QStringLiteral(":is_public"), request.body.value(QStringLiteral("is_public")).toBool(true) ? 1 : 0);
    query.bindValue(QStringLiteral(":access_scope"), stringValue(request.body, QStringLiteral("access_scope"), QStringLiteral("all_online_nodes")));
    if (!execPrepared(&query, QStringLiteral("register repo"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::RepoRegisterRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_lastError);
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

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE ft_repo SET repo_status='disabled', updated_at=NOW() "
        "WHERE repo_id=:repo_id AND owner_node_id=:owner_node_id"));
    query.bindValue(QStringLiteral(":repo_id"), QVariant::fromValue<qulonglong>(repoId));
    query.bindValue(QStringLiteral(":owner_node_id"), boundNodeId);
    if (!execPrepared(&query, QStringLiteral("disable repo"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::RepoDisableRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_lastError);
        return true;
    }

    const int result = query.numRowsAffected() > 0 ? Protocol::ErrorCode::Success : Protocol::ErrorCode::RepoNotFound;
    const QString message = result == Protocol::ErrorCode::Success ? QStringLiteral("ok") : QStringLiteral("repo not found");
    insertRepoAccessLog(repoId, boundNodeId, QStringLiteral("DISABLE"), request.header.requestId, QString(), result, message);
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::RepoDisableRsp), Protocol::makeResultBody(result, message));
    return true;
}

bool FaRepoService::handleRepoList(const Protocol::MessageEnvelope &request,
                                   Protocol::MessageEnvelope *response)
{
    const bool onlyOnline = request.body.value(QStringLiteral("only_online")).toBool(true);
    const QString keyword = request.body.value(QStringLiteral("keyword")).toString();

    QString sql = QStringLiteral(
        "SELECT r.repo_id, r.repo_name, r.owner_node_id, n.node_name AS owner_node_name, "
        "r.share_path, r.repo_status, r.is_public, r.description, r.access_scope "
        "FROM ft_repo r LEFT JOIN ft_node n ON r.owner_node_id=n.node_id "
        "WHERE r.repo_status='enabled'");
    if (onlyOnline) {
        sql.append(QStringLiteral(" AND n.node_status='online'"));
    }
    if (!keyword.isEmpty()) {
        sql.append(QStringLiteral(" AND r.repo_name LIKE :keyword"));
    }
    sql.append(QStringLiteral(" ORDER BY r.updated_at DESC LIMIT 200"));

    QSqlQuery query(m_database);
    query.prepare(sql);
    if (!keyword.isEmpty()) {
        query.bindValue(QStringLiteral(":keyword"), QStringLiteral("%%1%").arg(keyword));
    }

    QJsonArray repos;
    if (!execPrepared(&query, QStringLiteral("list repos"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::RepoListRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_lastError);
        return true;
    }

    while (query.next()) {
        repos.append(repoRowToJson(query));
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("repos"), repos);
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::RepoListRsp), body);
    return true;
}

bool FaRepoService::findRepo(quint64 repoId, RepoInfo *repoInfo)
{
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT r.repo_id, r.repo_name, r.owner_node_id, n.node_name AS owner_node_name, "
        "r.share_path, r.repo_status, r.is_public, r.description, r.access_scope "
        "FROM ft_repo r LEFT JOIN ft_node n ON r.owner_node_id=n.node_id "
        "WHERE r.repo_id=:repo_id LIMIT 1"));
    query.bindValue(QStringLiteral(":repo_id"), QVariant::fromValue<qulonglong>(repoId));
    if (!execPrepared(&query, QStringLiteral("find repo"))) {
        return false;
    }
    if (!query.next()) {
        m_lastError = QStringLiteral("repo not found");
        return false;
    }

    if (repoInfo) {
        repoInfo->repoId = query.value(QStringLiteral("repo_id")).toULongLong();
        repoInfo->repoName = query.value(QStringLiteral("repo_name")).toString();
        repoInfo->ownerNodeId = query.value(QStringLiteral("owner_node_id")).toString();
        repoInfo->ownerNodeName = query.value(QStringLiteral("owner_node_name")).toString();
        repoInfo->sharePath = query.value(QStringLiteral("share_path")).toString();
        repoInfo->repoStatus = query.value(QStringLiteral("repo_status")).toString();
        repoInfo->isPublic = query.value(QStringLiteral("is_public")).toInt() != 0;
        repoInfo->description = query.value(QStringLiteral("description")).toString();
        repoInfo->accessScope = query.value(QStringLiteral("access_scope")).toString();
    }
    return true;
}

void FaRepoService::insertRepoAccessLog(quint64 repoId,
                                        const QString &operatorNodeId,
                                        const QString &actionType,
                                        const QString &requestId,
                                        const QString &path,
                                        int resultCode,
                                        const QString &message)
{
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_repo_access_log (repo_id, operator_node_id, action_type, request_id, path, result_code, message) "
        "VALUES (:repo_id, :operator_node_id, :action_type, :request_id, :path, :result_code, :message)"));
    query.bindValue(QStringLiteral(":repo_id"), QVariant::fromValue<qulonglong>(repoId));
    query.bindValue(QStringLiteral(":operator_node_id"), operatorNodeId);
    query.bindValue(QStringLiteral(":action_type"), actionType);
    query.bindValue(QStringLiteral(":request_id"), requestId);
    query.bindValue(QStringLiteral(":path"), path);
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
        m_lastError = QStringLiteral("%1 failed: %2").arg(context, query->lastError().text());
        FaLogger::error(m_lastError);
        return false;
    }
    return true;
}

QJsonObject FaRepoService::repoRowToJson(const QSqlQuery &query) const
{
    QJsonObject repo;
    repo.insert(QStringLiteral("repo_id"), QString::number(query.value(QStringLiteral("repo_id")).toULongLong()));
    repo.insert(QStringLiteral("repo_name"), query.value(QStringLiteral("repo_name")).toString());
    repo.insert(QStringLiteral("owner_node_id"), query.value(QStringLiteral("owner_node_id")).toString());
    repo.insert(QStringLiteral("owner_node_name"), query.value(QStringLiteral("owner_node_name")).toString());
    repo.insert(QStringLiteral("repo_status"), query.value(QStringLiteral("repo_status")).toString());
    repo.insert(QStringLiteral("is_public"), query.value(QStringLiteral("is_public")).toInt() != 0);
    repo.insert(QStringLiteral("description"), query.value(QStringLiteral("description")).toString());
    repo.insert(QStringLiteral("access_scope"), query.value(QStringLiteral("access_scope")).toString());
    return repo;
}

quint64 FaRepoService::createRepoId() const
{
    return static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
}

} // namespace Server
} // namespace FileAuto
