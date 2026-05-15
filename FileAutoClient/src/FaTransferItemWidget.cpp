#include "FaTransferItemWidget.h"

#include "FaTransferModel.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

namespace FileAuto {
namespace Client {

FaTransferItemWidget::FaTransferItemWidget(const QString &transferId, QWidget *parent)
    : QWidget(parent)
    , m_strTransferId(transferId)
{
    // 外框样式
    setStyleSheet(QStringLiteral(
        "FaTransferItemWidget { border: 1px solid #ddd; border-radius: 4px; padding: 4px; margin: 2px; background: #fafafa; }"
    ));

    auto *mainLayout = new QHBoxLayout(this);
    mainLayout->setContentsMargins(8, 4, 8, 4);
    mainLayout->setSpacing(10);

    // 左侧：方向 + 文件名
    auto *leftLayout = new QVBoxLayout;
    leftLayout->setSpacing(2);
    m_pFileNameLabel = new QLabel(this);
    m_pFileNameLabel->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 12px;"));
    m_pDirectionLabel = new QLabel(this);
    m_pDirectionLabel->setStyleSheet(QStringLiteral("color: #666; font-size: 11px;"));
    m_pTargetNodeLabel = new QLabel(this);
    m_pTargetNodeLabel->setStyleSheet(QStringLiteral("color: #888; font-size: 11px;"));
    leftLayout->addWidget(m_pFileNameLabel);
    leftLayout->addWidget(m_pDirectionLabel);
    leftLayout->addWidget(m_pTargetNodeLabel);
    leftLayout->addStretch();
    mainLayout->addLayout(leftLayout, 2);

    // 中间：进度条 + 字节 + 速度 + ETA
    auto *midLayout = new QVBoxLayout;
    midLayout->setSpacing(2);
    m_pProgressBar = new QProgressBar(this);
    m_pProgressBar->setMinimum(0);
    m_pProgressBar->setMaximum(100);
    m_pProgressBar->setValue(0);
    m_pProgressBar->setTextVisible(true);
    m_pProgressBar->setFixedHeight(18);

    auto *infoLayout = new QHBoxLayout;
    infoLayout->setSpacing(16);
    m_pBytesLabel = new QLabel(QStringLiteral("0 B / 0 B"), this);
    m_pBytesLabel->setStyleSheet(QStringLiteral("font-size: 11px; color: #555;"));
    m_pSpeedLabel = new QLabel(this);
    m_pSpeedLabel->setStyleSheet(QStringLiteral("font-size: 11px; color: #555;"));
    m_pEtaLabel = new QLabel(this);
    m_pEtaLabel->setStyleSheet(QStringLiteral("font-size: 11px; color: #555;"));
    infoLayout->addWidget(m_pBytesLabel);
    infoLayout->addWidget(m_pSpeedLabel);
    infoLayout->addWidget(m_pEtaLabel);
    infoLayout->addStretch();

    midLayout->addWidget(m_pProgressBar);
    midLayout->addLayout(infoLayout);
    mainLayout->addLayout(midLayout, 5);

    // 右侧：状态 + 取消按钮
    auto *rightLayout = new QVBoxLayout;
    rightLayout->setSpacing(2);
    m_pStatusLabel = new QLabel(QStringLiteral("待处理"), this);
    m_pStatusLabel->setStyleSheet(QStringLiteral("font-size: 11px; font-weight: bold; color: #999;"));
    m_pStatusLabel->setAlignment(Qt::AlignCenter);
    m_pCancelButton = new QPushButton(QStringLiteral("取消"), this);
    m_pCancelButton->setFixedWidth(60);
    m_pCancelButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: #e74c3c; color: white; border: none; border-radius: 3px; padding: 4px; }"
        "QPushButton:hover { background: #c0392b; }"
    ));
    connect(m_pCancelButton, &QPushButton::clicked, this, &FaTransferItemWidget::slotCancelClicked);
    rightLayout->addWidget(m_pStatusLabel);
    rightLayout->addWidget(m_pCancelButton);
    rightLayout->addStretch();
    mainLayout->addLayout(rightLayout, 1);

    setFixedHeight(70);
}

void FaTransferItemWidget::setProgress(qint64 transferred, qint64 total)
{
    m_nTotalBytes = total;
    if (total > 0) {
        const int pct = static_cast<int>((transferred * 100) / total);
        m_pProgressBar->setValue(pct);
        m_pBytesLabel->setText(QStringLiteral("%1 / %2")
                                   .arg(FaTransferModel::formatBytes(transferred))
                                   .arg(FaTransferModel::formatBytes(total)));
    }
}

void FaTransferItemWidget::setSpeed(double bytesPerSec)
{
    m_pSpeedLabel->setText(FaTransferModel::formatSpeed(bytesPerSec));
}

void FaTransferItemWidget::setStatus(const QString &status)
{
    QString displayStatus = status;
    QString color = QStringLiteral("#999");

    if (status == QStringLiteral("transferring")) {
        displayStatus = QStringLiteral("传输中");
        color = QStringLiteral("#3498db");
    } else if (status == QStringLiteral("done") || status == QStringLiteral("completed")) {
        displayStatus = QStringLiteral("已完成");
        color = QStringLiteral("#27ae60");
    } else if (status == QStringLiteral("failed")) {
        displayStatus = QStringLiteral("失败");
        color = QStringLiteral("#e74c3c");
    } else if (status == QStringLiteral("cancelled")) {
        displayStatus = QStringLiteral("已取消");
        color = QStringLiteral("#95a5a6");
    } else if (status == QStringLiteral("pending")) {
        displayStatus = QStringLiteral("待处理");
        color = QStringLiteral("#999");
    }

    m_pStatusLabel->setText(displayStatus);
    m_pStatusLabel->setStyleSheet(QStringLiteral("font-size: 11px; font-weight: bold; color: %1;").arg(color));

    // 完成/失败/取消后禁用取消按钮
    if (status == QStringLiteral("done") || status == QStringLiteral("completed") ||
        status == QStringLiteral("failed") || status == QStringLiteral("cancelled")) {
        m_pCancelButton->setEnabled(false);
        m_pCancelButton->setStyleSheet(QStringLiteral(
            "QPushButton { background: #ccc; color: #888; border: none; border-radius: 3px; padding: 4px; }"
        ));
    }
}

void FaTransferItemWidget::setEta(const QString &eta)
{
    m_pEtaLabel->setText(eta.isEmpty() ? QStringLiteral("--") : eta);
}

void FaTransferItemWidget::setFileInfo(const QString &fileName, const QString &direction, const QString &targetNode)
{
    m_pFileNameLabel->setText(fileName);
    m_pDirectionLabel->setText(direction == QStringLiteral("UPLOAD") ? QStringLiteral("↑ 上传") : QStringLiteral("↓ 下载"));
    m_pTargetNodeLabel->setText(QStringLiteral("→ %1").arg(targetNode));
}

QString FaTransferItemWidget::transferId() const
{
    return m_strTransferId;
}

void FaTransferItemWidget::slotCancelClicked()
{
    emit sigCancelRequested(m_strTransferId);
}

} // 命名空间 Client
} // 命名空间 FileAuto
