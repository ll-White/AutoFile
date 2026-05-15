#include "FaFileBrowserPanel.h"
#include "FaFileListView.h"

#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QVBoxLayout>

namespace FileAuto {
namespace Client {

FaFileBrowserPanel::FaFileBrowserPanel(QWidget *parent)
    : QWidget(parent)
{
    buildUi();
}

void FaFileBrowserPanel::buildUi()
{
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(4, 4, 4, 4);

    // 工具栏
    auto *toolbar = new QHBoxLayout;
    m_pTargetNodeEdit = new QLineEdit(this);
    m_pTargetNodeEdit->setPlaceholderText(QStringLiteral("目标节点ID"));
    m_pTargetNodeEdit->setFixedWidth(180);
    toolbar->addWidget(new QLabel(QStringLiteral("目标节点:"), this));
    toolbar->addWidget(m_pTargetNodeEdit);

    toolbar->addWidget(new QLabel(QStringLiteral("模式:"), this));
    m_pRelayButton = new QPushButton(QStringLiteral("RELAY"), this);
    m_pRelayButton->setCheckable(true);
    m_pRelayButton->setChecked(true);
    m_pRelayButton->setFixedWidth(80);
    m_pCacheButton = new QPushButton(QStringLiteral("CACHE"), this);
    m_pCacheButton->setCheckable(true);
    m_pCacheButton->setFixedWidth(80);
    toolbar->addWidget(m_pRelayButton);
    toolbar->addWidget(m_pCacheButton);

    toolbar->addWidget(new QLabel(QStringLiteral("分块:"), this));
    m_pChunkSizeEdit = new QLineEdit(QStringLiteral("1024"), this);
    m_pChunkSizeEdit->setFixedWidth(80);
    toolbar->addWidget(m_pChunkSizeEdit);

    m_pUploadButton = new QPushButton(QStringLiteral("↑ 上传选中"), this);
    m_pUploadButton->setFixedWidth(110);
    m_pDownloadButton = new QPushButton(QStringLiteral("↓ 下载选中"), this);
    m_pDownloadButton->setFixedWidth(110);
    toolbar->addWidget(m_pUploadButton);
    toolbar->addWidget(m_pDownloadButton);
    toolbar->addStretch();
    mainLayout->addLayout(toolbar);

    connect(m_pRelayButton, &QPushButton::clicked, [this]() {
        m_pRelayButton->setChecked(true);
        m_pCacheButton->setChecked(false);
        m_strTransferMode = QStringLiteral("RELAY");
    });
    connect(m_pCacheButton, &QPushButton::clicked, [this]() {
        m_pCacheButton->setChecked(true);
        m_pRelayButton->setChecked(false);
        m_strTransferMode = QStringLiteral("SERVER_CACHE");
    });

    // 双栏分割器
    m_pSplitter = new QSplitter(Qt::Horizontal, this);
    m_pLocalView = new FaFileListView(QStringLiteral("本地文件"), true, m_pSplitter);
    m_pRemoteView = new FaFileListView(QStringLiteral("远程目录"), false, m_pSplitter);
    m_pSplitter->setStretchFactor(0, 1);
    m_pSplitter->setStretchFactor(1, 1);
    mainLayout->addWidget(m_pSplitter);

    // 初始化本地目录
    m_pLocalView->populateLocal(QDir::currentPath());

    // 信号连接
    connect(m_pUploadButton, &QPushButton::clicked, this, &FaFileBrowserPanel::slotUploadClicked);
    connect(m_pDownloadButton, &QPushButton::clicked, this, &FaFileBrowserPanel::slotDownloadClicked);
    connect(m_pLocalView, &FaFileListView::sigDoubleClickedDir, this, &FaFileBrowserPanel::slotLocalDirDoubleClicked);
    connect(m_pRemoteView, &FaFileListView::sigDoubleClickedDir, this, &FaFileBrowserPanel::slotRemoteDirDoubleClicked);
    connect(m_pRemoteView, &FaFileListView::sigPathChanged, this, &FaFileBrowserPanel::slotRemotePathChanged);
}

void FaFileBrowserPanel::updateRemoteEntries(const QJsonArray &entries, const QString &path)
{
    m_pRemoteView->populateRemote(entries, path);
}

void FaFileBrowserPanel::setTargetNodeId(const QString &nodeId)
{
    m_pTargetNodeEdit->setText(nodeId);
}

QString FaFileBrowserPanel::targetNodeId() const
{
    return m_pTargetNodeEdit->text().trimmed();
}

void FaFileBrowserPanel::slotUploadClicked()
{
    const QStringList localPaths = m_pLocalView->selectedPaths();
    if (localPaths.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先在左侧选择要上传的文件"));
        return;
    }

    const QString targetNode = m_pTargetNodeEdit->text().trimmed();
    if (targetNode.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("请指定目标节点ID"));
        return;
    }

    const QString remoteDir = m_pRemoteView->currentPath().isEmpty()
        ? QStringLiteral("/")
        : m_pRemoteView->currentPath();

    bool ok = false;
    const int chunkSize = m_pChunkSizeEdit->text().toInt(&ok);
    const int effectiveChunkSize = (ok && chunkSize >= 1024 && chunkSize <= 16 * 1024 * 1024)
        ? chunkSize : 1024 * 1024;

    emit sigUploadRequested(localPaths, remoteDir, m_strTransferMode, effectiveChunkSize);
}

void FaFileBrowserPanel::slotDownloadClicked()
{
    const QStringList remotePaths = m_pRemoteView->selectedPaths();
    if (remotePaths.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先在右侧选择要下载的文件"));
        return;
    }

    const QString targetNode = m_pTargetNodeEdit->text().trimmed();
    if (targetNode.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("请指定目标节点ID"));
        return;
    }

    const QString localDir = m_pLocalView->currentPath();
    if (localDir.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("请在左侧选择本地目标目录"));
        return;
    }

    bool ok = false;
    const int chunkSize = m_pChunkSizeEdit->text().toInt(&ok);
    const int effectiveChunkSize = (ok && chunkSize >= 1024 && chunkSize <= 16 * 1024 * 1024)
        ? chunkSize : 1024 * 1024;

    emit sigDownloadRequested(remotePaths, localDir, m_strTransferMode, effectiveChunkSize);
}

void FaFileBrowserPanel::slotLocalDirDoubleClicked(const QString &dirPath)
{
    // 已在 FaFileListView 内部处理导航
    Q_UNUSED(dirPath);
}

void FaFileBrowserPanel::slotRemoteDirDoubleClicked(const QString &dirPath)
{
    const QString targetNode = m_pTargetNodeEdit->text().trimmed();
    if (targetNode.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("错误"), QStringLiteral("请先指定目标节点ID"));
        return;
    }
    emit sigBrowseRequested(targetNode, dirPath);
}

void FaFileBrowserPanel::slotRemotePathChanged(const QString &path)
{
    const QString targetNode = m_pTargetNodeEdit->text().trimmed();
    if (!targetNode.isEmpty() && !path.isEmpty()) {
        emit sigBrowseRequested(targetNode, path);
    }
}

} // 命名空间 Client
} // 命名空间 FileAuto
