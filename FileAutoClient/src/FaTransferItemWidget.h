#pragma once

#include <QDateTime>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QWidget>

namespace FileAuto {
namespace Client {

// FaTransferItemWidget：传输队列中的单行控件。
// 显示文件名、方向、目标节点、进度条、速度、ETA、状态和取消按钮。
class FaTransferItemWidget : public QWidget
{
    Q_OBJECT

public:
    explicit FaTransferItemWidget(const QString &transferId, QWidget *parent = nullptr);

    // 更新进度。
    void setProgress(qint64 transferred, qint64 total);
    // 更新速度。
    void setSpeed(double bytesPerSec);
    // 更新状态。
    void setStatus(const QString &status);
    // 更新 ETA。
    void setEta(const QString &eta);
    // 更新文件信息。
    void setFileInfo(const QString &fileName, const QString &direction, const QString &targetNode);
    // 获取传输ID。
    QString transferId() const;

signals:
    void sigCancelRequested(const QString &transferId);

private:
    QString      m_strTransferId;
    QLabel      *m_pFileNameLabel = nullptr;
    QLabel      *m_pDirectionLabel = nullptr;
    QLabel      *m_pTargetNodeLabel = nullptr;
    QProgressBar *m_pProgressBar = nullptr;
    QLabel      *m_pBytesLabel = nullptr;
    QLabel      *m_pSpeedLabel = nullptr;
    QLabel      *m_pEtaLabel = nullptr;
    QLabel      *m_pStatusLabel = nullptr;
    QPushButton *m_pCancelButton = nullptr;

    qint64       m_nTotalBytes = 0;

private slots:
    void slotCancelClicked();
};

} // 命名空间 Client
} // 命名空间 FileAuto
