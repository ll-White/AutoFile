#pragma once

#include "protocol/FaProtocolTypes.h"

#include <QtCore/QJsonArray>
#include <QtCore/QObject>
#include <QtSql/QSqlDatabase>

namespace FileAuto {
namespace Server {

class FaRepoService : public QObject
{
    Q_OBJECT

public:
    struct RepoInfo
    {
        quint64 repoId = 0;
        QString repoName;
        QString ownerNodeId;
        QString ownerNodeName;
        QString sharePath;
        QString repoStatus;
        bool isPublic = true;
        QString description;
        QString accessScope;
    };

    explicit FaRepoService(QObject *parent = nullptr);
    ~FaRepoService();

    bool open();
    QString lastError() const;

    bool handleRepoRegister(const Protocol::MessageEnvelope &request,
                            const QString &boundNodeId,
                            Protocol::MessageEnvelope *response);
    bool handleRepoDisable(const Protocol::MessageEnvelope &request,
                           const QString &boundNodeId,
                           Protocol::MessageEnvelope *response);
    bool handleRepoList(const Protocol::MessageEnvelope &request,
                        Protocol::MessageEnvelope *response);

    bool findRepo(quint64 repoId, RepoInfo *repoInfo);
    void insertRepoAccessLog(quint64 repoId,
                             const QString &operatorNodeId,
                             const QString &actionType,
                             const QString &requestId,
                             const QString &path,
                             int resultCode,
                             const QString &message);

    Protocol::MessageEnvelope makeResponse(const Protocol::MessageEnvelope &request,
                                           const QString &rspCmd,
                                           const QJsonObject &body) const;
    Protocol::MessageEnvelope makeErrorResponse(const Protocol::MessageEnvelope &request,
                                                const QString &rspCmd,
                                                int result,
                                                const QString &message) const;

private:
    bool execPrepared(QSqlQuery *query, const QString &context);
    QJsonObject repoRowToJson(const QSqlQuery &query) const;
    quint64 createRepoId() const;

    QSqlDatabase m_database;
    QString m_connectionName;
    QString m_lastError;
};

} // namespace Server
} // namespace FileAuto
