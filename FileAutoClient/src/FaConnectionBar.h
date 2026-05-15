#pragma once

#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>

namespace FileAuto {
namespace Client {

// FaConnectionBar：顶部连接控制条。
// 包含主机/端口/节点ID输入、连接/断开按钮、状态显示和重连倒计时。
class FaConnectionBar : public QGroupBox
{
    Q_OBJECT

public:
    explicit FaConnectionBar(QWidget *parent = nullptr);

    // 设置连接状态文本。
    void setConnectionState(const QString &status);
    // 设置会话信息。
    void setSessionInfo(const QString &sessionId);
    // 设置重连状态（是否正在重连、倒计时秒数）。
    void setReconnectState(bool isReconnecting, int countdownSec);
    // 启用/禁用输入控件。
    void setInputsEnabled(bool enabled);

    // 获取当前输入值。
    QString host() const;
    quint16 port() const;
    QString nodeId() const;
    QString targetNodeId() const;

signals:
    // 连接按钮点击。
    void sigConnectClicked();
    // 断开按钮点击。
    void sigDisconnectClicked();

private slots:
    void slotConnectDisconnectClicked();

private:
    // 主机地址输入。
    QLineEdit *m_pHostEdit = nullptr;
    // 端口输入。
    QSpinBox *m_pPortSpin = nullptr;
    // 本地节点ID输入。
    QLineEdit *m_pNodeIdEdit = nullptr;
    // 目标节点ID输入。
    QLineEdit *m_pTargetNodeEdit = nullptr;
    // 连接/断开切换按钮。
    QPushButton *m_pConnectButton = nullptr;
    // 连接状态标签。
    QLabel *m_pStatusLabel = nullptr;
    // 会话ID标签。
    QLabel *m_pSessionLabel = nullptr;
    // 重连倒计时标签。
    QLabel *m_pReconnectLabel = nullptr;

    // 当前是否已连接。
    bool m_bConnected = false;

    void buildUi();
};

} // 命名空间 Client
} // 命名空间 FileAuto
