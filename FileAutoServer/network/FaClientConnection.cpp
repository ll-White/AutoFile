#include "FaClientConnection.h"

#include "log/FaLogger.h"

#include <QtNetwork/QHostAddress>

namespace FileAuto {
namespace Server {

FaClientConnection::FaClientConnection(QTcpSocket *socket, QObject *parent)
    : QObject(parent)
    , m_socket(socket)
{
    m_socket->setParent(this);
    connect(m_socket, &QTcpSocket::readyRead, this, &FaClientConnection::onReadyRead);
    connect(m_socket, &QTcpSocket::disconnected, this, &FaClientConnection::onDisconnected);
}

QString FaClientConnection::peerName() const
{
    if (!m_socket) {
        return QStringLiteral("<null socket>");
    }
    return QStringLiteral("%1:%2").arg(m_socket->peerAddress().toString()).arg(m_socket->peerPort());
}

QString FaClientConnection::peerAddressString() const
{
    if (!m_socket) {
        return QString();
    }
    return m_socket->peerAddress().toString();
}

quint16 FaClientConnection::peerPort() const
{
    if (!m_socket) {
        return 0;
    }
    return m_socket->peerPort();
}

QString FaClientConnection::nodeId() const
{
    return m_nodeId;
}

QString FaClientConnection::sessionId() const
{
    return m_sessionId;
}

void FaClientConnection::bindNodeSession(const QString &nodeId, const QString &sessionId)
{
    m_nodeId = nodeId;
    m_sessionId = sessionId;
}

void FaClientConnection::sendJsonLine(const QByteArray &jsonLine)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }

    QByteArray line = jsonLine;
    if (!line.endsWith('\n')) {
        line.append('\n');
    }
    m_socket->write(line);
}

void FaClientConnection::onReadyRead()
{
    m_buffer.append(m_socket->readAll());

    int newlineIndex = -1;
    while ((newlineIndex = m_buffer.indexOf('\n')) >= 0) {
        const QByteArray line = m_buffer.left(newlineIndex).trimmed();
        m_buffer.remove(0, newlineIndex + 1);
        if (!line.isEmpty()) {
            emit jsonLineReceived(this, line);
        }
    }
}

void FaClientConnection::onDisconnected()
{
    FaLogger::info(QStringLiteral("client disconnected: %1").arg(peerName()));
    emit disconnected(this);
}

} // namespace Server
} // namespace FileAuto
