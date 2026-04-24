#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtNetwork/QTcpSocket>

namespace FileAuto {
namespace Server {

class FaClientConnection : public QObject
{
    Q_OBJECT

public:
    explicit FaClientConnection(QTcpSocket *socket, QObject *parent = nullptr);

    QString peerName() const;
    QString peerAddressString() const;
    quint16 peerPort() const;
    QString nodeId() const;
    QString sessionId() const;
    void bindNodeSession(const QString &nodeId, const QString &sessionId);
    void sendJsonLine(const QByteArray &jsonLine);

signals:
    void jsonLineReceived(FileAuto::Server::FaClientConnection *connection, const QByteArray &line);
    void disconnected(FileAuto::Server::FaClientConnection *connection);

private slots:
    void onReadyRead();
    void onDisconnected();

private:
    QTcpSocket *m_socket = nullptr;
    QByteArray m_buffer;
    QString m_nodeId;
    QString m_sessionId;
};

} // namespace Server
} // namespace FileAuto
