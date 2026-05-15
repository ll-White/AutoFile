#include "FaTransferQueueWidget.h"
#include "FaTransferItemWidget.h"
#include "FaTransferModel.h"

#include <QLabel>
#include <QVariant>

namespace FileAuto {
namespace Client {

FaTransferQueueWidget::FaTransferQueueWidget(QWidget *parent)
    : QWidget(parent)
{
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);

    m_pScrollArea = new QScrollArea(this);
    m_pScrollArea->setWidgetResizable(true);
    m_pScrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_pScrollContent = new QWidget;
    m_pContentLayout = new QVBoxLayout(m_pScrollContent);
    m_pContentLayout->setContentsMargins(4, 4, 4, 4);
    m_pContentLayout->setSpacing(4);
    m_pContentLayout->addStretch();

    m_pScrollArea->setWidget(m_pScrollContent);
    mainLayout->addWidget(m_pScrollArea);
}

FaTransferItemWidget *FaTransferQueueWidget::addOrUpdateTransfer(const QJsonObject &transfer)
{
    const QString transferId = transfer.value(QStringLiteral("transfer_id")).toString();
    if (transferId.isEmpty()) {
        return nullptr;
    }

    if (m_mapTransferItems.contains(transferId)) {
        FaTransferItemWidget *item = m_mapTransferItems[transferId];

        // 更新文件信息
        const QString fileName = transfer.value(QStringLiteral("file_name")).toString();
        const QString direction = transfer.value(QStringLiteral("direction")).toString();
        const QString targetNode = transfer.value(QStringLiteral("target_node_id")).toString();
        if (!fileName.isEmpty()) {
            item->setFileInfo(fileName, direction, targetNode);
        }

        // 更新总大小和进度
        const qint64 totalBytes = transfer.value(QStringLiteral("file_size")).toVariant().toULongLong();
        const QString status = transfer.value(QStringLiteral("task_status")).toString();
        if (totalBytes > 0) {
            // 根据状态估算已传字节
            qint64 transferred = 0;
            if (status == QStringLiteral("done") || status == QStringLiteral("completed")) {
                transferred = totalBytes;
            } else if (status == QStringLiteral("failed") || status == QStringLiteral("cancelled")) {
                transferred = 0;
            }
            item->setProgress(transferred, totalBytes);
        }

        if (!status.isEmpty()) {
            item->setStatus(status);
        }

        return item;
    }

    // 创建新传输项
    auto *item = new FaTransferItemWidget(transferId, m_pScrollContent);
    connect(item, &FaTransferItemWidget::sigCancelRequested, this, &FaTransferQueueWidget::sigCancelTransfer);

    const QString fileName = transfer.value(QStringLiteral("file_name")).toString();
    const QString direction = transfer.value(QStringLiteral("direction")).toString();
    const QString targetNode = transfer.value(QStringLiteral("target_node_id")).toString();
    const qint64 totalBytes = transfer.value(QStringLiteral("file_size")).toVariant().toULongLong();
    const QString status = transfer.value(QStringLiteral("task_status")).toString(QStringLiteral("pending"));

    if (!fileName.isEmpty()) {
        item->setFileInfo(fileName, direction, targetNode);
    }
    if (totalBytes > 0) {
        item->setProgress(0, totalBytes);
    }
    item->setStatus(status);

    m_mapTransferItems.insert(transferId, item);

    // 插入到列表顶部（在 stretch 之前）
    m_pContentLayout->insertWidget(m_pContentLayout->count() - 1, item);

    return item;
}

void FaTransferQueueWidget::updateProgress(const QString &transferId, qint64 transferred, qint64 total,
                                            double speedBps, const QString &eta)
{
    if (!m_mapTransferItems.contains(transferId)) {
        return;
    }

    FaTransferItemWidget *item = m_mapTransferItems[transferId];
    item->setProgress(transferred, total);
    if (speedBps > 0) {
        item->setSpeed(speedBps);
    }
    if (!eta.isEmpty()) {
        item->setEta(eta);
    }
}

void FaTransferQueueWidget::updateStatus(const QString &transferId, const QString &status)
{
    if (!m_mapTransferItems.contains(transferId)) {
        return;
    }

    FaTransferItemWidget *item = m_mapTransferItems[transferId];
    item->setStatus(status);

    // 完成/失败/取消后从模型获取最终进度
    if (status == QStringLiteral("done") || status == QStringLiteral("completed")) {
        item->setProgress(item->property("totalBytes").toLongLong(),
                          item->property("totalBytes").toLongLong());
    }
}

} // 命名空间 Client
} // 命名空间 FileAuto
