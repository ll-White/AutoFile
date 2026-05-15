#include "FaConnectionBar.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>

namespace FileAuto {
namespace Client {

FaConnectionBar::FaConnectionBar(QWidget *parent)
    : QGroupBox(QStringLiteral("连接"), parent)
{
    buildUi();
}

void FaConnectionBar::buildUi()
{
    auto *layout = new QGridLayout(this);

    m_pHostEdit = new QLineEdit(QStringLiteral("127.0.0.1"), this);
    m_pHostEdit->setPlaceholderText(QStringLiteral("服务端地址"));
    m_pPortSpin = new QSpinBox(this);
    m_pPortSpin->setRange(1, 65535);
    m_pPortSpin->setValue(29300);
    m_pPortSpin->setFixedWidth(80);
    m_pNodeIdEdit = new QLineEdit(this);
    m_pNodeIdEdit->setPlaceholderText(QStringLiteral("节点ID（留空自动生成）"));
    m_pTargetNodeEdit = new QLineEdit(this);
    m_pTargetNodeEdit->setPlaceholderText(QStringLiteral("目标节点ID"));

    m_pConnectButton = new QPushButton(QStringLiteral("连接"), this);
    m_pConnectButton->setFixedWidth(80);
    connect(m_pConnectButton, &QPushButton::clicked, this, &FaConnectionBar::slotConnectDisconnectClicked);

    m_pStatusLabel = new QLabel(QStringLiteral("未连接"), this);
    m_pSessionLabel = new QLabel(QStringLiteral("session: -"), this);
    m_pReconnectLabel = new QLabel(this);
    m_pReconnectLabel->setStyleSheet(QStringLiteral("color: orange;"));

    // 第一行：主机 端口 节点ID 目标节点 连接按钮
    layout->addWidget(new QLabel(QStringLiteral("主机:"), this), 0, 0);
    layout->addWidget(m_pHostEdit, 0, 1);
    layout->addWidget(new QLabel(QStringLiteral("端口:"), this), 0, 2);
    layout->addWidget(m_pPortSpin, 0, 3);
    layout->addWidget(new QLabel(QStringLiteral("节点ID:"), this), 0, 4);
    layout->addWidget(m_pNodeIdEdit, 0, 5);
    layout->addWidget(new QLabel(QStringLiteral("目标节点:"), this), 0, 6);
    layout->addWidget(m_pTargetNodeEdit, 0, 7);
    layout->addWidget(m_pConnectButton, 0, 8);

    // 第二行：状态 会话 重连
    layout->addWidget(new QLabel(QStringLiteral("状态:"), this), 1, 0);
    layout->addWidget(m_pStatusLabel, 1, 1);
    layout->addWidget(m_pSessionLabel, 1, 3, 1, 3);
    layout->addWidget(m_pReconnectLabel, 1, 6, 1, 3);
}

void FaConnectionBar::setConnectionState(const QString &status)
{
    m_pStatusLabel->setText(status);

    // 根据状态判断按钮文本
    const bool isConnected = status.contains(QStringLiteral("已注册")) ||
                             status.contains(QStringLiteral("已连接"));
    if (isConnected != m_bConnected) {
        m_bConnected = isConnected;
        m_pConnectButton->setText(m_bConnected ? QStringLiteral("断开") : QStringLiteral("连接"));
    }
}

void FaConnectionBar::setSessionInfo(const QString &sessionId)
{
    m_pSessionLabel->setText(QStringLiteral("session: %1").arg(
        sessionId.isEmpty() ? QStringLiteral("-") : sessionId));
}

void FaConnectionBar::setReconnectState(bool isReconnecting, int countdownSec)
{
    if (isReconnecting && countdownSec > 0) {
        m_pReconnectLabel->setText(QStringLiteral("重连中... %1秒后尝试").arg(countdownSec));
    } else {
        m_pReconnectLabel->clear();
    }
}

void FaConnectionBar::setInputsEnabled(bool enabled)
{
    m_pHostEdit->setEnabled(enabled);
    m_pPortSpin->setEnabled(enabled);
    m_pNodeIdEdit->setEnabled(enabled);
    m_pTargetNodeEdit->setEnabled(enabled);
}

QString FaConnectionBar::host() const
{
    return m_pHostEdit->text().trimmed();
}

quint16 FaConnectionBar::port() const
{
    return static_cast<quint16>(m_pPortSpin->value());
}

QString FaConnectionBar::nodeId() const
{
    return m_pNodeIdEdit->text().trimmed();
}

QString FaConnectionBar::targetNodeId() const
{
    return m_pTargetNodeEdit->text().trimmed();
}

void FaConnectionBar::slotConnectDisconnectClicked()
{
    if (m_bConnected) {
        emit sigDisconnectClicked();
    } else {
        emit sigConnectClicked();
    }
}

} // 命名空间 Client
} // 命名空间 FileAuto
