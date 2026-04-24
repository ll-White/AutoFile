#pragma once

#include "protocol/FaProtocolTypes.h"

#include <QtCore/QJsonArray>
#include <QtCore/QObject>
#include <QtSql/QSqlDatabase>

namespace FileAuto {
namespace Server {

class FaNodeRegistryService : public QObject
{
    Q_OBJECT

public:
    explicit FaNodeRegistryService(QObject *parent = nullptr);
    ~FaNodeRegistryService();

    bool open();
    QString lastError() const;

    bool handleRegister(const Protocol::MessageEnvelope &request,
                        const QString &remoteIp,
                        quint16 remotePort,
                        Protocol::MessageEnvelope *response,
                        QString *registeredNodeId,
                        QString *registeredSessionId);

    bool handleHeartbeat(const Protocol::MessageEnvelope &request,
                         const QString &boundNodeId,
                         const QString &boundSessionId,
                         Protocol::MessageEnvelope *response);

    bool handleOnlineNodeList(const Protocol::MessageEnvelope &request,
                              Protocol::MessageEnvelope *response);

    bool handleNodeTree(const Protocol::MessageEnvelope &request,
                        Protocol::MessageEnvelope *response);

    void markOffline(const QString &nodeId, const QString &sessionId, const QString &reason);
    void markHeartbeatTimeouts(int timeoutSeconds);

    void insertBrowseLog(const QString &requestId,
                         const QString &operatorNodeId,
                         const QString &targetNodeId,
                         const QString &browseCmd,
                         const QString &path,
                         int resultCode,
                         const QString &message);
    void insertCommandLog(const Protocol::MessageEnvelope &request,
                          int resultCode,
                          const QString &message);

    Protocol::MessageEnvelope makeErrorResponse(const Protocol::MessageEnvelope &request,
                                                const QString &rspCmd,
                                                int result,
                                                const QString &message) const;

private:
    Protocol::MessageEnvelope makeResponse(const Protocol::MessageEnvelope &request,
                                           const QString &rspCmd,
                                           const QJsonObject &body) const;
    bool upsertNode(const QJsonObject &node);
    bool upsertChildNodes(const QString &parentNodeId, const QJsonArray &children);
    bool upsertChildNode(const QString &parentNodeId, const QJsonObject &child);
    bool insertSession(const QString &sessionId,
                       const QJsonObject &node,
                       const QString &remoteIp,
                       quint16 remotePort);
    bool insertHeartbeatLog(const Protocol::MessageEnvelope &request, const QString &nodeId, const QString &sessionId);
    QJsonArray queryOnlineNodes(const QJsonObject &filter, int *total);
    QJsonArray queryTreeNodes(bool includeOffline, int *total);
    bool validateToken(const QJsonObject &auth) const;
    QString jsonArrayToCompactString(const QJsonArray &array) const;
    QJsonArray compactStringToJsonArray(const QString &jsonText) const;
    bool execPrepared(QSqlQuery *query, const QString &context);

    QSqlDatabase m_database;
    QString m_connectionName;
    QString m_lastError;
};

} // namespace Server
} // namespace FileAuto
