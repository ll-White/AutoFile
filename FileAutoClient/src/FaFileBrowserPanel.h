#pragma once

#include <QJsonArray>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QWidget>

namespace FileAuto {
namespace Client {

class FaFileListView;

// FaFileBrowserPanel：双栏文件浏览器。
// 左侧为本地文件系统，右侧为目标节点目录，支持批量选择上传/下载。
class FaFileBrowserPanel : public QWidget
{
    Q_OBJECT

public:
    explicit FaFileBrowserPanel(QWidget *parent = nullptr);

    // 更新右侧远程目录内容。
    void updateRemoteEntries(const QJsonArray &entries, const QString &path);

    // 设置/获取目标节点ID。
    void setTargetNodeId(const QString &nodeId);
    QString targetNodeId() const;

signals:
    // 上传请求（本地路径列表 + 远程目标目录 + 传输模式 + 分块大小）。
    void sigUploadRequested(const QStringList &localPaths, const QString &remoteTargetDir,
                            const QString &transferMode, int chunkSize);
    // 下载请求（远程路径列表 + 本地目标目录 + 传输模式 + 分块大小）。
    void sigDownloadRequested(const QStringList &remotePaths, const QString &localTargetDir,
                              const QString &transferMode, int chunkSize);
    // 请求浏览远程目录。
    void sigBrowseRequested(const QString &targetNodeId, const QString &path);

private slots:
    void slotUploadClicked();
    void slotDownloadClicked();
    void slotLocalDirDoubleClicked(const QString &dirPath);
    void slotRemoteDirDoubleClicked(const QString &dirPath);
    void slotRemotePathChanged(const QString &path);

private:
    // 左侧本地文件视图。
    FaFileListView *m_pLocalView = nullptr;
    // 右侧远程文件视图。
    FaFileListView *m_pRemoteView = nullptr;
    // 分割器。
    QSplitter *m_pSplitter = nullptr;
    // 目标节点ID输入。
    QLineEdit *m_pTargetNodeEdit = nullptr;
    // 上传按钮。
    QPushButton *m_pUploadButton = nullptr;
    // 下载按钮。
    QPushButton *m_pDownloadButton = nullptr;
    // 传输模式选择。
    QPushButton *m_pRelayButton = nullptr;
    QPushButton *m_pCacheButton = nullptr;
    // 分块大小选择。
    QLineEdit *m_pChunkSizeEdit = nullptr;
    // 当前传输模式。
    QString m_strTransferMode = QStringLiteral("RELAY");
    // 当前分块大小。
    int m_nChunkSize = 1024 * 1024;

    void buildUi();
};

} // 命名空间 Client
} // 命名空间 FileAuto
