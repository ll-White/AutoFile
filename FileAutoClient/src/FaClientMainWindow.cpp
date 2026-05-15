#include "FaClientMainWindow.h"

#include "FaTcpClient.h"
#include "log/FaLogger.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonValue>
#include <QtCore/QTimer>
#include <QtCore/QVariant>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QFormLayout>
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
    resize(1120, 720);

    QWidget *central = new QWidget(this);
    QVBoxLayout *rootLayout = new QVBoxLayout(central);

    QGroupBox *connectionBox = new QGroupBox(QStringLiteral("连接"), central);
    QGridLayout *connectionLayout = new QGridLayout(connectionBox);

    m_pHostEdit = new QLineEdit(argumentValue(QStringLiteral("--host=")).isEmpty()
                                   ? (m_listArguments.size() >= 2 ? m_listArguments.at(1) : QStringLiteral("127.0.0.1"))
                                   : argumentValue(QStringLiteral("--host=")),
                               connectionBox);
    m_pPortSpin = new QSpinBox(connectionBox);
    m_pPortSpin->setRange(1, 65535);
    bool portOk = false;
    const int optionPort = argumentValue(QStringLiteral("--port=")).toInt(&portOk);
    if (portOk && optionPort > 0 && optionPort <= 65535) {
        m_pPortSpin->setValue(optionPort);
    } else {
        const int positionalPort = m_listArguments.size() >= 3 ? m_listArguments.at(2).toInt(&portOk) : 0;
        m_pPortSpin->setValue(portOk ? positionalPort : 29300);
    }
    m_pNodeIdEdit = new QLineEdit(argumentValue(QStringLiteral("--node-id=")), connectionBox);
    m_pTargetNodeEdit = new QLineEdit(argumentValue(QStringLiteral("--target-node=")), connectionBox);
    m_pConnectButton = new QPushButton(QStringLiteral("连接"), connectionBox);
    m_pStatusLabel = new QLabel(QStringLiteral("未连接"), connectionBox);
    m_pSessionLabel = new QLabel(QStringLiteral("session: -"), connectionBox);

    connectionLayout->addWidget(new QLabel(QStringLiteral("地址"), connectionBox), 0, 0);
    connectionLayout->addWidget(m_pHostEdit, 0, 1);
    connectionLayout->addWidget(new QLabel(QStringLiteral("端口"), connectionBox), 0, 2);
    connectionLayout->addWidget(m_pPortSpin, 0, 3);
    connectionLayout->addWidget(new QLabel(QStringLiteral("节点"), connectionBox), 1, 0);
    connectionLayout->addWidget(m_pNodeIdEdit, 1, 1);
    connectionLayout->addWidget(new QLabel(QStringLiteral("目标"), connectionBox), 1, 2);
    connectionLayout->addWidget(m_pTargetNodeEdit, 1, 3);
    connectionLayout->addWidget(m_pConnectButton, 0, 4, 2, 1);
    connectionLayout->addWidget(m_pStatusLabel, 0, 5);
    connectionLayout->addWidget(m_pSessionLabel, 1, 5);

    QGroupBox *optionsBox = new QGroupBox(QStringLiteral("演示流程"), central);
    QGridLayout *optionsLayout = new QGridLayout(optionsBox);
    m_pReportChildrenCheck = new QCheckBox(QStringLiteral("子节点"), optionsBox);
    m_pDemoTransferCheck = new QCheckBox(QStringLiteral("RELAY 传输"), optionsBox);
    m_pServerCacheCheck = new QCheckBox(QStringLiteral("SERVER_CACHE"), optionsBox);
    m_pResumeCheck = new QCheckBox(QStringLiteral("断点续传"), optionsBox);
    m_pSparseResumeCheck = new QCheckBox(QStringLiteral("稀疏恢复"), optionsBox);
    m_pReconnectResumeCheck = new QCheckBox(QStringLiteral("重连恢复"), optionsBox);
    m_pRetryCheck = new QCheckBox(QStringLiteral("ACK 重试"), optionsBox);
    m_pRetryFailCheck = new QCheckBox(QStringLiteral("重试失败"), optionsBox);
    m_pCacheRetryCheck = new QCheckBox(QStringLiteral("缓存下载重试"), optionsBox);
    m_pCacheUploadRetryCheck = new QCheckBox(QStringLiteral("缓存上传重试"), optionsBox);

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

    QTabWidget *tabs = new QTabWidget(central);

    QWidget *nodesPage = new QWidget(tabs);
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
    tabs->addTab(nodesPage, QStringLiteral("节点"));

    QWidget *reposPage = new QWidget(tabs);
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
    tabs->addTab(reposPage, QStringLiteral("仓库/浏览"));

    QWidget *transfersPage = new QWidget(tabs);
    QWidget *transferToolbar = new QWidget(transfersPage);
    QGridLayout *transferToolbarLayout = new QGridLayout(transferToolbar);
    transferToolbarLayout->setContentsMargins(0, 0, 0, 0);
    m_pTransferSourcePathEdit = new QLineEdit(transferToolbar);
    m_pTransferSourcePathEdit->setText(QDir::toNativeSeparators(argumentValue(QStringLiteral("--transfer-source="))));
    m_pTransferTargetPathEdit = new QLineEdit(transferToolbar);
    m_pTransferTargetPathEdit->setText(QDir::toNativeSeparators(argumentValue(QStringLiteral("--transfer-target-path="))));
    m_pTransferChunkSizeSpin = new QSpinBox(transferToolbar);
    m_pTransferChunkSizeSpin->setRange(1024, 16 * 1024 * 1024);
    m_pTransferChunkSizeSpin->setSingleStep(1024);
    m_pTransferChunkSizeSpin->setValue(argumentIntValue(QStringLiteral("--transfer-chunk-size="), 1024 * 1024));
    m_pChooseTransferSourceButton = new QPushButton(QStringLiteral("选择文件"), transferToolbar);
    m_pCreateRelayTransferButton = new QPushButton(QStringLiteral("创建 RELAY 任务"), transferToolbar);
    m_pCreateCacheTransferButton = new QPushButton(QStringLiteral("创建 SERVER_CACHE 任务"), transferToolbar);
    transferToolbarLayout->addWidget(new QLabel(QStringLiteral("源文件"), transferToolbar), 0, 0);
    transferToolbarLayout->addWidget(m_pTransferSourcePathEdit, 0, 1);
    transferToolbarLayout->addWidget(m_pChooseTransferSourceButton, 0, 2);
    transferToolbarLayout->addWidget(new QLabel(QStringLiteral("目标路径"), transferToolbar), 1, 0);
    transferToolbarLayout->addWidget(m_pTransferTargetPathEdit, 1, 1, 1, 2);
    transferToolbarLayout->addWidget(new QLabel(QStringLiteral("分块"), transferToolbar), 0, 3);
    transferToolbarLayout->addWidget(m_pTransferChunkSizeSpin, 0, 4);
    transferToolbarLayout->addWidget(m_pCreateRelayTransferButton, 1, 3);
    transferToolbarLayout->addWidget(m_pCreateCacheTransferButton, 1, 4);
    transferToolbarLayout->setColumnStretch(1, 1);
    m_pTransferTable = new QTableWidget(transfersPage);
    setHeaders(m_pTransferTable, QStringList() << QStringLiteral("传输 ID") << QStringLiteral("模式") << QStringLiteral("源") << QStringLiteral("目标") << QStringLiteral("状态") << QStringLiteral("文件") << QStringLiteral("大小"));
    QVBoxLayout *transfersLayout = new QVBoxLayout(transfersPage);
    transfersLayout->addWidget(transferToolbar);
    transfersLayout->addWidget(m_pTransferTable);
    tabs->addTab(transfersPage, QStringLiteral("传输"));

    m_pLogEdit = new QTextEdit(tabs);
    m_pLogEdit->setReadOnly(true);
    tabs->addTab(m_pLogEdit, QStringLiteral("日志"));

    rootLayout->addWidget(connectionBox);
    rootLayout->addWidget(optionsBox);
    rootLayout->addWidget(tabs, 1);
    setCentralWidget(central);

    connect(m_pConnectButton, &QPushButton::clicked, this, &FaClientMainWindow::slotConnectClicked);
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
}

