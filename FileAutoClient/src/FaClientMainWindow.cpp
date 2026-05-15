#include "FaClientMainWindow.h"

#include "FaConnectionBar.h"
#include "FaFileBrowserPanel.h"
#include "FaTcpClient.h"
#include "FaTransferModel.h"
#include "FaTransferQueueWidget.h"
#include "log/FaLogger.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonValue>
#include <QtCore/QTimer>
#include <QtCore/QVariant>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QGroupBox>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QTableWidget>
#include <QtWidgets/QTableWidgetItem>
#include <QtWidgets/QTextEdit>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace FileAuto {
namespace Client {

namespace {

QStringList redactedArguments(const QStringList &arguments)
{
    QStringList redacted;
    for (int i = 0; i < arguments.size(); ++i) {
        const QString argument = arguments.at(i);
        if (argument.startsWith(QStringLiteral("--auth-token=")) ||
            argument.startsWith(QStringLiteral("--db-password="))) {
            redacted.append(argument.left(argument.indexOf(QLatin1Char('=')) + 1) + QStringLiteral("<redacted>"));
            continue;
        }
        if ((argument == QStringLiteral("--auth-token") || argument == QStringLiteral("--db-password")) &&
            i + 1 < arguments.size()) {
            redacted.append(argument);
            redacted.append(QStringLiteral("<redacted>"));
            ++i;
            continue;
        }
        redacted.append(argument);
    }
    return redacted;
}

QString jsonString(const QJsonObject &object, const QString &key)
{
    const QJsonValue value = object.value(key);
    if (value.isString()) {
        return value.toString();
    }
    if (value.isDouble()) {
        return QString::number(value.toVariant().toLongLong());
    }
    if (value.isBool()) {
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    }
    return QString();
}

void setHeaders(QTableWidget *table, const QStringList &headers)
{
    table->setColumnCount(headers.size());
    table->setHorizontalHeaderLabels(headers);
    table->horizontalHeader()->setStretchLastSection(true);
    table->verticalHeader()->setVisible(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
}

void setItem(QTableWidget *table, int row, int column, const QString &text)
{
    table->setItem(row, column, new QTableWidgetItem(text));
}

} // 匿名命名空间

FaClientMainWindow::FaClientMainWindow(const QStringList &arguments, QWidget *parent)
    : QMainWindow(parent)
    , m_listArguments(arguments)
    , m_pClient(new FaTcpClient(this))
    , m_pTransferModel(new FaTransferModel(this))
{
    FaLogger::info(QStringLiteral("client arguments: %1").arg(redactedArguments(m_listArguments).join(QStringLiteral(" | "))));
    buildUi();
    connectClientSignals();
    if (hasArgument(QStringLiteral("--auto-connect"))) {
        QTimer::singleShot(0, this, &FaClientMainWindow::slotConnectClicked);
    }
}

void FaClientMainWindow::buildUi()
{
    setWindowTitle(QStringLiteral("FileAuto Client"));
    resize(1200, 800);

    QWidget *central = new QWidget(this);
    QVBoxLayout *rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(4, 4, 4, 4);
    rootLayout->setSpacing(4);

    // 顶部连接控制条
    m_pConnectionBar = new FaConnectionBar(central);
    rootLayout->addWidget(m_pConnectionBar);

    // 演示流程（折叠到高级选项）
    m_pOptionsBox = new QGroupBox(QStringLiteral("高级选项（演示流程）"), central);
    m_pOptionsBox->setCheckable(true);
    m_pOptionsBox->setChecked(false);
    auto *optionsLayout = new QGridLayout(m_pOptionsBox);
    m_pReportChildrenCheck = new QCheckBox(QStringLiteral("子节点"), m_pOptionsBox);
    m_pDemoTransferCheck = new QCheckBox(QStringLiteral("RELAY 传输"), m_pOptionsBox);
    m_pServerCacheCheck = new QCheckBox(QStringLiteral("SERVER_CACHE"), m_pOptionsBox);
    m_pResumeCheck = new QCheckBox(QStringLiteral("断点续传"), m_pOptionsBox);
    m_pSparseResumeCheck = new QCheckBox(QStringLiteral("稀疏恢复"), m_pOptionsBox);
    m_pReconnectResumeCheck = new QCheckBox(QStringLiteral("重连恢复"), m_pOptionsBox);
    m_pRetryCheck = new QCheckBox(QStringLiteral("ACK 重试"), m_pOptionsBox);
    m_pRetryFailCheck = new QCheckBox(QStringLiteral("重试失败"), m_pOptionsBox);
    m_pCacheRetryCheck = new QCheckBox(QStringLiteral("缓存下载重试"), m_pOptionsBox);
    m_pCacheUploadRetryCheck = new QCheckBox(QStringLiteral("缓存上传重试"), m_pOptionsBox);

    m_pReportChildrenCheck->setChecked(hasArgument(QStringLiteral("--demo-children")));
    m_pDemoTransferCheck->setChecked(!hasArgument(QStringLiteral("--no-demo-transfer")));
    m_pServerCacheCheck->setChecked(hasArgument(QStringLiteral("--cache-demo")));
    m_pResumeCheck->setChecked(hasArgument(QStringLiteral("--resume-demo")));
    m_pSparseResumeCheck->setChecked(hasArgument(QStringLiteral("--sparse-resume-demo")));
    m_pReconnectResumeCheck->setChecked(hasArgument(QStringLiteral("--reconnect-resume-demo")));
    m_pRetryCheck->setChecked(hasArgument(QStringLiteral("--retry-demo")));
    m_pRetryFailCheck->setChecked(hasArgument(QStringLiteral("--retry-fail-demo")));
    m_pCacheRetryCheck->setChecked(hasArgument(QStringLiteral("--cache-retry-demo")));
    m_pCacheUploadRetryCheck->setChecked(hasArgument(QStringLiteral("--cache-upload-retry-demo")));

    optionsLayout->addWidget(m_pReportChildrenCheck, 0, 0);
    optionsLayout->addWidget(m_pDemoTransferCheck, 0, 1);
    optionsLayout->addWidget(m_pServerCacheCheck, 0, 2);
    optionsLayout->addWidget(m_pResumeCheck, 0, 3);
    optionsLayout->addWidget(m_pSparseResumeCheck, 1, 0);
    optionsLayout->addWidget(m_pReconnectResumeCheck, 1, 1);
    optionsLayout->addWidget(m_pRetryCheck, 1, 2);
    optionsLayout->addWidget(m_pRetryFailCheck, 1, 3);
    optionsLayout->addWidget(m_pCacheRetryCheck, 1, 4);
    optionsLayout->addWidget(m_pCacheUploadRetryCheck, 2, 0);
    rootLayout->addWidget(m_pOptionsBox);

    // 主标签页
    m_pTabs = new QTabWidget(central);

    // Tab 1: 文件传输（双栏浏览器）
    m_pFileBrowser = new FaFileBrowserPanel(m_pTabs);
    m_pTabs->addTab(m_pFileBrowser, QStringLiteral("文件传输"));

    // Tab 2: 传输队列
    QWidget *queuePage = new QWidget(m_pTabs);
    auto *queueLayout = new QVBoxLayout(queuePage);
    queueLayout->setContentsMargins(4, 4, 4, 4);
    // 手动创建传输工具栏
    auto *manualToolbar = new QHBoxLayout;
    m_pTransferSourcePathEdit = new QLineEdit(queuePage);
    m_pTransferSourcePathEdit->setText(QDir::toNativeSeparators(argumentValue(QStringLiteral("--transfer-source="))));
    m_pTransferTargetPathEdit = new QLineEdit(queuePage);
    m_pTransferTargetPathEdit->setText(QDir::toNativeSeparators(argumentValue(QStringLiteral("--transfer-target-path="))));
    m_pTransferChunkSizeSpin = new QSpinBox(queuePage);
    m_pTransferChunkSizeSpin->setRange(1024, 16 * 1024 * 1024);
    m_pTransferChunkSizeSpin->setSingleStep(1024);
    m_pTransferChunkSizeSpin->setValue(argumentIntValue(QStringLiteral("--transfer-chunk-size="), 1024 * 1024));
    m_pChooseTransferSourceButton = new QPushButton(QStringLiteral("选择文件"), queuePage);
    m_pCreateRelayTransferButton = new QPushButton(QStringLiteral("创建 RELAY"), queuePage);
    m_pCreateCacheTransferButton = new QPushButton(QStringLiteral("创建 CACHE"), queuePage);
    manualToolbar->addWidget(new QLabel(QStringLiteral("源文件:"), queuePage));
    manualToolbar->addWidget(m_pTransferSourcePathEdit, 1);
    manualToolbar->addWidget(m_pChooseTransferSourceButton);
    manualToolbar->addWidget(new QLabel(QStringLiteral("目标:"), queuePage));
    manualToolbar->addWidget(m_pTransferTargetPathEdit, 1);
    manualToolbar->addWidget(m_pChooseTransferSourceButton);
    manualToolbar->addWidget(m_pCreateRelayTransferButton);
    manualToolbar->addWidget(m_pCreateCacheTransferButton);
    m_pTransferQueue = new FaTransferQueueWidget(queuePage);
    queueLayout->addLayout(manualToolbar);
    queueLayout->addWidget(m_pTransferQueue);
    m_pTabs->addTab(queuePage, QStringLiteral("传输队列"));

    // Tab 3: 节点
    QWidget *nodesPage = new QWidget(m_pTabs);
    QWidget *nodeToolbar = new QWidget(nodesPage);
    QHBoxLayout *nodeToolbarLayout = new QHBoxLayout(nodeToolbar);
    nodeToolbarLayout->setContentsMargins(0, 0, 0, 0);
    m_pRefreshNodesButton = new QPushButton(QStringLiteral("刷新节点"), nodeToolbar);
    m_pBrowseRootsButton = new QPushButton(QStringLiteral("浏览根目录"), nodeToolbar);
    nodeToolbarLayout->addWidget(m_pRefreshNodesButton);
    nodeToolbarLayout->addWidget(m_pBrowseRootsButton);
    nodeToolbarLayout->addStretch(1);
    QSplitter *nodeSplitter = new QSplitter(nodesPage);
    m_pOnlineNodeTable = new QTableWidget(nodeSplitter);
    m_pNodeTreeTable = new QTableWidget(nodeSplitter);
    setHeaders(m_pOnlineNodeTable, QStringList() << QStringLiteral("节点 ID") << QStringLiteral("名称") << QStringLiteral("角色") << QStringLiteral("状态") << QStringLiteral("路由"));
    setHeaders(m_pNodeTreeTable, QStringList() << QStringLiteral("节点 ID") << QStringLiteral("父节点") << QStringLiteral("根网关") << QStringLiteral("角色") << QStringLiteral("状态") << QStringLiteral("路由"));
    QVBoxLayout *nodesLayout = new QVBoxLayout(nodesPage);
    nodesLayout->addWidget(nodeToolbar);
    nodesLayout->addWidget(nodeSplitter);
    m_pTabs->addTab(nodesPage, QStringLiteral("节点"));

    // Tab 4: 仓库/浏览
    QWidget *reposPage = new QWidget(m_pTabs);
    QWidget *repoToolbar = new QWidget(reposPage);
    QGridLayout *repoToolbarLayout = new QGridLayout(repoToolbar);
    repoToolbarLayout->setContentsMargins(0, 0, 0, 0);
    m_pRepoNameEdit = new QLineEdit(QStringLiteral("FileAuto Repo"), repoToolbar);
    m_pRepoPathEdit = new QLineEdit(QDir::currentPath(), repoToolbar);
    m_pRepoIdEdit = new QLineEdit(repoToolbar);
    m_pRepoBrowsePathEdit = new QLineEdit(QStringLiteral("/"), repoToolbar);
    m_pChooseRepoPathButton = new QPushButton(QStringLiteral("选择目录"), repoToolbar);
    m_pRepoRegisterButton = new QPushButton(QStringLiteral("注册仓库"), repoToolbar);
    m_pRepoListButton = new QPushButton(QStringLiteral("刷新仓库"), repoToolbar);
    m_pRepoBrowseButton = new QPushButton(QStringLiteral("浏览仓库"), repoToolbar);
    m_pRepoDisableButton = new QPushButton(QStringLiteral("禁用仓库"), repoToolbar);
    repoToolbarLayout->addWidget(new QLabel(QStringLiteral("名称"), repoToolbar), 0, 0);
    repoToolbarLayout->addWidget(m_pRepoNameEdit, 0, 1);
    repoToolbarLayout->addWidget(new QLabel(QStringLiteral("目录"), repoToolbar), 0, 2);
    repoToolbarLayout->addWidget(m_pRepoPathEdit, 0, 3);
    repoToolbarLayout->addWidget(m_pChooseRepoPathButton, 0, 4);
    repoToolbarLayout->addWidget(m_pRepoRegisterButton, 0, 5);
    repoToolbarLayout->addWidget(m_pRepoListButton, 0, 6);
    repoToolbarLayout->addWidget(new QLabel(QStringLiteral("仓库 ID"), repoToolbar), 1, 0);
    repoToolbarLayout->addWidget(m_pRepoIdEdit, 1, 1);
    repoToolbarLayout->addWidget(new QLabel(QStringLiteral("路径"), repoToolbar), 1, 2);
    repoToolbarLayout->addWidget(m_pRepoBrowsePathEdit, 1, 3);
    repoToolbarLayout->addWidget(m_pRepoBrowseButton, 1, 4);
    repoToolbarLayout->addWidget(m_pRepoDisableButton, 1, 5);
    QSplitter *repoSplitter = new QSplitter(reposPage);
    m_pRepoTable = new QTableWidget(repoSplitter);
    m_pBrowseTable = new QTableWidget(repoSplitter);
    setHeaders(m_pRepoTable, QStringList() << QStringLiteral("仓库 ID") << QStringLiteral("名称") << QStringLiteral("Owner") << QStringLiteral("状态") << QStringLiteral("路径"));
    setHeaders(m_pBrowseTable, QStringList() << QStringLiteral("名称") << QStringLiteral("类型") << QStringLiteral("大小") << QStringLiteral("路径"));
    QVBoxLayout *reposLayout = new QVBoxLayout(reposPage);
    reposLayout->addWidget(repoToolbar);
    reposLayout->addWidget(repoSplitter);
    m_pTabs->addTab(reposPage, QStringLiteral("仓库/浏览"));

    // Tab 5: 日志
    m_pLogEdit = new QTextEdit(m_pTabs);
    m_pLogEdit->setReadOnly(true);
    m_pTabs->addTab(m_pLogEdit, QStringLiteral("日志"));

    rootLayout->addWidget(m_pTabs, 1);
    setCentralWidget(central);

    // 按钮信号连接
    connect(m_pConnectionBar, &FaConnectionBar::sigConnectClicked, this, &FaClientMainWindow::slotConnectClicked);
    connect(m_pConnectionBar, &FaConnectionBar::sigDisconnectClicked, this, &FaClientMainWindow::slotDisconnectClicked);
    connect(m_pRefreshNodesButton, &QPushButton::clicked, this, &FaClientMainWindow::slotRefreshNodesClicked);
    connect(m_pBrowseRootsButton, &QPushButton::clicked, this, &FaClientMainWindow::slotBrowseRootsClicked);
    connect(m_pChooseRepoPathButton, &QPushButton::clicked, this, &FaClientMainWindow::slotChooseRepoPathClicked);
    connect(m_pRepoRegisterButton, &QPushButton::clicked, this, &FaClientMainWindow::slotRepoRegisterClicked);
    connect(m_pRepoListButton, &QPushButton::clicked, this, &FaClientMainWindow::slotRepoListClicked);
    connect(m_pRepoBrowseButton, &QPushButton::clicked, this, &FaClientMainWindow::slotRepoBrowseClicked);
    connect(m_pRepoDisableButton, &QPushButton::clicked, this, &FaClientMainWindow::slotRepoDisableClicked);
    connect(m_pChooseTransferSourceButton, &QPushButton::clicked, this, &FaClientMainWindow::slotChooseTransferSourceClicked);
    connect(m_pCreateRelayTransferButton, &QPushButton::clicked, this, &FaClientMainWindow::slotCreateRelayTransferClicked);
    connect(m_pCreateCacheTransferButton, &QPushButton::clicked, this, &FaClientMainWindow::slotCreateCacheTransferClicked);
}

void FaClientMainWindow::connectClientSignals()
{
    connect(m_pClient, &FaTcpClient::sigStatusChanged, this, &FaClientMainWindow::slotStatusChanged);
    connect(m_pClient, &FaTcpClient::sigLogMessage, this, &FaClientMainWindow::slotLogMessage);
    connect(m_pClient, &FaTcpClient::sigRegistered, this, &FaClientMainWindow::slotRegistered);
    connect(m_pClient, &FaTcpClient::sigNodeListUpdated, this, &FaClientMainWindow::slotNodeListUpdated);
    connect(m_pClient, &FaTcpClient::sigNodeTreeUpdated, this, &FaClientMainWindow::slotNodeTreeUpdated);
    connect(m_pClient, &FaTcpClient::sigBrowseResultUpdated, this, &FaClientMainWindow::slotBrowseResultUpdated);
    connect(m_pClient, &FaTcpClient::sigRepoListUpdated, this, &FaClientMainWindow::slotRepoListUpdated);
    connect(m_pClient, &FaTcpClient::sigRepoBrowseUpdated, this, &FaClientMainWindow::slotRepoBrowseUpdated);
    connect(m_pClient, &FaTcpClient::sigTransferUpdated, this, &FaClientMainWindow::slotTransferUpdated);
    connect(m_pClient, &FaTcpClient::sigReconnectState, this, &FaClientMainWindow::slotReconnectStateChanged);

    // 文件浏览器信号
    connect(m_pFileBrowser, &FaFileBrowserPanel::sigUploadRequested,
            this, &FaClientMainWindow::slotBrowserUploadRequested);
    connect(m_pFileBrowser, &FaFileBrowserPanel::sigDownloadRequested,
            this, &FaClientMainWindow::slotBrowserDownloadRequested);
    connect(m_pFileBrowser, &FaFileBrowserPanel::sigBrowseRequested,
            this, &FaClientMainWindow::slotBrowserBrowseRequested);

    // 传输队列信号
    connect(m_pTransferQueue, &FaTransferQueueWidget::sigCancelTransfer,
            this, &FaClientMainWindow::slotCancelTransferRequested);

    // 传输模型信号
    connect(m_pTransferModel, &FaTransferModel::sigTransferStateChanged,
            this, &FaClientMainWindow::slotTransferModelStateChanged);
}

void FaClientMainWindow::slotConnectClicked()
{
    m_bConnected = true;
    m_pConnectionBar->setConnectionState(QStringLiteral("正在连接..."));
    setConnectionInputsEnabled(false);
    m_pClient->start(m_pConnectionBar->host(),
                    m_pConnectionBar->port(),
                    m_pReportChildrenCheck->isChecked(),
                    m_pConnectionBar->nodeId(),
                    m_pConnectionBar->targetNodeId(),
                    m_pDemoTransferCheck->isChecked(),
                    m_pServerCacheCheck->isChecked(),
                    m_pResumeCheck->isChecked(),
                    m_pSparseResumeCheck->isChecked(),
                    m_pReconnectResumeCheck->isChecked(),
                    m_pRetryCheck->isChecked(),
                    m_pRetryFailCheck->isChecked(),
                    m_pCacheRetryCheck->isChecked(),
                    m_pCacheUploadRetryCheck->isChecked(),
                    !hasArgument(QStringLiteral("--no-repo-demo-flow")),
                    argumentValue(QStringLiteral("--auth-token=")),
                    argumentValue(QStringLiteral("--capabilities=")));
}

void FaClientMainWindow::slotDisconnectClicked()
{
    m_bConnected = false;
    m_pClient->slotDisconnect();
    setConnectionInputsEnabled(true);
}

void FaClientMainWindow::slotRefreshNodesClicked()
{
    m_pClient->requestOnlineNodes();
    m_pClient->requestNodeTree();
}

void FaClientMainWindow::slotBrowseRootsClicked()
{
    const QString target = m_pConnectionBar->targetNodeId().isEmpty()
        ? m_pConnectionBar->nodeId()
        : m_pConnectionBar->targetNodeId();
    m_pClient->requestBrowseRoots(target);
}

void FaClientMainWindow::slotChooseRepoPathClicked()
{
    const QString path = QFileDialog::getExistingDirectory(this,
                                                           QStringLiteral("选择仓库目录"),
                                                           m_pRepoPathEdit->text());
    if (!path.isEmpty()) {
        m_pRepoPathEdit->setText(path);
    }
}

void FaClientMainWindow::slotRepoRegisterClicked()
{
    m_pClient->registerRepository(m_pRepoNameEdit->text(), m_pRepoPathEdit->text());
}

void FaClientMainWindow::slotRepoListClicked()
{
    m_pClient->requestRepoList();
}

void FaClientMainWindow::slotRepoBrowseClicked()
{
    m_pClient->requestRepoBrowse(repoIdFromUi(), m_pRepoBrowsePathEdit->text());
}

void FaClientMainWindow::slotRepoDisableClicked()
{
    m_pClient->disableRepository(repoIdFromUi());
}

void FaClientMainWindow::slotChooseTransferSourceClicked()
{
    const QString path = QFileDialog::getOpenFileName(this,
                                                      QStringLiteral("选择传输源文件"),
                                                      m_pTransferSourcePathEdit->text().isEmpty()
                                                          ? QDir::currentPath()
                                                          : QFileInfo(m_pTransferSourcePathEdit->text()).absolutePath());
    if (path.isEmpty()) {
        return;
    }

    m_pTransferSourcePathEdit->setText(QDir::toNativeSeparators(path));
    if (m_pTransferTargetPathEdit->text().isEmpty()) {
        const QFileInfo sourceInfo(path);
        m_pTransferTargetPathEdit->setText(QDir::toNativeSeparators(
            sourceInfo.absoluteDir().absoluteFilePath(QStringLiteral("received_%1").arg(sourceInfo.fileName()))));
    }
}

void FaClientMainWindow::slotCreateRelayTransferClicked()
{
    createTransferWithMode(QStringLiteral("RELAY"),
                          m_pTransferSourcePathEdit->text().trimmed(),
                          m_pTransferTargetPathEdit->text().trimmed(),
                          m_pConnectionBar->targetNodeId().trimmed(),
                          m_pTransferChunkSizeSpin->value());
}

void FaClientMainWindow::slotCreateCacheTransferClicked()
{
    createTransferWithMode(QStringLiteral("SERVER_CACHE"),
                          m_pTransferSourcePathEdit->text().trimmed(),
                          m_pTransferTargetPathEdit->text().trimmed(),
                          m_pConnectionBar->targetNodeId().trimmed(),
                          m_pTransferChunkSizeSpin->value());
}

void FaClientMainWindow::slotStatusChanged(const QString &status)
{
    m_pConnectionBar->setConnectionState(status);

    const bool isConnected = status.contains(QStringLiteral("已注册")) ||
                             status.contains(QStringLiteral("已连接"));
    if (isConnected != m_bConnected) {
        m_bConnected = isConnected;
        setConnectionInputsEnabled(!m_bConnected);
    }
}

void FaClientMainWindow::slotLogMessage(const QString &message)
{
    m_pLogEdit->append(QStringLiteral("[%1] %2")
                          .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")),
                               message));
}

void FaClientMainWindow::slotRegistered(const QString &nodeId, const QString &sessionId)
{
    m_pConnectionBar->setSessionInfo(sessionId);
    m_pFileBrowser->setTargetNodeId(nodeId);
    scheduleAutoBrowseActions();
    scheduleAutoRepoActions();
    if (hasArgument(QStringLiteral("--auto-transfer")) && !m_bAutoTransferSent) {
        m_bAutoTransferSent = true;
        const QString mode = argumentValue(QStringLiteral("--transfer-mode=")).compare(QStringLiteral("SERVER_CACHE"), Qt::CaseInsensitive) == 0
            ? QStringLiteral("SERVER_CACHE")
            : QStringLiteral("RELAY");
        FaLogger::info(QStringLiteral("auto transfer scheduled mode=%1 source=%2 target=%3")
                           .arg(mode, m_pTransferSourcePathEdit->text(), m_pTransferTargetPathEdit->text()));
        QTimer::singleShot(argumentIntValue(QStringLiteral("--auto-transfer-delay-ms="), 1000), this, [this, mode]() {
            FaLogger::info(QStringLiteral("auto transfer creating mode=%1").arg(mode));
            createTransferWithMode(mode,
                                   m_pTransferSourcePathEdit->text().trimmed(),
                                   m_pTransferTargetPathEdit->text().trimmed(),
                                   m_pConnectionBar->targetNodeId().trimmed(),
                                   m_pTransferChunkSizeSpin->value());
        });
    }
}

void FaClientMainWindow::slotNodeListUpdated(const QJsonArray &nodes)
{
    fillNodeTable(m_pOnlineNodeTable, nodes);
}

void FaClientMainWindow::slotNodeTreeUpdated(const QJsonArray &nodes)
{
    fillNodeTable(m_pNodeTreeTable, nodes);
}

void FaClientMainWindow::slotBrowseResultUpdated(const QString &cmd, const QJsonArray &entries)
{
    Q_UNUSED(cmd);
    fillBrowseTable(entries);
}

void FaClientMainWindow::slotRepoListUpdated(const QJsonArray &repos)
{
    fillRepoTable(repos);
}

void FaClientMainWindow::slotRepoBrowseUpdated(const QJsonArray &entries)
{
    fillBrowseTable(entries);
}

void FaClientMainWindow::slotTransferUpdated(const QJsonObject &transfer)
{
    // 同步到传输模型
    m_pTransferModel->upsertTransfer(transfer);
    // 同步到传输队列
    m_pTransferQueue->addOrUpdateTransfer(transfer);
}

void FaClientMainWindow::slotCancelTransferRequested(const QString &transferId)
{
    m_pClient->requestCancelTransfer(transferId);
    m_pTransferModel->cancelTransfer(transferId);
}

void FaClientMainWindow::slotBrowserUploadRequested(const QStringList &localPaths, const QString &remoteTargetDir,
                                                     const QString &transferMode, int chunkSize)
{
    const QString targetNode = m_pConnectionBar->targetNodeId().trimmed();
    if (targetNode.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("请先在顶部指定目标节点ID"));
        return;
    }

