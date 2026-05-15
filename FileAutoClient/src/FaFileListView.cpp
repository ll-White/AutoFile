#include "FaFileListView.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>

namespace FileAuto {
namespace Client {

FaFileListView::FaFileListView(const QString &title, bool isLocal, QWidget *parent)
    : QWidget(parent)
    , m_bIsLocal(isLocal)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    // 标题
    auto *titleLayout = new QHBoxLayout;
    auto *titleLabel = new QLabel(title);
    titleLabel->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 13px;"));
    titleLayout->addWidget(titleLabel);
    titleLayout->addStretch();
    layout->addLayout(titleLayout);

    // 路径导航
    auto *pathLayout = new QHBoxLayout;
    m_pPathEdit = new QLineEdit(this);
    m_pPathEdit->setPlaceholderText(isLocal ? QStringLiteral("本地路径") : QStringLiteral("远程路径"));
    connect(m_pPathEdit, &QLineEdit::returnPressed, this, &FaFileListView::slotPathEditReturnPressed);
    m_pUpButton = new QPushButton(QStringLiteral(".."), this);
    m_pUpButton->setFixedWidth(40);
    m_pUpButton->setToolTip(QStringLiteral("上级目录"));
    connect(m_pUpButton, &QPushButton::clicked, this, &FaFileListView::slotNavigateUp);
    pathLayout->addWidget(m_pUpButton);
    pathLayout->addWidget(m_pPathEdit);
    layout->addLayout(pathLayout);

    // 文件树
    m_pTree = new QTreeWidget(this);
    m_pTree->setHeaderLabels(QStringList() << QStringLiteral("名称") << QStringLiteral("大小") << QStringLiteral("修改时间"));
    m_pTree->setColumnWidth(0, 280);
    m_pTree->setColumnWidth(1, 80);
    m_pTree->setColumnWidth(2, 140);
    m_pTree->setSelectionMode(QAbstractItemView::NoSelection);
    m_pTree->setRootIsDecorated(false);
    m_pTree->setAlternatingRowColors(true);
    connect(m_pTree, &QTreeWidget::itemDoubleClicked, this, &FaFileListView::slotItemDoubleClicked);
    connect(m_pTree, &QTreeWidget::itemSelectionChanged, this, &FaFileListView::slotItemSelectionChanged);
    layout->addWidget(m_pTree);

    // 状态
    m_pStatusLabel = new QLabel(this);
    layout->addWidget(m_pStatusLabel);
}

void FaFileListView::populateLocal(const QString &path)
{
    clear();
    m_strCurrentPath = path;
    m_pPathEdit->setText(path);

    QDir dir(path);
    const QFileInfoList entries = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Readable, QDir::DirsFirst);

    int dirCount = 0;
    int fileCount = 0;
    for (const QFileInfo &info : entries) {
        if (info.isDir()) {
            addDirectoryItem(info.fileName(), info.absoluteFilePath());
            ++dirCount;
        } else if (info.isFile()) {
            const QString sizeStr = info.size() < 1024
                ? QStringLiteral("%1 B").arg(info.size())
                : info.size() < 1024 * 1024
                    ? QStringLiteral("%1 KB").arg(info.size() / 1024.0, 0, 'f', 1)
                    : QStringLiteral("%1 MB").arg(info.size() / (1024.0 * 1024.0), 0, 'f', 1);
            addFileItem(info.fileName(), info.absoluteFilePath(), sizeStr);
            ++fileCount;
        }
    }

    updateStatusLabel();
}

void FaFileListView::populateRemote(const QJsonArray &entries, const QString &path)
{
    clear();
    m_strCurrentPath = path;
    m_pPathEdit->setText(path);

    int dirCount = 0;
    int fileCount = 0;

    // 先添加目录
    for (const QJsonValue &value : entries) {
        const QJsonObject obj = value.toObject();
        const QString entryType = obj.value(QStringLiteral("entry_type")).toString();
        if (entryType == QLatin1String("dir") || entryType == QLatin1String("directory")) {
            const QString name = obj.value(QStringLiteral("entry_name")).toString();
            const QString entryPath = obj.value(QStringLiteral("entry_path")).toString();
            addDirectoryItem(name, entryPath);
            ++dirCount;
        }
    }

    // 再添加文件
    for (const QJsonValue &value : entries) {
        const QJsonObject obj = value.toObject();
        const QString entryType = obj.value(QStringLiteral("entry_type")).toString();
        if (entryType == QLatin1String("file")) {
            const QString name = obj.value(QStringLiteral("entry_name")).toString();
            const QString entryPath = obj.value(QStringLiteral("entry_path")).toString();
            const qint64 size = obj.value(QStringLiteral("size")).toVariant().toLongLong();
            const QString sizeStr = size < 1024
                ? QStringLiteral("%1 B").arg(size)
                : size < 1024 * 1024
                    ? QStringLiteral("%1 KB").arg(size / 1024.0, 0, 'f', 1)
                    : QStringLiteral("%1 MB").arg(size / (1024.0 * 1024.0), 0, 'f', 1);

            auto *item = new QTreeWidgetItem;
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setData(0, Qt::CheckStateRole, Qt::Unchecked);
            item->setData(0, Qt::UserRole, entryPath);
            item->setData(0, Qt::DisplayRole, name);
            item->setData(1, Qt::DisplayRole, sizeStr);
            // 修改时间
            const QString modTime = obj.value(QStringLiteral("modify_time")).toString();
            item->setData(2, Qt::DisplayRole, modTime.isEmpty() ? QStringLiteral("--") : modTime);
            m_pTree->addTopLevelItem(item);
            ++fileCount;
        }
    }

    updateStatusLabel();
}