void FaClientMainWindow::slotConnectClicked()
{
    setConnectionInputsEnabled(false);
    m_pClient->start(m_pHostEdit->text(),
                    static_cast<quint16>(m_pPortSpin->value()),
                    m_pReportChildrenCheck->isChecked(),
                    m_pNodeIdEdit->text(),
                    m_pTargetNodeEdit->text(),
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

void FaClientMainWindow::slotRefreshNodesClicked()
{
    m_pClient->requestOnlineNodes();
    m_pClient->requestNodeTree();
}

void FaClientMainWindow::slotBrowseRootsClicked()
{
    const QString target = m_pTargetNodeEdit->text().isEmpty() ? m_pNodeIdEdit->text() : m_pTargetNodeEdit->text();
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
    createTransferWithMode(QStringLiteral("RELAY"));
}

void FaClientMainWindow::slotCreateCacheTransferClicked()
{
    createTransferWithMode(QStringLiteral("SERVER_CACHE"));
}

void FaClientMainWindow::slotStatusChanged(const QString &status)
{
    m_pStatusLabel->setText(status);
}

void FaClientMainWindow::slotLogMessage(const QString &message)
{
    m_pLogEdit->append(QStringLiteral("[%1] %2")
                          .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")),
                               message));
}

void FaClientMainWindow::slotRegistered(const QString &nodeId, const QString &sessionId)
{
    m_pNodeIdEdit->setText(nodeId);
    m_pSessionLabel->setText(QStringLiteral("session: %1").arg(sessionId));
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
            createTransferWithMode(mode);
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
    upsertTransferRow(transfer);
}

void FaClientMainWindow::setConnectionInputsEnabled(bool enabled)
{
    m_pHostEdit->setEnabled(enabled);
    m_pPortSpin->setEnabled(enabled);
    m_pNodeIdEdit->setEnabled(enabled);
    m_pTargetNodeEdit->setEnabled(enabled);
    m_pConnectButton->setEnabled(enabled);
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

void FaClientMainWindow::upsertTransferRow(const QJsonObject &transfer)
{
    const QString transferId = jsonString(transfer, QStringLiteral("transfer_id"));
    if (transferId.isEmpty()) {
        return;
    }

    int row = -1;
    for (int i = 0; i < m_pTransferTable->rowCount(); ++i) {
        if (m_pTransferTable->item(i, 0) && m_pTransferTable->item(i, 0)->text() == transferId) {
            row = i;
            break;
        }
    }
    if (row < 0) {
        row = m_pTransferTable->rowCount();
        m_pTransferTable->insertRow(row);
    }

    setItem(m_pTransferTable, row, 0, transferId);
    setItem(m_pTransferTable, row, 1, jsonString(transfer, QStringLiteral("transfer_mode")));
    setItem(m_pTransferTable, row, 2, jsonString(transfer, QStringLiteral("source_node_id")));
    setItem(m_pTransferTable, row, 3, jsonString(transfer, QStringLiteral("target_node_id")));
    setItem(m_pTransferTable, row, 4, jsonString(transfer, QStringLiteral("task_status")));
    setItem(m_pTransferTable, row, 5, jsonString(transfer, QStringLiteral("file_name")));
    setItem(m_pTransferTable, row, 6, jsonString(transfer, QStringLiteral("file_size")));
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

void FaClientMainWindow::createTransferWithMode(const QString &transferMode)
{
    const QString sourcePath = m_pTransferSourcePathEdit->text().trimmed();
    const QString targetPath = m_pTransferTargetPathEdit->text().trimmed();
    const QString targetNodeId = m_pTargetNodeEdit->text().trimmed();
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

    m_pClient->createTransfer(targetNodeId,
                             sourcePath,
                             targetPath,
                             transferMode,
                             m_pTransferChunkSizeSpin->value());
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
                               ? m_pTargetNodeEdit->text()
                               : argumentValue(QStringLiteral("--browse-target="));
                           const QString browsePath = argumentValue(QStringLiteral("--browse-path="));
                           FaLogger::info(QStringLiteral("auto browse list target=%1 path=%2")
                                              .arg(targetNodeId, browsePath));
                           m_pClient->requestBrowseList(targetNodeId, browsePath);
                       });
}

} // 命名空间 Client
} // 命名空间 FileAuto
