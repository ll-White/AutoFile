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
class QGroupBox;
class QTabWidget;

namespace FileAuto {
namespace Client {

class FaTcpClient;
class FaConnectionBar;
class FaFileBrowserPanel;
class FaTransferQueueWidget;
class FaTransferModel;

// FaClientMainWindow：客户端 Qt 主窗口，负责连接管理、文件浏览、传输队列、节点管理和日志。
class FaClientMainWindow : public QMainWindow
{
    Q_OBJECT

public:
    // 根据命令行参数创建主窗口并初始化客户端。
    explicit FaClientMainWindow(const QStringList &arguments, QWidget *parent = nullptr);

private slots:
    // 连接按钮点击（由 FaConnectionBar 触发）。
    void slotConnectClicked();
    // 断开按钮点击。
    void slotDisconnectClicked();
    // 刷新在线节点按钮点击。
    void slotRefreshNodesClicked();
    // 浏览根目录按钮点击。
    void slotBrowseRootsClicked();
    // 选择仓库路径按钮点击。
    void slotChooseRepoPathClicked();
    // 仓库注册按钮点击。
    void slotRepoRegisterClicked();
    // 仓库列表按钮点击。
    void slotRepoListClicked();
    // 仓库浏览按钮点击。
    void slotRepoBrowseClicked();
    // 仓库禁用按钮点击。
    void slotRepoDisableClicked();
    // 选择传输源文件按钮点击。
    void slotChooseTransferSourceClicked();
    // 创建 RELAY 传输按钮点击。
    void slotCreateRelayTransferClicked();
    // 创建 SERVER_CACHE 传输按钮点击。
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
    // 传输任务状态更新（来自 FaTcpClient）。
    void slotTransferUpdated(const QJsonObject &transfer);
    // 传输取消请求（来自 FaTransferQueueWidget）。
    void slotCancelTransferRequested(const QString &transferId);
    // 文件浏览器上传请求。
    void slotBrowserUploadRequested(const QStringList &localPaths, const QString &remoteTargetDir,
                                    const QString &transferMode, int chunkSize);
    // 文件浏览器下载请求。
    void slotBrowserDownloadRequested(const QStringList &remotePaths, const QString &localTargetDir,
                                      const QString &transferMode, int chunkSize);
    // 文件浏览器目录浏览请求。
    void slotBrowserBrowseRequested(const QString &targetNodeId, const QString &path);
    // 传输模型状态变化。
    void slotTransferModelStateChanged(const QString &transferId);
    // 重连状态变化。
    void slotReconnectStateChanged(bool isReconnecting, int countdownSec);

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
    // 从界面输入读取仓库 ID。
    quint64 repoIdFromUi() const;
    // 按指定模式创建传输任务。
    void createTransferWithMode(const QString &transferMode, const QString &sourcePath,
                                const QString &targetPath, const QString &targetNodeId, int chunkSize);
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
    // 传输状态模型。
    FaTransferModel *m_pTransferModel = nullptr;

    // 连接控制条。
    FaConnectionBar *m_pConnectionBar = nullptr;
    // 双栏文件浏览器。
    FaFileBrowserPanel *m_pFileBrowser = nullptr;
    // 传输队列。
    FaTransferQueueWidget *m_pTransferQueue = nullptr;

    // 演示流程控件（折叠到高级选项）。
    QGroupBox *m_pOptionsBox = nullptr;
    QCheckBox *m_pReportChildrenCheck = nullptr;
    QCheckBox *m_pDemoTransferCheck = nullptr;
    QCheckBox *m_pServerCacheCheck = nullptr;
    QCheckBox *m_pResumeCheck = nullptr;
    QCheckBox *m_pSparseResumeCheck = nullptr;
    QCheckBox *m_pReconnectResumeCheck = nullptr;
    QCheckBox *m_pRetryCheck = nullptr;
    QCheckBox *m_pRetryFailCheck = nullptr;
    QCheckBox *m_pCacheRetryCheck = nullptr;
    QCheckBox *m_pCacheUploadRetryCheck = nullptr;

    // 节点相关控件。
    QPushButton *m_pRefreshNodesButton = nullptr;
    QPushButton *m_pBrowseRootsButton = nullptr;
    QTableWidget *m_pOnlineNodeTable = nullptr;
    QTableWidget *m_pNodeTreeTable = nullptr;

    // 仓库相关控件。
    QLineEdit *m_pRepoNameEdit = nullptr;
    QLineEdit *m_pRepoPathEdit = nullptr;
    QLineEdit *m_pRepoIdEdit = nullptr;
    QLineEdit *m_pRepoBrowsePathEdit = nullptr;
    QPushButton *m_pChooseRepoPathButton = nullptr;
    QPushButton *m_pRepoRegisterButton = nullptr;
    QPushButton *m_pRepoListButton = nullptr;
    QPushButton *m_pRepoBrowseButton = nullptr;
    QPushButton *m_pRepoDisableButton = nullptr;
    QTableWidget *m_pRepoTable = nullptr;
    QTableWidget *m_pBrowseTable = nullptr;

    // 传输相关控件（保留旧表格用于手动创建任务）。
    QLineEdit *m_pTransferSourcePathEdit = nullptr;
    QLineEdit *m_pTransferTargetPathEdit = nullptr;
    QSpinBox *m_pTransferChunkSizeSpin = nullptr;
    QPushButton *m_pChooseTransferSourceButton = nullptr;
    QPushButton *m_pCreateRelayTransferButton = nullptr;
    QPushButton *m_pCreateCacheTransferButton = nullptr;

    // 日志文本框。
    QTextEdit *m_pLogEdit = nullptr;

    // 标签页。
    QTabWidget *m_pTabs = nullptr;

    // 自动操作标记。
    bool m_bAutoTransferSent = false;
    bool m_bAutoRepoRegisterSent = false;
    bool m_bAutoRepoListSent = false;
    bool m_bAutoRepoBrowseSent = false;
    bool m_bAutoRepoDownloadSent = false;
    bool m_bAutoBrowseListSent = false;

    // 是否已连接（用于断开按钮切换）。
    bool m_bConnected = false;
};

} // 命名空间 Client
} // 命名空间 FileAuto