    for (const QString &localPath : localPaths) {
        const QFileInfo info(localPath);
        if (!info.isFile()) {
            continue;
        }
        const QString targetPath = remoteTargetDir == QStringLiteral("/")
            ? QStringLiteral("/%1").arg(info.fileName())
            : QStringLiteral("%1/%2").arg(remoteTargetDir).arg(info.fileName());

        m_pClient->createTransfer(targetNode, localPath, targetPath, transferMode, chunkSize);
        FaLogger::info(QStringLiteral("browser upload: %1 -> %2").arg(localPath, targetPath));
    }
}

void FaClientMainWindow::slotBrowserDownloadRequested(const QStringList &remotePaths, const QString &localTargetDir,
                                                       const QString &transferMode, int chunkSize)
{
    const QString targetNode = m_pConnectionBar->targetNodeId().trimmed();
    if (targetNode.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("请先在顶部指定目标节点ID"));
        return;
    }

    for (const QString &remotePath : remotePaths) {
        const QFileInfo remoteFileInfo(remotePath);
        const QString localPath = QDir(localTargetDir).absoluteFilePath(remoteFileInfo.fileName());

        // 远程文件下载需要通过仓库或传输协议
        // 这里简化处理：创建传输任务，源节点为目标节点
        m_pClient->createTransfer(targetNode, remotePath, localPath, transferMode, chunkSize);
        FaLogger::info(QStringLiteral("browser download: %1 -> %2").arg(remotePath, localPath));
    }
}

