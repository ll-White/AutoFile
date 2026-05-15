#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QWidget>

namespace FileAuto {
namespace Client {

class FaTransferItemWidget;

// FaTransferQueueWidget：传输队列滚动容器。
// 管理多个 FaTransferItemWidget 实例，支持按 transferId 更新。
class FaTransferQueueWidget : public QWidget
{
    Q_OBJECT

public:
    explicit FaTransferQueueWidget(QWidget *parent = nullptr);

    // 添加新传输项（如果已存在则更新）。
    FaTransferItemWidget *addOrUpdateTransfer(const QJsonObject &transfer);
    // 更新进度。
    void updateProgress(const QString &transferId, qint64 transferred, qint64 total,
                        double speedBps, const QString &eta);
    // 更新状态。
    void updateStatus(const QString &transferId, const QString &status);

signals:
    void sigCancelTransfer(const QString &transferId);

private:
    QScrollArea *m_pScrollArea = nullptr;
    QWidget     *m_pScrollContent = nullptr;
    QVBoxLayout *m_pContentLayout = nullptr;

    QHash<QString, FaTransferItemWidget *> m_mapTransferItems;
};

} // 命名空间 Client
} // 命名空间 FileAuto
