#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtNetwork/QTcpSocket>

#include "protocol/FaBinaryFrameCodec.h"

namespace FileAuto {
namespace Server {

// FaClientConnection：服务端单个 TCP 客户端连接封装，负责混合解析 JSON 行和二进制帧。
class FaClientConnection : public QObject
{
    Q_OBJECT

public:
    // 接管已建立的 socket，并绑定连接生命周期信号。
    explicit FaClientConnection(QTcpSocket *socket, QObject *parent = nullptr);

    // 返回远端显示名，优先包含地址与端口。
    QString peerName() const;
    // 返回远端 IP 地址字符串。
    QString peerAddressString() const;
    // 返回远端端口。
    quint16 peerPort() const;
    // 返回当前连接绑定的节点 ID。
    QString nodeId() const;
    // 返回当前连接绑定的会话 ID。
    QString sessionId() const;
    // 返回当前会话是否支持二进制 ACK。
    bool supportsBinaryAck() const;
    // 绑定注册成功后的节点会话与 ACK 能力。
    void bindNodeSession(const QString &nodeId, const QString &sessionId, bool supportsBinaryAck = true);
    // 发送一行 JSON 协议消息。
    void sendJsonLine(const QByteArray &jsonLine);
    // 发送一个二进制协议帧。
    void sendBinaryFrame(FileAuto::Protocol::FaBinaryFrameCodec::FrameType frameType,
                         const FileAuto::Protocol::MessageEnvelope &envelope,
                         const QByteArray &payload);

signals:
    // 收到完整 JSON 行后发出，交给服务端业务分发。
    void sigJsonLineReceived(FileAuto::Server::FaClientConnection *connection, const QByteArray &line);
    // 收到完整二进制帧后发出，交给服务端业务分发。
    void sigBinaryFrameReceived(FileAuto::Server::FaClientConnection *connection,
                             FileAuto::Protocol::FaBinaryFrameCodec::FrameType frameType,
                             const FileAuto::Protocol::MessageEnvelope &envelope,
                             const QByteArray &payload);
    // socket 断开时发出，通知服务端清理映射和会话状态。
    void sigDisconnected(FileAuto::Server::FaClientConnection *connection);

private slots:
    // 读取 socket 缓冲区并拆分 JSON 行或二进制帧。
    void slotReadyRead();
    // 处理 socket 断开。
    void slotDisconnected();

private:
    // 底层 TCP socket，由本连接对象管理生命周期。
    QTcpSocket *m_pSocket = nullptr;
    // 尚未解析完成的网络接收缓冲。
    QByteArray m_byteBuffer;
    // 当前连接注册绑定的节点 ID。
    QString m_strNodeId;
    // 当前连接注册绑定的会话 ID。
    QString m_strSessionId;
    // 当前连接是否支持二进制 ACK 传输。
    bool m_bSupportsBinaryAck = true;
};

} // 命名空间 Server
} // 命名空间 FileAuto