void FaClientMainWindow::slotBrowserBrowseRequested(const QString &targetNodeId, const QString &path)
{
    m_pClient->requestBrowseList(targetNodeId, path);
}

void FaClientMainWindow::slotTransferModelStateChanged(const QString &transferId)
{
    FaTransferState *state = m_pTransferModel->get(transferId);
    if (!state) {
        return;
    }

    m_pTransferQueue->updateProgress(transferId,
                                     state->transferredBytes,
                                     state->totalBytes,
                                     state->currentSpeedBps,
                                     FaTransferModel::formatEta(state->totalBytes - state->transferredBytes,
                                                                state->currentSpeedBps));
    m_pTransferQueue->updateStatus(transferId, state->status);
}

void FaClientMainWindow::slotReconnectStateChanged(bool isReconnecting, int countdownSec)
{
    m_pConnectionBar->setReconnectState(isReconnecting, countdownSec);
}

void FaClientMainWindow::setConnectionInputsEnabled(bool enabled)
{
    m_pConnectionBar->setInputsEnabled(enabled);
}

void FaClientMainWindow::fillNodeTable(QTableWidget *table, const QJsonArray &nodes)
{
    table->setRowCount(nodes.size());
    for (int i = 0; i < nodes.size(); ++i) {
        const QJsonObject node = nodes.at(i).toObject();
        setItem(table, i, 0, jsonString(node, QStringLiteral("node_id")));
        setItem(table, i, 1, jsonString(node, QStringLiteral("node_name")));
        setItem(table, i, 2, jsonString(node, QStringLiteral("node_type")));
        setItem(table, i, 3, jsonString(node, QStringLiteral("status")));
        if (table == m_pNodeTreeTable) {
            setItem(table, i, 1, jsonString(node, QStringLiteral("parent_node_id")));
            setItem(table, i, 2, jsonString(node, QStringLiteral("root_gateway_id")));
            setItem(table, i, 3, jsonString(node, QStringLiteral("node_type")));
            setItem(table, i, 4, jsonString(node, QStringLiteral("status")));
            setItem(table, i, 5, jsonString(node, QStringLiteral("route_path")));
        } else {
            setItem(table, i, 4, jsonString(node, QStringLiteral("route_path")));
        }
    }
}

