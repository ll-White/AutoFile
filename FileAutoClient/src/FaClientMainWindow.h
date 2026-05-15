#pragma once

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QStringList>
#include <QtWidgets/QMainWindow>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTextEdit;

namespace FileAuto {
namespace Client {

class FaTcpClient;

// FaClientMainWindow：客户端 Qt 主窗口，负责展示连接状态、节点、仓库、浏览结果和传输任务。
class FaClientMainWindow : public QMainWindow
{
    Q_OBJECT

public:
    // 根据命令行参数创建主窗口并初始化客户端。
    explicit FaClientMainWindow(const QStringList &arguments, QWidget *parent = nullptr);

private slots:
    // 响应连接按钮点击。
    void slotConnectClicked();
    // 响应刷新在线节点按钮点击。
    void slotRefreshNodesClicked();
    // 响应浏览根目录按钮点击。
    void slotBrowseRootsClicked();
    // 响应选择仓库路径按钮点击。
    void slotChooseRepoPathClicked();
    // 响应仓库注册按钮点击。
    void slotRepoRegisterClicked();
    // 响应仓库列表按钮点击。
    void slotRepoListClicked();
    // 响应仓库浏览按钮点击。
    void slotRepoBrowseClicked();
    // 响应仓库禁用按钮点击。
    void slotRepoDisableClicked();
    // 响应选择传输源文件按钮点击。
    void slotChooseTransferSourceClicked();
    // 响应创建 RELAY 传输按钮点击。
    void slotCreateRelayTransferClicked();
    // 响应创建 SERVER_CACHE 传输按钮点击。
    void slotCreateCacheTransferClicked();
    // 更新窗口连接状态显示。
    void slotStatusChanged(const QString &status);
    // 追加客户端日志。
    void slotLogMessage(const QString &message);
    // 更新已注册节点和会话显示。
    void slotRegistered(const QString &nodeId, const QString &sessionId);
    // 刷新在线节点表格。
    void slotNodeListUpdated(const QJsonArray &nodes);
    // 刷新节点树表格。
    void slotNodeTreeUpdated(const QJsonArray &nodes);
    // 刷新目录浏览结果表格。
    void slotBrowseResultUpdated(const QString &cmd, const QJsonArray &entries);
    // 刷新仓库列表表格。
    void slotRepoListUpdated(const QJsonArray &repos);
    // 刷新仓库浏览结果表格。
    void slotRepoBrowseUpdated(const QJsonArray &entries);
    // 刷新传输任务表格。
    void slotTransferUpdated(const QJsonObject &transfer);

private:
    // 构建主窗口控件和布局。
    void buildUi();
    // 连接客户端信号到窗口槽函数。
    void connectClientSignals();
    // 设置连接参数输入控件是否可编辑。
    void setConnectionInputsEnabled(bool enabled);
    // 用节点数组填充指定节点表格。
    void fillNodeTable(QTableWidget *table, const QJsonArray &nodes);
    // 填充仓库列表表格。
    void fillRepoTable(const QJsonArray &repos);
    // 填充目录浏览结果表格。
    void fillBrowseTable(const QJsonArray &entries);
    // 新增或更新传输任务表格中的一行。
    void upsertTransferRow(const QJsonObject &transfer);
    // 从界面输入读取仓库 ID。
    quint64 repoIdFromUi() const;
    // 按指定模式创建传输任务。
    void createTransferWithMode(const QString &transferMode);
    // 读取指定前缀的命令行参数值。
    QString argumentValue(const QString &prefix) const;
    // 读取指定前缀的整数命令行参数。
    int argumentIntValue(const QString &prefix, int fallback) const;
    // 判断命令行是否包含指定参数。
    bool hasArgument(const QString &argument) const;
    // 按命令行参数安排自动仓库动作。
    void scheduleAutoRepoActions();
    // 按命令行参数安排自动目录浏览动作。
    void scheduleAutoBrowseActions();

    // 启动主窗口时传入的命令行参数。
    QStringList m_listArguments;
    // 客户端协议对象。
    FaTcpClient *m_pClient = nullptr;

