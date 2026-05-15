#include "FaTransferModel.h"

#include <QVariant>
#include <algorithm>

namespace FileAuto {
namespace Client {

FaTransferModel::FaTransferModel(QObject *parent)
    : QObject(parent)
{
    m_pSpeedTimer = new QTimer(this);
    m_pSpeedTimer->setInterval(1000);
    connect(m_pSpeedTimer, &QTimer::timeout, this, &FaTransferModel::slotSpeedTick);
    m_pSpeedTimer->start();
}

void FaTransferModel::upsertTransfer(const QJsonObject &transfer)
{
    const QString transferId = transfer.value(QStringLiteral("transfer_id")).toString();
    if (transferId.isEmpty()) {
        return;
    }

    if (m_mapTransfers.contains(transferId)) {
        FaTransferState &state = m_mapTransfers[transferId];
        updateStateFromJson(state, transfer);
    } else {
        FaTransferState state;
        state.transferId = transferId;
        updateStateFromJson(state, transfer);
        state.startTime = QDateTime::currentDateTime();
        m_mapTransfers.insert(transferId, state);
        emit sigTransferListChanged();
    }
    emit sigTransferStateChanged(transferId);
}

void FaTransferModel::updateAckedChunks(const QString &transferId, int ackedChunks)
{
    if (!m_mapTransfers.contains(transferId)) {
        return;
    }
    FaTransferState &state = m_mapTransfers[transferId];
    if (ackedChunks != state.ackedChunks) {
        state.ackedChunks = ackedChunks;
        state.transferredBytes = estimateTransferredBytes(state);
        emit sigTransferStateChanged(transferId);
    }
}

void FaTransferModel::cancelTransfer(const QString &transferId)
{
    if (!m_mapTransfers.contains(transferId)) {
        return;
    }
    FaTransferState &state = m_mapTransfers[transferId];
    state.status = QStringLiteral("cancelled");
    emit sigTransferStateChanged(transferId);
}

FaTransferState *FaTransferModel::get(const QString &transferId)
{
    if (!m_mapTransfers.contains(transferId)) {
        return nullptr;
    }
    return &m_mapTransfers[transferId];
}

QList<FaTransferState *> FaTransferModel::allTransfers()
{
    QList<FaTransferState *> result;
    for (auto it = m_mapTransfers.begin(); it != m_mapTransfers.end(); ++it) {
        result.append(&it.value());
    }
    return result;
}

QString FaTransferModel::formatBytes(qint64 bytes)
{
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    if (bytes < 1024 * 1024) {
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    }
    if (bytes < 1024LL * 1024 * 1024) {
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    }
    return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

QString FaTransferModel::formatSpeed(double bps)
{
    if (bps < 1024) {
        return QStringLiteral("%1 B/s").arg(bps, 0, 'f', 0);
    }
    if (bps < 1024 * 1024) {
        return QStringLiteral("%1 KB/s").arg(bps / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 MB/s").arg(bps / (1024.0 * 1024.0), 0, 'f', 1);
}

QString FaTransferModel::formatEta(qint64 remainingBytes, double bps)
{
    if (bps <= 0 || remainingBytes <= 0) {
        return QStringLiteral("--");
    }
    const qint64 seconds = static_cast<qint64>(remainingBytes / bps);
    if (seconds < 60) {
        return QStringLiteral("%1s").arg(seconds);
    }
    const qint64 minutes = seconds / 60;
    const qint64 secs = seconds % 60;
    if (minutes < 60) {
        return QStringLiteral("%1m%2s").arg(minutes).arg(secs, 2, 10, QLatin1Char('0'));
    }
    const qint64 hours = minutes / 60;
    const qint64 mins = minutes % 60;
    return QStringLiteral("%1h%2m").arg(hours).arg(mins, 2, 10, QLatin1Char('0'));
}

void FaTransferModel::slotSpeedTick()
{
    for (auto it = m_mapTransfers.begin(); it != m_mapTransfers.end(); ++it) {
        FaTransferState &state = it.value();
        if (state.status != QStringLiteral("transferring") &&
            state.status != QStringLiteral("pending")) {
            continue;
        }

        const qint64 deltaBytes = state.transferredBytes - state.lastSpeedSampleBytes;
        const QDateTime now = QDateTime::currentDateTime();
        if (state.lastSpeedSampleTime.isValid()) {
            const qint64 elapsedMs = state.lastSpeedSampleTime.msecsTo(now);
            if (elapsedMs > 0) {
                const double instantBps = (deltaBytes * 1000.0) / elapsedMs;
                // 指数平滑：alpha = 0.3
                if (state.currentSpeedBps <= 0) {
                    state.currentSpeedBps = instantBps;
                } else {
                    state.currentSpeedBps = 0.3 * instantBps + 0.7 * state.currentSpeedBps;
                }
            }
        }
        state.lastSpeedSampleBytes = state.transferredBytes;
        state.lastSpeedSampleTime = now;
        emit sigTransferStateChanged(state.transferId);
    }
}

void FaTransferModel::updateStateFromJson(FaTransferState &state, const QJsonObject &transfer)
{
    const auto setIfPresent = [&transfer](const QString &key, QString &target) {
        const QJsonValue v = transfer.value(key);
        if (!v.isNull() && !v.toVariant().toString().isEmpty()) {
            target = v.toString();
        }
    };

    setIfPresent(QStringLiteral("file_name"), state.fileName);
    setIfPresent(QStringLiteral("transfer_mode"), state.transferMode);
    setIfPresent(QStringLiteral("direction"), state.direction);
    setIfPresent(QStringLiteral("source_node_id"), state.sourceNodeId);
    setIfPresent(QStringLiteral("target_node_id"), state.targetNodeId);
    setIfPresent(QStringLiteral("task_status"), state.status);
    setIfPresent(QStringLiteral("source_path"), state.sourcePath);
    setIfPresent(QStringLiteral("target_path"), state.targetPath);
    setIfPresent(QStringLiteral("failed_reason"), state.failedReason);

    // 解析文件大小
    const QJsonValue sizeValue = transfer.value(QStringLiteral("file_size"));
    if (!sizeValue.isNull()) {
        state.totalBytes = sizeValue.toVariant().toULongLong();
    }

    // 解析分块大小
    const QJsonValue chunkValue = transfer.value(QStringLiteral("chunk_size"));
    if (!chunkValue.isNull() && chunkValue.toInt() > 0) {
        state.chunkSize = chunkValue.toInt();
        if (state.totalBytes > 0 && state.chunkSize > 0) {
            state.totalChunks = static_cast<int>((state.totalBytes + state.chunkSize - 1) / state.chunkSize);
        }
    }

    // 根据状态初始化 transferredBytes
    if (state.status == QStringLiteral("done") || state.status == QStringLiteral("completed")) {
        state.transferredBytes = state.totalBytes;
    }
}

qint64 FaTransferModel::estimateTransferredBytes(const FaTransferState &state) const
{
    if (state.status == QStringLiteral("done") || state.status == QStringLiteral("completed")) {
        return state.totalBytes;
    }
    if (state.totalBytes > 0 && state.totalChunks > 0 && state.ackedChunks > 0) {
        // 基于已 ACK 分块比例估算
        const double ratio = static_cast<double>(state.ackedChunks) / state.totalChunks;
        return static_cast<qint64>(state.totalBytes * ratio);
    }
    if (state.chunkSize > 0) {
        return static_cast<qint64>(state.ackedChunks) * state.chunkSize;
    }
    return 0;
}

} // 命名空间 Client
} // 命名空间 FileAuto