void FaClientMainWindow::fillRepoTable(const QJsonArray &repos)
{
    m_pRepoTable->setRowCount(repos.size());
    for (int i = 0; i < repos.size(); ++i) {
        const QJsonObject repo = repos.at(i).toObject();
        setItem(m_pRepoTable, i, 0, jsonString(repo, QStringLiteral("repo_id")));
        setItem(m_pRepoTable, i, 1, jsonString(repo, QStringLiteral("repo_name")));
        setItem(m_pRepoTable, i, 2, jsonString(repo, QStringLiteral("owner_node_id")));
        setItem(m_pRepoTable, i, 3, jsonString(repo, QStringLiteral("repo_status")));
        setItem(m_pRepoTable, i, 4, jsonString(repo, QStringLiteral("share_path")));
    }
    if (!repos.isEmpty()) {
        m_pRepoIdEdit->setText(jsonString(repos.at(0).toObject(), QStringLiteral("repo_id")));
    }
}

void FaClientMainWindow::fillBrowseTable(const QJsonArray &entries)
{
    m_pBrowseTable->setRowCount(entries.size());
    for (int i = 0; i < entries.size(); ++i) {
        const QJsonObject entry = entries.at(i).toObject();
        setItem(m_pBrowseTable, i, 0, jsonString(entry, QStringLiteral("name")));
        setItem(m_pBrowseTable, i, 1, jsonString(entry, QStringLiteral("type")));
        setItem(m_pBrowseTable, i, 2, jsonString(entry, QStringLiteral("size")));
        setItem(m_pBrowseTable, i, 3, jsonString(entry, QStringLiteral("path")));
    }
}

