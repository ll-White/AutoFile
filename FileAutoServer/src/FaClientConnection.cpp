#include "FaClientConnection.h"

#include "log/FaLogger.h"

#include <QtNetwork/QHostAddress>

namespace FileAuto {
namespace Server {

FaClientConnection::FaClientConnection(QTcpSocket *socket, QObject *parent)
    : QObject(parent)
    , m_pSocket(socket)
{
    m_pSocket->setParent(this);
    connect(m_pSocket, &QTcpSocket::readyRead, this, &FaClientConnection::slotReadyRead);
    connect(m_pSocket, &QTcpSocket::disconnected, this, &FaClientConnection::slotDisconnected);
}

QString FaClientConnection::peerName() const
{
    if (!m_pSocket) {
        return QStringLiteral("<null socket>");
    }
    return QStringLiteral("%1:%2").arg(m_pSocket->peerAddress().toString()).arg(m_pSocket->peerPort());
}

QString FaClientConnection::peerAddressString() const
{
    if (!m_pSocket) {
        return QString();
    }
    return m_pSocket->peerAddress().toString();
}

quint16 FaClientConnection::peerPort() const
{
    if (!m_pSocket) {
        return 0;
    }
    return m_pSocket->peerPort();
}

QString FaClientConnection::nodeId() const
{
    return m_strNodeId;
}

QString FaClientConnection::sessionId() const
{
    return m_strSessionId;
}

bool FaClientConnection::supportsBinaryAck() const
{
    return m_bSupportsBinaryAck;
}

void FaClientConnection::bindNodeSession(const QString &nodeId, const QString &sessionId, bool supportsBinaryAck)
{
    m_strNodeId = nodeId;
    m_strSessionId = sessionId;
    m_bSupportsBinaryAck = supportsBinaryAck;
}

void FaClientConnection::sendJsonLine(const QByteArray &jsonLine)
{
    if (!m_pSocket || m_pSocket->state() != QAbstractSocket::ConnectedState) {
        return;
    }

    QByteArray line = jsonLine;
    if (!line.endsWith('\n')) {
        line.append('\n');
    }
    m_pSocket->write(line);
}

void FaClientConnection::sendBinaryFrame(Protocol::FaBinaryFrameCodec::FrameType frameType,
                                         const Protocol::MessageEnvelope &envelope,
                                         const QByteArray &payload)
{
    if (!m_pSocket || m_pSocket->state() != QAbstractSocket::ConnectedState) {
        return;
    }

    m_pSocket->write(Protocol::FaBinaryFrameCodec::encode(frameType, envelope, payload));
}

void FaClientConnection::slotReadyRead()
{
    m_byteBuffer.append(m_pSocket->readAll());

    while (!m_byteBuffer.isEmpty()) {
        if (Protocol::FaBinaryFrameCodec::startsWithMagic(m_byteBuffer)) {
            Protocol::FaBinaryFrameCodec::FrameType frameType;
            Protocol::MessageEnvelope envelope;
            QByteArray payload;
            QString errorMessage;
            const int beforeSize = m_byteBuffer.size();
            if (!Protocol::FaBinaryFrameCodec::tryDecode(&m_byteBuffer,
                                                         &frameType,
                                                         &envelope,
                                                         &payload,
                                                         &errorMessage)) {
                if (!errorMessage.isEmpty()) {
                    FaLogger::warn(QStringLiteral("bad binary frame from %1: %2")
                                       .arg(peerName(), errorMessage));
                    m_byteBuffer.clear();
                }
                break;
            }
            if (m_byteBuffer.size() == beforeSize) {
                break;
            }
            emit sigBinaryFrameReceived(this, frameType, envelope, payload);
            continue;
        }

        const int newlineIndex = m_byteBuffer.indexOf('\n');
        if (newlineIndex < 0) {
            break;
        }
        const QByteArray line = m_byteBuffer.left(newlineIndex).trimmed();
        m_byteBuffer.remove(0, newlineIndex + 1);
        if (!line.isEmpty()) {
            emit sigJsonLineReceived(this, line);
        }
    }
}

void FaClientConnection::slotDisconnected()
{
    FaLogger::info(QStringLiteral("client sigDisconnected: %1").arg(peerName()));
    emit sigDisconnected(this);
}

} // 命名空间 Server
} // 命名空间 FileAuto