    // 状态栏文本。
    QLabel *m_pStatusLabel = nullptr;
    // 当前会话文本。
    QLabel *m_pSessionLabel = nullptr;
    // 服务端地址输入框。
    QLineEdit *m_pHostEdit = nullptr;
    // 服务端端口输入框。
    QSpinBox *m_pPortSpin = nullptr;
    // 节点 ID 覆盖输入框。
    QLineEdit *m_pNodeIdEdit = nullptr;
    // 目标节点 ID 输入框。
    QLineEdit *m_pTargetNodeEdit = nullptr;
    // 仓库名称输入框。
    QLineEdit *m_pRepoNameEdit = nullptr;
    // 仓库共享路径输入框。
    QLineEdit *m_pRepoPathEdit = nullptr;
    // 仓库 ID 输入框。
    QLineEdit *m_pRepoIdEdit = nullptr;
    // 仓库浏览路径输入框。
    QLineEdit *m_pRepoBrowsePathEdit = nullptr;
    // 传输源路径输入框。
    QLineEdit *m_pTransferSourcePathEdit = nullptr;
    // 传输目标路径输入框。
    QLineEdit *m_pTransferTargetPathEdit = nullptr;
    // 传输分块大小输入框。
    QSpinBox *m_pTransferChunkSizeSpin = nullptr;
    // 是否上报演示子节点。
    QCheckBox *m_pReportChildrenCheck = nullptr;
    // 是否启用普通演示传输。
    QCheckBox *m_pDemoTransferCheck = nullptr;
    // 是否启用 SERVER_CACHE 演示。
    QCheckBox *m_pServerCacheCheck = nullptr;
    // 是否启用断点续传演示。
    QCheckBox *m_pResumeCheck = nullptr;
    // 是否启用稀疏续传演示。
    QCheckBox *m_pSparseResumeCheck = nullptr;
    // 是否启用断线重连续传演示。
    QCheckBox *m_pReconnectResumeCheck = nullptr;
    // 是否启用 ACK 重试演示。
    QCheckBox *m_pRetryCheck = nullptr;
    // 是否启用 ACK 超限失败演示。
    QCheckBox *m_pRetryFailCheck = nullptr;
    // 是否启用 SERVER_CACHE 下载重试演示。
    QCheckBox *m_pCacheRetryCheck = nullptr;
    // 是否启用 SERVER_CACHE 上传重试演示。
    QCheckBox *m_pCacheUploadRetryCheck = nullptr;
    // 连接按钮。
    QPushButton *m_pConnectButton = nullptr;
    // 刷新在线节点按钮。
    QPushButton *m_pRefreshNodesButton = nullptr;
    // 浏览根目录按钮。
    QPushButton *m_pBrowseRootsButton = nullptr;
    // 选择仓库路径按钮。
    QPushButton *m_pChooseRepoPathButton = nullptr;
    // 仓库注册按钮。
    QPushButton *m_pRepoRegisterButton = nullptr;
    // 仓库列表按钮。
    QPushButton *m_pRepoListButton = nullptr;
    // 仓库浏览按钮。
    QPushButton *m_pRepoBrowseButton = nullptr;
    // 仓库禁用按钮。
    QPushButton *m_pRepoDisableButton = nullptr;
    // 选择传输源文件按钮。
    QPushButton *m_pChooseTransferSourceButton = nullptr;
    // 创建 RELAY 传输按钮。
    QPushButton *m_pCreateRelayTransferButton = nullptr;
    // 创建 SERVER_CACHE 传输按钮。
    QPushButton *m_pCreateCacheTransferButton = nullptr;
    // 在线节点表格。
    QTableWidget *m_pOnlineNodeTable = nullptr;
    // 节点树表格。
    QTableWidget *m_pNodeTreeTable = nullptr;
    // 仓库列表表格。
    QTableWidget *m_pRepoTable = nullptr;
    // 目录浏览结果表格。
    QTableWidget *m_pBrowseTable = nullptr;
    // 传输任务表格。
    QTableWidget *m_pTransferTable = nullptr;
    // 日志文本框。
    QTextEdit *m_pLogEdit = nullptr;
    // 自动传输动作是否已发送。
    bool m_bAutoTransferSent = false;
    // 自动仓库注册动作是否已发送。
    bool m_bAutoRepoRegisterSent = false;
    // 自动仓库列表动作是否已发送。
    bool m_bAutoRepoListSent = false;
    // 自动仓库浏览动作是否已发送。
    bool m_bAutoRepoBrowseSent = false;
    // 自动仓库下载动作是否已发送。
    bool m_bAutoRepoDownloadSent = false;
    // 自动目录浏览动作是否已发送。
    bool m_bAutoBrowseListSent = false;
};

} // 命名空间 Client
} // 命名空间 FileAuto