quint64 FaClientMainWindow::repoIdFromUi() const
{
    bool ok = false;
    quint64 repoId = m_pRepoIdEdit->text().toULongLong(&ok);
    if (ok && repoId > 0) {
        return repoId;
    }

    const QList<QTableWidgetItem *> selectedItems = m_pRepoTable->selectedItems();
    if (!selectedItems.isEmpty()) {
        const int row = selectedItems.first()->row();
        if (m_pRepoTable->item(row, 0)) {
            repoId = m_pRepoTable->item(row, 0)->text().toULongLong(&ok);
            if (ok) {
                return repoId;
            }
        }
    }
    return 0;
}

void FaClientMainWindow::createTransferWithMode(const QString &transferMode, const QString &sourcePath,
                                                 const QString &targetPath, const QString &targetNodeId, int chunkSize)
{
    const QFileInfo sourceInfo(sourcePath);
    if (sourcePath.isEmpty() || !sourceInfo.exists() || !sourceInfo.isFile()) {
        if (hasArgument(QStringLiteral("--auto-transfer"))) {
            FaLogger::warn(QStringLiteral("auto transfer source file is not readable: %1").arg(sourcePath));
            return;
        }
        QMessageBox::warning(this, QStringLiteral("创建传输任务"), QStringLiteral("请选择可读取的源文件。"));
        return;
    }
    if (targetPath.isEmpty()) {
        if (hasArgument(QStringLiteral("--auto-transfer"))) {
            FaLogger::warn(QStringLiteral("auto transfer target path is empty"));
            return;
        }
        QMessageBox::warning(this, QStringLiteral("创建传输任务"), QStringLiteral("请输入目标路径。"));
        return;
    }
    if (targetNodeId.isEmpty()) {
        if (hasArgument(QStringLiteral("--auto-transfer"))) {
            FaLogger::warn(QStringLiteral("auto transfer target node id is empty"));
            return;
        }
        QMessageBox::warning(this, QStringLiteral("创建传输任务"), QStringLiteral("请输入目标节点 ID。"));
        return;
    }

    m_pClient->createTransfer(targetNodeId, sourcePath, targetPath, transferMode, chunkSize);
}

