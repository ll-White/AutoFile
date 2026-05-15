#pragma once

#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>

namespace FileAuto {
namespace Client {

// FaFileListView：单侧文件列表控件。
// 用于本地文件系统或远程节点目录浏览，带路径导航和复选选择。
class FaFileListView : public QWidget
{
    Q_OBJECT

public:
    explicit FaFileListView(const QString &title, bool isLocal, QWidget *parent = nullptr);

    // 填充本地目录内容。
    void populateLocal(const QString &path);
    // 填充远程浏览结果。
    void populateRemote(const QJsonArray &entries, const QString &path);
    // 获取当前路径。
    QString currentPath() const;
    // 获取选中的文件路径列表。
    QStringList selectedPaths() const;
    // 获取选中文件名列表。
    QStringList selectedNames() const;
    // 清空列表。
    void clear();

signals:
    // 路径变化。
    void sigPathChanged(const QString &path);
    // 双击进入目录。
    void sigDoubleClickedDir(const QString &dirPath);
    // 选择变化。
    void sigSelectionChanged();

private slots:
    void slotNavigateUp();
    void slotPathEditReturnPressed();
    void slotItemDoubleClicked(QTreeWidgetItem *item, int column);
    void slotItemSelectionChanged();

private:
    // 路径导航栏。
    QLineEdit *m_pPathEdit = nullptr;
    // 上级目录按钮。
    QPushButton *m_pUpButton = nullptr;
    // 文件树形控件。
    QTreeWidget *m_pTree = nullptr;
    // 状态标签（文件数/选中数）。
    QLabel *m_pStatusLabel = nullptr;
    // 是否为本地模式。
    bool m_bIsLocal = false;
    // 当前路径。
    QString m_strCurrentPath;

    // 添加目录项。
    void addDirectoryItem(const QString &name, const QString &path);
    // 添加文件项。
    void addFileItem(const QString &name, const QString &path, const QString &sizeStr);
    // 更新状态标签。
    void updateStatusLabel();
    // 从树项中收集选中路径。
    void collectSelectedPaths(QTreeWidgetItem *item, QStringList *paths) const;
};

} // 命名空间 Client
} // 命名空间 FileAuto
