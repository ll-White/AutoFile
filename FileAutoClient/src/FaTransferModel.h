#pragma once

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QTimer>

namespace FileAuto {
namespace Client {

// FaTransferState：单个传输任务的客户端跟踪状态。
struct FaTransferState
{
    // 传输任务 ID。
    QString transferId;
    // 文件名。
    QString fileName;
    // 传输方向：UPLOAD / DOWNLOAD。
    QString direction;
    // 目标节点 ID。
    QString targetNodeId;
    // 源节点 ID。
    QString sourceNodeId;
    // 传输模式：RELAY / SERVER_CACHE。
    QString transferMode;
    // 任务状态：pending / transferring / done / failed / cancelled。
    QString status;
    // 源路径。
    QString sourcePath;
    // 目标路径。
    QString targetPath;
    // 文件总大小（字节）。
    qint64 totalBytes = 0;
    // 已传输字节（基于已 ACK 分块估算）。
    qint64 transferredBytes = 0;
    // 分块大小。
    int chunkSize = 0;
    // 总分块数。
    int totalChunks = 0;
    // 已确认分块数。
    int ackedChunks = 0;
    // 传输开始时间。
    QDateTime startTime;
    // 上次速度采样时的已传字节。
    qint64 lastSpeedSampleBytes = 0;
    // 上次速度采样时间。
    QDateTime lastSpeedSampleTime;
    // 当前估算速度（字节/秒，指数平滑）。
    double currentSpeedBps = 0.0;
    // 失败原因。
    QString failedReason;
};

// FaTransferModel：客户端传输状态管理器。
// 接收服务端状态更新和本地 ACK 计数，计算进度、速度和 ETA。
class FaTransferModel : public QObject
{
    Q_OBJECT

public:
    explicit FaTransferModel(QObject *parent = nullptr);

    // 插入或更新传输任务（来自 TRANSFER_CREATE_RSP 或 TRANSFER_STATUS_NOTIFY）。
    void upsertTransfer(const QJsonObject &transfer);
    // 更新已确认分块数（来自本地 ACK 计数）。
    void updateAckedChunks(const QString &transferId, int ackedChunks);
    // 取消传输（客户端请求）。
    void cancelTransfer(const QString &transferId);

    // 获取单个传输状态。
    FaTransferState *get(const QString &transferId);
    // 获取所有传输状态。
    QList<FaTransferState *> allTransfers();

    // 格式化字节数为可读字符串。
    static QString formatBytes(qint64 bytes);
    // 格式化速度为可读字符串。
    static QString formatSpeed(double bps);
    // 格式化剩余时间为可读字符串。
    static QString formatEta(qint64 remainingBytes, double bps);

signals:
    // 传输状态变化（单条记录）。
    void sigTransferStateChanged(const QString &transferId);
    // 所有传输列表变化。
    void sigTransferListChanged();

private slots:
    // 定时计算速度和 ETA。
    void slotSpeedTick();

private:
    // 传输状态映射。
    QHash<QString, FaTransferState> m_mapTransfers;
    // 速度计算定时器。
    QTimer *m_pSpeedTimer = nullptr;

    // 从 JSON 更新状态字段。
    void updateStateFromJson(FaTransferState &state, const QJsonObject &transfer);
    // 根据状态计算进度字节。
    qint64 estimateTransferredBytes(const FaTransferState &state) const;
};

} // 命名空间 Client
} // 命名空间 FileAuto