QString FaFileListView::currentPath() const
{
    return m_strCurrentPath;
}

QStringList FaFileListView::selectedPaths() const
{
    QStringList paths;
    const int count = m_pTree->topLevelItemCount();
    for (int i = 0; i < count; ++i) {
        QTreeWidgetItem *item = m_pTree->topLevelItem(i);
        if (item->checkState(0) == Qt::Checked) {
            paths.append(item->data(0, Qt::UserRole).toString());
        }
    }
    return paths;
}

QStringList FaFileListView::selectedNames() const
{
    QStringList names;
    const int count = m_pTree->topLevelItemCount();
    for (int i = 0; i < count; ++i) {
        QTreeWidgetItem *item = m_pTree->topLevelItem(i);
        if (item->checkState(0) == Qt::Checked) {
            names.append(item->text(0));
        }
    }
    return names;
}

void FaFileListView::clear()
{
    m_pTree->clear();
    m_strCurrentPath.clear();
    updateStatusLabel();
}

void FaFileListView::addDirectoryItem(const QString &name, const QString &path)
{
    auto *item = new QTreeWidgetItem;
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setData(0, Qt::CheckStateRole, Qt::Unchecked);
    item->setData(0, Qt::UserRole, path);
    item->setData(0, Qt::DisplayRole, QStringLiteral("[DIR] %1").arg(name));
    item->setData(1, Qt::DisplayRole, QStringLiteral("--"));
    item->setData(2, Qt::DisplayRole, QStringLiteral("--"));
    item->setForeground(0, QBrush(Qt::blue));
    m_pTree->addTopLevelItem(item);
}

void FaFileListView::addFileItem(const QString &name, const QString &path, const QString &sizeStr)
{
    auto *item = new QTreeWidgetItem;
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setData(0, Qt::CheckStateRole, Qt::Unchecked);
    item->setData(0, Qt::UserRole, path);
    item->setData(0, Qt::DisplayRole, name);
    item->setData(1, Qt::DisplayRole, sizeStr);
    item->setData(2, Qt::DisplayRole, QStringLiteral("--"));
    m_pTree->addTopLevelItem(item);
}

void FaFileListView::updateStatusLabel()
{
    const int count = m_pTree->topLevelItemCount();
    const int selected = selectedPaths().size();
    if (count > 0) {
        m_pStatusLabel->setText(QStringLiteral("%1 项, %2 已选中").arg(count).arg(selected));
    } else if (!m_bIsLocal) {
        m_pStatusLabel->setText(QStringLiteral("远程目录为空"));
    } else {
        m_pStatusLabel->setText(QStringLiteral(""));
    }
}

void FaFileListView::slotNavigateUp()
{
    if (m_strCurrentPath.isEmpty()) {
        return;
    }

    if (m_bIsLocal) {
        QDir dir(m_strCurrentPath);
        if (dir.cdUp()) {
            populateLocal(dir.absolutePath());
            emit sigPathChanged(dir.absolutePath());
        }
    } else {
        // 远程模式：取上级路径
        QString parent = m_strCurrentPath;
        if (parent.endsWith(QLatin1Char('/'))) {
            parent.chop(1);
        }
        const int lastSlash = parent.lastIndexOf(QLatin1Char('/'));
        if (lastSlash > 0) {
            parent = parent.left(lastSlash);
        } else if (lastSlash == 0) {
            parent = QStringLiteral("/");
        } else {
            return;
        }
        // 远程模式向上级需要触发浏览请求，这里只清空并更新路径显示
        clear();
        m_strCurrentPath = parent;
        m_pPathEdit->setText(parent);
        emit sigPathChanged(parent);
    }
}

void FaFileListView::slotPathEditReturnPressed()
{
    const QString newPath = m_pPathEdit->text().trimmed();
    if (newPath.isEmpty()) {
        return;
    }

    if (m_bIsLocal) {
        QDir dir(newPath);
        if (dir.exists() && dir.isReadable()) {
            populateLocal(newPath);
            emit sigPathChanged(newPath);
        }
    } else {
        clear();
        m_strCurrentPath = newPath;
        emit sigPathChanged(newPath);
    }
}

void FaFileListView::slotItemDoubleClicked(QTreeWidgetItem *item, int)
{
    const QString path = item->data(0, Qt::UserRole).toString();
    const QString name = item->text(0);

    // 判断是否为目录
    if (name.startsWith(QStringLiteral("[DIR] "))) {
        if (m_bIsLocal) {
            if (QDir(path).exists()) {
                populateLocal(path);
                emit sigDoubleClickedDir(path);
            }
        } else {
            // 远程模式：触发浏览请求
            clear();
            m_strCurrentPath = path;
            m_pPathEdit->setText(path);
            emit sigDoubleClickedDir(path);
        }
    }
}

void FaFileListView::slotItemSelectionChanged()
{
    updateStatusLabel();
    emit sigSelectionChanged();
}

} // 命名空间 Client
} // 命名空间 FileAuto