QString FaClientMainWindow::argumentValue(const QString &prefix) const
{
    const QString optionName = prefix.endsWith(QLatin1Char('=')) ? prefix.left(prefix.size() - 1) : QString();
    for (int i = 0; i < m_listArguments.size(); ++i) {
        const QString argument = m_listArguments.at(i);
        if (argument.startsWith(prefix)) {
            const QString inlineValue = argument.mid(prefix.size());
            if (!inlineValue.isEmpty() || optionName.isEmpty()) {
                return inlineValue;
            }
            if (i + 1 < m_listArguments.size()) {
                return m_listArguments.at(i + 1);
            }
            return QString();
        }
        if (!optionName.isEmpty() && argument == optionName && i + 1 < m_listArguments.size()) {
            return m_listArguments.at(i + 1);
        }
    }
    return QString();
}

int FaClientMainWindow::argumentIntValue(const QString &prefix, int fallback) const
{
    bool ok = false;
    const int value = argumentValue(prefix).toInt(&ok);
    return ok ? value : fallback;
}

bool FaClientMainWindow::hasArgument(const QString &argument) const
{
    return m_listArguments.contains(argument);
}

void FaClientMainWindow::scheduleAutoRepoActions()
{
    const int baseDelayMs = argumentIntValue(QStringLiteral("--auto-repo-delay-ms="), 800);
    if (hasArgument(QStringLiteral("--auto-repo-register")) && !m_bAutoRepoRegisterSent) {
        m_bAutoRepoRegisterSent = true;
        QTimer::singleShot(baseDelayMs, this, [this]() {
            const QString repoName = argumentValue(QStringLiteral("--repo-name="));
            const QString repoPath = argumentValue(QStringLiteral("--repo-path="));
            const QString scopeType = argumentValue(QStringLiteral("--repo-scope-type="));
            const QString scopeValue = argumentValue(QStringLiteral("--repo-scope-value="));
            FaLogger::info(QStringLiteral("auto repo register name=%1 path=%2 scope=%3 value=%4")
                               .arg(repoName, repoPath, scopeType, scopeValue));
            m_pClient->registerRepository(repoName, repoPath, scopeType, scopeValue);
        });
    }

    if (hasArgument(QStringLiteral("--auto-repo-list")) && !m_bAutoRepoListSent) {
        m_bAutoRepoListSent = true;
        QTimer::singleShot(baseDelayMs + argumentIntValue(QStringLiteral("--auto-repo-list-delay-ms="), 1200),
                           this,
                           [this]() {
                               const QString keyword = argumentValue(QStringLiteral("--repo-list-keyword="));
                               FaLogger::info(QStringLiteral("auto repo list request keyword=%1").arg(keyword));
                               m_pClient->requestRepoList(keyword);
                           });
    }

    if (hasArgument(QStringLiteral("--auto-repo-browse")) && !m_bAutoRepoBrowseSent) {
        m_bAutoRepoBrowseSent = true;
        QTimer::singleShot(baseDelayMs + argumentIntValue(QStringLiteral("--auto-repo-browse-delay-ms="), 1600),
                           this,
                           [this]() {
                               bool ok = false;
                               const quint64 repoId = argumentValue(QStringLiteral("--repo-id=")).toULongLong(&ok);
                               if (!ok || repoId == 0) {
                                   FaLogger::warn(QStringLiteral("auto repo browse skipped because --repo-id is missing"));
                                   return;
                               }
                               const QString browsePath = argumentValue(QStringLiteral("--repo-browse-path=")).isEmpty()
                                   ? QStringLiteral("/")
                                   : argumentValue(QStringLiteral("--repo-browse-path="));
                               FaLogger::info(QStringLiteral("auto repo browse repo_id=%1 path=%2").arg(repoId).arg(browsePath));
                               m_pClient->requestRepoBrowse(repoId, browsePath);
                           });
    }

    if (hasArgument(QStringLiteral("--auto-repo-download")) && !m_bAutoRepoDownloadSent) {
        m_bAutoRepoDownloadSent = true;
        QTimer::singleShot(baseDelayMs + argumentIntValue(QStringLiteral("--auto-repo-download-delay-ms="), 2000),
                           this,
                           [this]() {
                               bool ok = false;
                               const quint64 repoId = argumentValue(QStringLiteral("--repo-id=")).toULongLong(&ok);
                               if (!ok || repoId == 0) {
                                   FaLogger::warn(QStringLiteral("auto repo download skipped because --repo-id is missing"));
                                   return;
                               }
                               const QString repoPath = argumentValue(QStringLiteral("--repo-download-path=")).isEmpty()
                                   ? argumentValue(QStringLiteral("--repo-browse-path="))
                                   : argumentValue(QStringLiteral("--repo-download-path="));
                               const QString targetPath = argumentValue(QStringLiteral("--repo-download-target=")).isEmpty()
                                   ? m_pTransferTargetPathEdit->text()
                                   : argumentValue(QStringLiteral("--repo-download-target="));
                               const QString mode = argumentValue(QStringLiteral("--transfer-mode=")).compare(QStringLiteral("SERVER_CACHE"), Qt::CaseInsensitive) == 0
                                   ? QStringLiteral("SERVER_CACHE")
                                   : QStringLiteral("RELAY");
                               FaLogger::info(QStringLiteral("auto repo download repo_id=%1 path=%2 target=%3 mode=%4")
                                                  .arg(repoId)
                                                  .arg(repoPath, targetPath, mode));
                               m_pClient->createRepoDownload(repoId,
                                                            repoPath.isEmpty() ? QStringLiteral("/") : repoPath,
                                                            targetPath,
                                                            mode,
                                                            m_pTransferChunkSizeSpin->value());
                           });
    }
}

void FaClientMainWindow::scheduleAutoBrowseActions()
{
    if (!hasArgument(QStringLiteral("--auto-browse-list")) || m_bAutoBrowseListSent) {
        return;
    }

    m_bAutoBrowseListSent = true;
    QTimer::singleShot(argumentIntValue(QStringLiteral("--auto-browse-delay-ms="), 1000),
                       this,
                       [this]() {
                           const QString targetNodeId = argumentValue(QStringLiteral("--browse-target=")).isEmpty()
                               ? m_pConnectionBar->targetNodeId()
                               : argumentValue(QStringLiteral("--browse-target="));
                           const QString browsePath = argumentValue(QStringLiteral("--browse-path="));
                           FaLogger::info(QStringLiteral("auto browse list target=%1 path=%2")
                                              .arg(targetNodeId, browsePath));
                           m_pClient->requestBrowseList(targetNodeId, browsePath);
                       });
}

} // 命名空间 Client
} // 命名空间 FileAuto
