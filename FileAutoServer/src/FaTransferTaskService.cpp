#include "FaTransferTaskService.h"

#include "log/FaLogger.h"

#include <QtCore/QDateTime>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QList>
#include <QtCore/QSet>
#include <QtCore/QUuid>
#include <QtCore/QVariant>
#include <QtSql/QSqlError>
#include <QtSql/QSqlQuery>

namespace FileAuto {
namespace Server {

namespace {

QString bodyString(const QJsonObject &body, const QString &key, const QString &fallback = QString())
{
    const QString value = body.value(key).toString();
    return value.isEmpty() ? fallback : value;
}

QString transferMetaJson(const FaTransferTaskService::TransferInfo &transferInfo)
{
    QJsonObject meta;
    meta.insert(QStringLiteral("direction"), transferInfo.direction);
    meta.insert(QStringLiteral("source_path"), transferInfo.sourcePath);
    meta.insert(QStringLiteral("target_path"), transferInfo.targetPath);
    meta.insert(QStringLiteral("chunk_total"), transferInfo.fileSize == 0 ? 0 :
                    static_cast<int>((transferInfo.fileSize + transferInfo.chunkSize - 1) / transferInfo.chunkSize));
    return QString::fromUtf8(QJsonDocument(meta).toJson(QJsonDocument::Compact));
}

QJsonObject parseTransferMeta(const QString &jsonText)
{
    const QJsonDocument document = QJsonDocument::fromJson(jsonText.toUtf8());
    return document.isObject() ? document.object() : QJsonObject();
}

} // 匿名命名空间

FaTransferTaskService::FaTransferTaskService(const FaDatabaseConfig &config, QObject *parent)
    : QObject(parent)
    , m_dbConfig(config)
    , m_strConnectionName(QStringLiteral("FileAutoTransferTaskService"))
{
}

FaTransferTaskService::~FaTransferTaskService()
{
    const QString connectionName = m_strConnectionName;
    if (m_db.isValid()) {
        m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
    }
}

bool FaTransferTaskService::open()
{
    m_db = QSqlDatabase::addDatabase(m_dbConfig.driverName, m_strConnectionName);
    m_db.setHostName(m_dbConfig.hostName);
    m_db.setPort(m_dbConfig.port);
    m_db.setDatabaseName(m_dbConfig.databaseName);
    m_db.setUserName(m_dbConfig.userName);
    m_db.setPassword(m_dbConfig.password);

    if (!m_db.open()) {
        m_strLastError = m_db.lastError().text();
        return false;
    }

    FaLogger::info(QStringLiteral("transfer task database connection ready"));
    cleanupExpiredServerCacheFiles();
    return true;
}

QString FaTransferTaskService::lastError() const
{
    return m_strLastError;
}

bool FaTransferTaskService::handleCreate(const Protocol::MessageEnvelope &request,
                                         const QString &boundNodeId,
                                         Protocol::MessageEnvelope *response,
                                         TransferInfo *transferInfo)
{
    TransferInfo created;
    created.transferId = createTransferId();
    created.sourceNodeId = bodyString(request.body, QStringLiteral("source_node_id"), boundNodeId);
    created.targetNodeId = request.body.value(QStringLiteral("target_node_id")).toString();
    created.direction = bodyString(request.body, QStringLiteral("direction"), QStringLiteral("UPLOAD"));
    const QString requestedMode = bodyString(request.body, QStringLiteral("transfer_mode"), QStringLiteral("RELAY")).toUpper();
    created.transferMode = requestedMode == QStringLiteral("SERVER_CACHE") ? QStringLiteral("SERVER_CACHE") : QStringLiteral("RELAY");
    created.fileName = request.body.value(QStringLiteral("file_name")).toString();
    created.sourcePath = request.body.value(QStringLiteral("source_path")).toString();
    created.targetPath = request.body.value(QStringLiteral("target_path")).toString();
    created.fileSize = request.body.value(QStringLiteral("file_size")).toVariant().toULongLong();
    created.chunkSize = request.body.value(QStringLiteral("chunk_size")).toInt(1048576);
    const bool repoDownload = request.body.value(QStringLiteral("repo_id")).toVariant().toULongLong() > 0 &&
        created.direction.compare(QStringLiteral("DOWNLOAD"), Qt::CaseInsensitive) == 0;
    created.taskStatus = repoDownload ? QStringLiteral("READY") :
        (created.transferMode == QStringLiteral("SERVER_CACHE") ? QStringLiteral("READY") : QStringLiteral("PENDING_ACCEPT"));
    if (created.transferMode == QStringLiteral("SERVER_CACHE")) {
        created.serverCacheToken = createServerCacheToken(created.transferId);
        created.serverCachePath = serverCacheStoragePath(created.transferId, created.fileName);
    }

    if (((repoDownload && created.targetNodeId != boundNodeId) ||
         (!repoDownload && created.sourceNodeId != boundNodeId)) ||
        created.targetNodeId.isEmpty() ||
        created.fileName.isEmpty() || created.targetPath.isEmpty()) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::TransferCreateRsp),
                                      Protocol::ErrorCode::InvalidParam,
                                      QStringLiteral("source_node_id, target_node_id, file_name and target_path are required"));
        return true;
    }

    if (!insertTransferTask(created)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::TransferCreateRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    if (created.transferMode == QStringLiteral("SERVER_CACHE") && !insertServerCacheFile(created)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::TransferCreateRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("transfer"), transferToJson(created));
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::TransferCreateRsp), body);
    if (transferInfo) {
        *transferInfo = created;
    }
    return true;
}

bool FaTransferTaskService::handleAcceptResponse(const Protocol::MessageEnvelope &response,
                                                 const QString &boundNodeId,
                                                 TransferInfo *transferInfo,
                                                 Protocol::MessageEnvelope *statusNotify)
{
    const QString transferId = response.body.value(QStringLiteral("transfer_id")).toString();
    TransferInfo loaded;
    if (!loadTransfer(transferId, &loaded)) {
        *statusNotify = makeErrorResponse(response,
                                          QString::fromLatin1(Protocol::Command::TransferStatusNotify),
                                          Protocol::ErrorCode::TransferNotFound,
                                          QStringLiteral("transfer not found"));
        return true;
    }

    if (loaded.targetNodeId != boundNodeId) {
        *statusNotify = makeErrorResponse(response,
                                          QString::fromLatin1(Protocol::Command::TransferStatusNotify),
                                          Protocol::ErrorCode::InvalidSession,
                                          QStringLiteral("target node mismatch"));
        return true;
    }

    const bool accepted = response.body.value(QStringLiteral("accept")).toBool(true);
    loaded.taskStatus = accepted ? QStringLiteral("READY") : QStringLiteral("FAILED");
    const QString failedReason = accepted ? QString() : response.body.value(QStringLiteral("message")).toString(QStringLiteral("target rejected"));
    loaded.failedReason = failedReason;
    if (!updateTransferStatus(loaded.transferId, loaded.taskStatus, failedReason)) {
        *statusNotify = makeErrorResponse(response,
                                          QString::fromLatin1(Protocol::Command::TransferStatusNotify),
                                          Protocol::ErrorCode::InternalError,
                                          m_strLastError);
        return true;
    }

    if (transferInfo) {
        *transferInfo = loaded;
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, accepted ? QStringLiteral("accepted") : QStringLiteral("rejected"));
    body.insert(QStringLiteral("transfer"), transferToJson(loaded));
    *statusNotify = makeResponse(response, QString::fromLatin1(Protocol::Command::TransferStatusNotify), body);
    statusNotify->header.toNodeId = loaded.sourceNodeId;
    return true;
}

bool FaTransferTaskService::recordChunkSent(const Protocol::MessageEnvelope &chunk,
                                            const QString &boundNodeId,
                                            TransferInfo *transferInfo)
{
    const QString transferId = chunk.body.value(QStringLiteral("transfer_id")).toString();
    TransferInfo loaded;
    if (!loadTransfer(transferId, &loaded)) {
        return false;
    }
    if (loaded.sourceNodeId != boundNodeId) {
        m_strLastError = QStringLiteral("chunk source node mismatch");
        return false;
    }
    if (loaded.taskStatus == QStringLiteral("FAILED") ||
        loaded.taskStatus == QStringLiteral("CANCELED") ||
        loaded.taskStatus == QStringLiteral("EXPIRED") ||
        loaded.taskStatus == QStringLiteral("FINISHED")) {
        m_strLastError = QStringLiteral("transfer is not accepting chunks, status=%1").arg(loaded.taskStatus);
        return false;
    }

    const int chunkIndex = chunk.body.value(QStringLiteral("chunk_index")).toInt();
    const quint64 offset = chunk.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkSize = chunk.body.value(QStringLiteral("chunk_size")).toInt();
    const QString checksum = chunk.body.value(QStringLiteral("chunk_checksum")).toString();
    if (!upsertChunkState(transferId, chunkIndex, offset, chunkSize, QStringLiteral("SENT"), checksum)) {
        return false;
    }

    const quint64 reportedFileSize = chunk.body.value(QStringLiteral("file_size")).toVariant().toULongLong();
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE ft_transfer_task SET status='TRANSFERRING', "
        "file_size=IF(file_size=0 AND :file_size>0, :file_size, file_size), "
        "started_at=IF(started_at IS NULL, NOW(), started_at), updated_at=NOW() WHERE transfer_id=:transfer_id"));
    query.bindValue(QStringLiteral(":file_size"), QVariant::fromValue<qulonglong>(reportedFileSize));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    if (!execPrepared(&query, QStringLiteral("update sent progress"))) {
        return false;
    }

    if (transferInfo) {
        *transferInfo = loaded;
    }
    return true;
}

bool FaTransferTaskService::recordChunkAck(const Protocol::MessageEnvelope &ack,
                                           const QString &boundNodeId,
                                           TransferInfo *transferInfo)
{
    const QString transferId = ack.body.value(QStringLiteral("transfer_id")).toString();
    TransferInfo loaded;
    if (!loadTransfer(transferId, &loaded)) {
        return false;
    }
    if (loaded.targetNodeId != boundNodeId) {
        m_strLastError = QStringLiteral("chunk ack target node mismatch");
        return false;
    }

    const int chunkIndex = ack.body.value(QStringLiteral("chunk_index")).toInt();
    const quint64 offset = ack.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkSize = ack.body.value(QStringLiteral("received_size")).toInt();
    const bool isLastChunk = ack.body.value(QStringLiteral("is_last_chunk")).toBool(false);
    const int ackResult = ack.body.value(QStringLiteral("result")).toInt(Protocol::ErrorCode::Success);
    if (ackResult != Protocol::ErrorCode::Success ||
        !ack.body.value(QStringLiteral("chunk_checksum_ok")).toBool(true)) {
        const QString ackMessage = ack.body.value(QStringLiteral("message")).toString();
        const QString reason = ackMessage.isEmpty() ? QStringLiteral("chunk %1 ack failed").arg(chunkIndex) : ackMessage;
        if (!failTransferChunk(loaded, chunkIndex, offset, chunkSize, reason)) {
            return false;
        }
        if (transferInfo) {
            loaded.taskStatus = QStringLiteral("FAILED");
            *transferInfo = loaded;
        }
        m_strLastError = reason;
        return false;
    }
    if (!updateProgressAfterAck(transferId, chunkIndex, offset, chunkSize, isLastChunk)) {
        return false;
    }

    if (transferInfo) {
        loadTransfer(transferId, transferInfo);
    }
    return true;
}

bool FaTransferTaskService::handleResumeQuery(const Protocol::MessageEnvelope &request,
                                              const QString &boundNodeId,
                                              Protocol::MessageEnvelope *response)
{
    const QString transferId = request.body.value(QStringLiteral("transfer_id")).toString();
    TransferInfo loaded;
    if (!loadTransfer(transferId, &loaded)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::FileTransferResumeQueryRsp),
                                      Protocol::ErrorCode::TransferNotFound,
                                      QStringLiteral("transfer not found"));
        return true;
    }

    if (loaded.sourceNodeId != boundNodeId && loaded.targetNodeId != boundNodeId) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::FileTransferResumeQueryRsp),
                                      Protocol::ErrorCode::InvalidSession,
                                      QStringLiteral("node is not part of transfer"));
        return true;
    }

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT chunk_index FROM ft_transfer_chunk "
        "WHERE transfer_id=:transfer_id AND state='ACKED' ORDER BY chunk_index"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    if (!execPrepared(&query, QStringLiteral("query resume chunks"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::FileTransferResumeQueryRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    QSet<int> ackedSet;
    QJsonArray receivedChunks;
    while (query.next()) {
        const int chunkIndex = query.value(QStringLiteral("chunk_index")).toInt();
        ackedSet.insert(chunkIndex);
        receivedChunks.append(chunkIndex);
    }

    int resumeFromChunk = 0;
    while (ackedSet.contains(resumeFromChunk)) {
        ++resumeFromChunk;
    }
    const int safeChunkSize = qMax(1, loaded.chunkSize);
    const int chunkTotal = loaded.fileSize == 0 ? 0 : static_cast<int>((loaded.fileSize + safeChunkSize - 1) / safeChunkSize);
    QJsonArray missingChunks;
    for (int chunkIndex = 0; chunkIndex < chunkTotal; ++chunkIndex) {
        if (!ackedSet.contains(chunkIndex)) {
            missingChunks.append(chunkIndex);
        }
    }
    const quint64 resumeFromOffset = qMin<quint64>(
        loaded.fileSize,
        static_cast<quint64>(resumeFromChunk) * static_cast<quint64>(safeChunkSize));

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("transfer_id"), loaded.transferId);
    body.insert(QStringLiteral("resume_from_chunk"), resumeFromChunk);
    body.insert(QStringLiteral("resume_from_offset"), QString::number(resumeFromOffset));
    body.insert(QStringLiteral("chunk_total"), chunkTotal);
    body.insert(QStringLiteral("received_chunk_indexes"), receivedChunks);
    body.insert(QStringLiteral("missing_chunk_indexes"), missingChunks);
    body.insert(QStringLiteral("task_status"), loaded.taskStatus);
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::FileTransferResumeQueryRsp), body);
    return true;
}

bool FaTransferTaskService::recordServerCacheUploadChunk(const Protocol::MessageEnvelope &chunk,
                                                         const QByteArray &payload,
                                                         const QString &boundNodeId,
                                                         TransferInfo *transferInfo,
                                                         Protocol::MessageEnvelope *ack)
{
    const QString transferId = chunk.body.value(QStringLiteral("transfer_id")).toString();
    TransferInfo loaded;
    if (!loadTransfer(transferId, &loaded)) {
        return false;
    }
    if (loaded.transferMode != QStringLiteral("SERVER_CACHE")) {
        m_strLastError = QStringLiteral("transfer is not server cache mode");
        return false;
    }
    if (loaded.sourceNodeId != boundNodeId) {
        m_strLastError = QStringLiteral("server cache upload source node mismatch");
        return false;
    }
    if (loaded.taskStatus == QStringLiteral("FAILED") ||
        loaded.taskStatus == QStringLiteral("CANCELED") ||
        loaded.taskStatus == QStringLiteral("EXPIRED") ||
        loaded.taskStatus == QStringLiteral("FINISHED")) {
        m_strLastError = QStringLiteral("transfer is not accepting server cache uploads, status=%1").arg(loaded.taskStatus);
        return false;
    }

    QString cacheToken;
    QString storagePath;
    QString cacheStatus;
    if (!loadServerCacheFile(transferId, &cacheToken, &storagePath, &cacheStatus)) {
        return false;
    }

    const int chunkIndex = chunk.body.value(QStringLiteral("chunk_index")).toInt();
    const quint64 offset = chunk.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkSize = payload.size();
    const bool isLastChunk = chunk.body.value(QStringLiteral("is_last_chunk")).toBool(false);
    const QString checksum = chunk.body.value(QStringLiteral("chunk_checksum")).toString();
    const QString actualChecksum = QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());
    if (!checksum.isEmpty() && checksum.compare(actualChecksum, Qt::CaseInsensitive) != 0) {
        const QString reason = QStringLiteral("server cache upload chunk %1 checksum mismatch").arg(chunkIndex);
        if (!failTransferChunk(loaded, chunkIndex, offset, chunkSize, reason)) {
            return false;
        }
        if (transferInfo) {
            loaded.taskStatus = QStringLiteral("FAILED");
            *transferInfo = loaded;
        }
        m_strLastError = reason;
        return false;
    }

    QDir dir(QFileInfo(storagePath).absolutePath());
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        m_strLastError = QStringLiteral("create server cache dir failed: %1").arg(dir.absolutePath());
        return false;
    }

    QFile file(storagePath);
    if (!file.open(QIODevice::ReadWrite)) {
        m_strLastError = QStringLiteral("open server cache file failed: %1").arg(storagePath);
        return false;
    }
    if (!file.seek(static_cast<qint64>(offset))) {
        m_strLastError = QStringLiteral("seek server cache file failed: %1").arg(storagePath);
        return false;
    }
    if (file.write(payload) != payload.size()) {
        m_strLastError = QStringLiteral("write server cache file failed: %1").arg(storagePath);
        return false;
    }
    file.close();

    if (!upsertChunkState(transferId, chunkIndex, offset, chunkSize, QStringLiteral("SENT"), checksum)) {
        return false;
    }

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE ft_transfer_task SET status=:status, "
        "started_at=IF(started_at IS NULL, NOW(), started_at), updated_at=NOW() WHERE transfer_id=:transfer_id"));
    query.bindValue(QStringLiteral(":status"), isLastChunk ? QStringLiteral("READY") : QStringLiteral("TRANSFERRING"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    if (!execPrepared(&query, QStringLiteral("update server cache upload progress"))) {
        return false;
    }

    if (isLastChunk && !updateServerCacheFileStatus(transferId, QStringLiteral("READY"))) {
        return false;
    }

    if (transferInfo) {
        loadTransfer(transferId, transferInfo);
        transferInfo->serverCacheToken = cacheToken;
        transferInfo->serverCachePath = storagePath;
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("cached"));
    body.insert(QStringLiteral("transfer_id"), transferId);
    body.insert(QStringLiteral("cache_token"), cacheToken);
    body.insert(QStringLiteral("cache_status"), isLastChunk ? QStringLiteral("READY") : QStringLiteral("UPLOADING"));
    body.insert(QStringLiteral("chunk_index"), chunkIndex);
    body.insert(QStringLiteral("chunk_offset"), QString::number(offset));
    body.insert(QStringLiteral("received_size"), chunkSize);
    body.insert(QStringLiteral("is_last_chunk"), isLastChunk);
    body.insert(QStringLiteral("chunk_checksum_ok"), true);
    *ack = makeResponse(chunk, QString::fromLatin1(Protocol::Command::ServerCacheUploadAck), body);
    return true;
}

bool FaTransferTaskService::prepareServerCacheDownload(const Protocol::MessageEnvelope &request,
                                                       const QString &boundNodeId,
                                                       TransferInfo *transferInfo,
                                                       QString *storagePath,
                                                       Protocol::MessageEnvelope *errorResponse)
{
    const QString transferId = request.body.value(QStringLiteral("transfer_id")).toString();
    TransferInfo loaded;
    if (!loadTransfer(transferId, &loaded)) {
        *errorResponse = makeErrorResponse(request,
                                           QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk),
                                           Protocol::ErrorCode::TransferNotFound,
                                           QStringLiteral("transfer not found"));
        return false;
    }
    if (loaded.transferMode != QStringLiteral("SERVER_CACHE")) {
        *errorResponse = makeErrorResponse(request,
                                           QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk),
                                           Protocol::ErrorCode::TransferStateInvalid,
                                           QStringLiteral("transfer is not server cache mode"));
        return false;
    }
    if (loaded.targetNodeId != boundNodeId) {
        *errorResponse = makeErrorResponse(request,
                                           QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk),
                                           Protocol::ErrorCode::InvalidSession,
                                           QStringLiteral("target node mismatch"));
        return false;
    }

    QString cacheToken;
    QString cachedPath;
    QString cacheStatus;
    if (!loadServerCacheFile(transferId, &cacheToken, &cachedPath, &cacheStatus)) {
        *errorResponse = makeErrorResponse(request,
                                           QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk),
                                           Protocol::ErrorCode::TransferNotFound,
                                           QStringLiteral("server cache file not found"));
        return false;
    }
    const QString requestToken = request.body.value(QStringLiteral("cache_token")).toString();
    if (!requestToken.isEmpty() && requestToken != cacheToken) {
        *errorResponse = makeErrorResponse(request,
                                           QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk),
                                           Protocol::ErrorCode::InvalidParam,
                                           QStringLiteral("cache token mismatch"));
        return false;
    }
    if (cacheStatus != QStringLiteral("READY") && cacheStatus != QStringLiteral("DOWNLOADING")) {
        *errorResponse = makeErrorResponse(request,
                                           QString::fromLatin1(Protocol::Command::ServerCacheDownloadChunk),
                                           Protocol::ErrorCode::TransferStateInvalid,
                                           QStringLiteral("server cache file is not ready"));
        return false;
    }

    updateServerCacheFileStatus(transferId, QStringLiteral("DOWNLOADING"));
    loaded.serverCacheToken = cacheToken;
    loaded.serverCachePath = cachedPath;
    if (transferInfo) {
        *transferInfo = loaded;
    }
    if (storagePath) {
        *storagePath = cachedPath;
    }
    return true;
}

bool FaTransferTaskService::recordServerCacheDownloadAck(const Protocol::MessageEnvelope &ack,
                                                         const QString &boundNodeId,
                                                         TransferInfo *transferInfo)
{
    const QString transferId = ack.body.value(QStringLiteral("transfer_id")).toString();
    TransferInfo loaded;
    if (!loadTransfer(transferId, &loaded)) {
        return false;
    }
    if (loaded.transferMode != QStringLiteral("SERVER_CACHE")) {
        m_strLastError = QStringLiteral("transfer is not server cache mode");
        return false;
    }
    if (loaded.targetNodeId != boundNodeId) {
        m_strLastError = QStringLiteral("server cache download target node mismatch");
        return false;
    }
    if (loaded.taskStatus == QStringLiteral("FAILED") ||
        loaded.taskStatus == QStringLiteral("CANCELED") ||
        loaded.taskStatus == QStringLiteral("EXPIRED")) {
        m_strLastError = QStringLiteral("transfer is not accepting server cache download ack, status=%1").arg(loaded.taskStatus);
        return false;
    }

    const int chunkIndex = ack.body.value(QStringLiteral("chunk_index")).toInt();
    const quint64 offset = ack.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkSize = ack.body.value(QStringLiteral("received_size")).toInt();
    const bool isLastChunk = ack.body.value(QStringLiteral("is_last_chunk")).toBool(false);
    const int ackResult = ack.body.value(QStringLiteral("result")).toInt(Protocol::ErrorCode::Success);
    if (ackResult != Protocol::ErrorCode::Success ||
        !ack.body.value(QStringLiteral("chunk_checksum_ok")).toBool(true)) {
        const QString ackMessage = ack.body.value(QStringLiteral("message")).toString();
        const QString reason = ackMessage.isEmpty() ? QStringLiteral("server cache download chunk %1 ack failed").arg(chunkIndex) : ackMessage;
        if (!failTransferChunk(loaded, chunkIndex, offset, chunkSize, reason)) {
            return false;
        }
        if (transferInfo) {
            loaded.taskStatus = QStringLiteral("FAILED");
            *transferInfo = loaded;
        }
        m_strLastError = reason;
        return false;
    }
    if (!updateProgressAfterAck(transferId, chunkIndex, offset, chunkSize, isLastChunk)) {
        return false;
    }

    TransferInfo updated;
    if (isLastChunk && loadTransfer(transferId, &updated) &&
        updated.taskStatus == QStringLiteral("FINISHED") &&
        !updateServerCacheFileStatus(transferId, QStringLiteral("READY"))) {
        return false;
    }

    if (transferInfo) {
        loadTransfer(transferId, transferInfo);
    }
    return true;
}

Protocol::MessageEnvelope FaTransferTaskService::makeAcceptRequest(const Protocol::MessageEnvelope &createRequest,
                                                                   const TransferInfo &transferInfo) const
{
    Protocol::MessageEnvelope request;
    request.header = Protocol::createHeader(QString::fromLatin1(Protocol::MessageType::Cmd),
                                            QString::fromLatin1(Protocol::Command::TransferAcceptReq),
                                            QStringLiteral("cloud"),
                                            transferInfo.targetNodeId,
                                            true);
    request.header.requestId = createRequest.header.requestId;
    request.header.sessionId = createRequest.header.sessionId;
    request.header.routePath = QStringList() << transferInfo.sourceNodeId << QStringLiteral("cloud") << transferInfo.targetNodeId;
    request.body.insert(QStringLiteral("transfer_id"), transferInfo.transferId);
    request.body.insert(QStringLiteral("source_node_id"), transferInfo.sourceNodeId);
    request.body.insert(QStringLiteral("target_node_id"), transferInfo.targetNodeId);
    request.body.insert(QStringLiteral("target_path"), transferInfo.targetPath);
    request.body.insert(QStringLiteral("file_name"), transferInfo.fileName);
    request.body.insert(QStringLiteral("file_size"), QString::number(transferInfo.fileSize));
    request.body.insert(QStringLiteral("overwrite_policy"), QStringLiteral("rename"));
    return request;
}

Protocol::MessageEnvelope FaTransferTaskService::makeErrorResponse(const Protocol::MessageEnvelope &request,
                                                                   const QString &rspCmd,
                                                                   int result,
                                                                   const QString &message) const
{
    return makeResponse(request, rspCmd, Protocol::makeResultBody(result, message));
}

Protocol::MessageEnvelope FaTransferTaskService::makeResponse(const Protocol::MessageEnvelope &request,
                                                              const QString &rspCmd,
                                                              const QJsonObject &body) const
{
    Protocol::MessageEnvelope response;
    response.header = request.header;
    response.header.msgType = QString::fromLatin1(Protocol::MessageType::Rsp);
    response.header.cmd = rspCmd;
    response.header.fromNodeId = QStringLiteral("cloud");
    response.header.toNodeId = request.header.fromNodeId;
    response.header.timestamp = QDateTime::currentSecsSinceEpoch();
    response.header.needAck = false;
    response.body = body;
    return response;
}

bool FaTransferTaskService::insertTransferTask(const TransferInfo &transferInfo)
{
    QJsonArray relayPath;
    relayPath.append(transferInfo.sourceNodeId);
    relayPath.append(QStringLiteral("cloud"));
    relayPath.append(transferInfo.targetNodeId);
    const QString relayPathJson = QString::fromUtf8(QJsonDocument(relayPath).toJson(QJsonDocument::Compact));
    const QString routePath = (QStringList()
        << transferInfo.sourceNodeId
        << QStringLiteral("cloud")
        << transferInfo.targetNodeId).join(QStringLiteral("/"));

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_transfer_task (task_id, transfer_id, source_node_id, target_node_id, route_mode, route_path, route_hops_json, "
        "file_name, file_relative_path, file_size, chunk_size, file_hash, status) "
        "VALUES (:task_id, :transfer_id, :source_node_id, :target_node_id, :route_mode, :route_path, :route_hops_json, "
        ":file_name, :file_relative_path, :file_size, :chunk_size, '', :status)"));
    query.bindValue(QStringLiteral(":task_id"), transferInfo.transferId);
    query.bindValue(QStringLiteral(":transfer_id"), transferInfo.transferId);
    query.bindValue(QStringLiteral(":route_mode"), transferInfo.transferMode);
    query.bindValue(QStringLiteral(":source_node_id"), transferInfo.sourceNodeId);
    query.bindValue(QStringLiteral(":target_node_id"), transferInfo.targetNodeId);
    query.bindValue(QStringLiteral(":route_path"), routePath);
    query.bindValue(QStringLiteral(":route_hops_json"), relayPathJson);
    query.bindValue(QStringLiteral(":file_name"), transferInfo.fileName);
    query.bindValue(QStringLiteral(":file_relative_path"), transferMetaJson(transferInfo));
    query.bindValue(QStringLiteral(":file_size"), QVariant::fromValue<qulonglong>(transferInfo.fileSize));
    query.bindValue(QStringLiteral(":chunk_size"), transferInfo.chunkSize);
    query.bindValue(QStringLiteral(":status"), transferInfo.taskStatus);
    return execPrepared(&query, QStringLiteral("insert transfer task"));
}

bool FaTransferTaskService::updateTransferStatus(const QString &transferId, const QString &status, const QString &failedReason)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE ft_transfer_task SET status=:status, error_message=:error_message, "
        "accepted_at=IF(:status='READY', NOW(), accepted_at), updated_at=NOW() "
        "WHERE transfer_id=:transfer_id"));
    query.bindValue(QStringLiteral(":status"), status);
    query.bindValue(QStringLiteral(":error_message"), failedReason.isEmpty() ? QStringLiteral("") : failedReason);
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    return execPrepared(&query, QStringLiteral("update transfer status"));
}

bool FaTransferTaskService::loadTransfer(const QString &transferId, TransferInfo *transferInfo)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT transfer_id, route_mode, source_node_id, target_node_id, file_name, file_relative_path, "
        "file_size, chunk_size, status, error_message FROM ft_transfer_task WHERE transfer_id=:transfer_id LIMIT 1"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    if (!execPrepared(&query, QStringLiteral("load transfer"))) {
        return false;
    }
    if (!query.next()) {
        m_strLastError = QStringLiteral("transfer not found");
        return false;
    }

    if (transferInfo) {
        const QJsonObject meta = parseTransferMeta(query.value(QStringLiteral("file_relative_path")).toString());
        transferInfo->transferId = query.value(QStringLiteral("transfer_id")).toString();
        transferInfo->transferMode = query.value(QStringLiteral("route_mode")).toString();
        transferInfo->direction = bodyString(meta, QStringLiteral("direction"), QStringLiteral("UPLOAD"));
        transferInfo->sourceNodeId = query.value(QStringLiteral("source_node_id")).toString();
        transferInfo->targetNodeId = query.value(QStringLiteral("target_node_id")).toString();
        transferInfo->fileName = query.value(QStringLiteral("file_name")).toString();
        transferInfo->sourcePath = meta.value(QStringLiteral("source_path")).toString();
        transferInfo->targetPath = meta.value(QStringLiteral("target_path")).toString();
        transferInfo->fileSize = query.value(QStringLiteral("file_size")).toULongLong();
        transferInfo->chunkSize = query.value(QStringLiteral("chunk_size")).toInt();
        transferInfo->taskStatus = query.value(QStringLiteral("status")).toString();
        transferInfo->failedReason = query.value(QStringLiteral("error_message")).toString();
    }
    return true;
}

bool FaTransferTaskService::execPrepared(QSqlQuery *query, const QString &context)
{
    if (!query->exec()) {
        m_strLastError = QStringLiteral("%1 failed: %2").arg(context, query->lastError().text());
        FaLogger::error(m_strLastError);
        return false;
    }
    return true;
}

QString FaTransferTaskService::createTransferId() const
{
    return QStringLiteral("tr_%1_%2")
        .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddhhmmsszzz")),
             QUuid::createUuid().toString(QUuid::WithoutBraces).left(8));
}

QJsonObject FaTransferTaskService::transferToJson(const TransferInfo &transferInfo) const
{
    QJsonArray relayPath;
    relayPath.append(transferInfo.sourceNodeId);
    relayPath.append(QStringLiteral("cloud"));
    relayPath.append(transferInfo.targetNodeId);

    QJsonObject transfer;
    transfer.insert(QStringLiteral("transfer_id"), transferInfo.transferId);
    transfer.insert(QStringLiteral("transfer_mode"), transferInfo.transferMode);
    transfer.insert(QStringLiteral("direction"), transferInfo.direction);
    transfer.insert(QStringLiteral("source_node_id"), transferInfo.sourceNodeId);
    transfer.insert(QStringLiteral("target_node_id"), transferInfo.targetNodeId);
    transfer.insert(QStringLiteral("relay_path"), relayPath);
    transfer.insert(QStringLiteral("task_status"), transferInfo.taskStatus);
    transfer.insert(QStringLiteral("file_name"), transferInfo.fileName);
    transfer.insert(QStringLiteral("source_path"), transferInfo.sourcePath);
    transfer.insert(QStringLiteral("target_path"), transferInfo.targetPath);
    transfer.insert(QStringLiteral("file_size"), QString::number(transferInfo.fileSize));
    transfer.insert(QStringLiteral("chunk_size"), transferInfo.chunkSize);
    if (!transferInfo.failedReason.isEmpty()) {
        transfer.insert(QStringLiteral("failed_reason"), transferInfo.failedReason);
    }
    if (!transferInfo.serverCacheToken.isEmpty()) {
        transfer.insert(QStringLiteral("server_cache_token"), transferInfo.serverCacheToken);
    }
    return transfer;
}

bool FaTransferTaskService::upsertChunkState(const QString &transferId,
                                             int chunkIndex,
                                             quint64 offset,
                                             int chunkSize,
                                             const QString &state,
                                             const QString &checksum)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_transfer_chunk (transfer_id, chunk_index, chunk_offset, chunk_size, payload_size, chunk_hash, is_last_chunk, state) "
        "VALUES (:transfer_id, :chunk_index, :chunk_offset, :chunk_size, :payload_size, :chunk_hash, 0, :state) "
        "ON DUPLICATE KEY UPDATE chunk_offset=VALUES(chunk_offset), chunk_size=VALUES(chunk_size), "
        "payload_size=VALUES(payload_size), chunk_hash=VALUES(chunk_hash), state=VALUES(state), updated_at=NOW()"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    query.bindValue(QStringLiteral(":chunk_index"), chunkIndex);
    query.bindValue(QStringLiteral(":chunk_offset"), QVariant::fromValue<qulonglong>(offset));
    query.bindValue(QStringLiteral(":chunk_size"), chunkSize);
    query.bindValue(QStringLiteral(":payload_size"), chunkSize);
    query.bindValue(QStringLiteral(":chunk_hash"), checksum.isNull() ? QStringLiteral("") : checksum);
    query.bindValue(QStringLiteral(":state"), state);
    return execPrepared(&query, QStringLiteral("upsert chunk state"));
}

bool FaTransferTaskService::updateProgressAfterAck(const QString &transferId,
                                                   int chunkIndex,
                                                   quint64 offset,
                                                   int chunkSize,
                                                   bool isLastChunk)
{
    Q_UNUSED(offset);
    Q_UNUSED(chunkSize);
    QSqlQuery chunkQuery(m_db);
    chunkQuery.prepare(QStringLiteral(
        "UPDATE ft_transfer_chunk SET state='ACKED', is_last_chunk=:is_last_chunk, acked_at=NOW(), updated_at=NOW() "
        "WHERE transfer_id=:transfer_id AND chunk_index=:chunk_index"));
    chunkQuery.bindValue(QStringLiteral(":is_last_chunk"), isLastChunk ? 1 : 0);
    chunkQuery.bindValue(QStringLiteral(":transfer_id"), transferId);
    chunkQuery.bindValue(QStringLiteral(":chunk_index"), chunkIndex);
    if (!execPrepared(&chunkQuery, QStringLiteral("ack chunk"))) {
        return false;
    }

    QSqlQuery progressQuery(m_db);
    progressQuery.prepare(QStringLiteral(
        "SELECT t.file_size, t.chunk_size AS transfer_chunk_size, COUNT(c.id) AS acked_count, COALESCE(SUM(c.chunk_size), 0) AS acked_bytes "
        "FROM ft_transfer_task t "
        "LEFT JOIN ft_transfer_chunk c ON c.transfer_id=t.transfer_id AND c.state='ACKED' "
        "WHERE t.transfer_id=:transfer_id "
        "GROUP BY t.file_size, t.chunk_size"));
    progressQuery.bindValue(QStringLiteral(":transfer_id"), transferId);
    if (!execPrepared(&progressQuery, QStringLiteral("query ack progress"))) {
        return false;
    }
    if (!progressQuery.next()) {
        m_strLastError = QStringLiteral("transfer not found when updating ack progress");
        return false;
    }

    const quint64 fileSize = progressQuery.value(QStringLiteral("file_size")).toULongLong();
    const int safeChunkSize = qMax(1, progressQuery.value(QStringLiteral("transfer_chunk_size")).toInt());
    const int chunkTotal = fileSize == 0 ? 0 : static_cast<int>((fileSize + safeChunkSize - 1) / safeChunkSize);
    const int ackedCount = progressQuery.value(QStringLiteral("acked_count")).toInt();
    const quint64 ackedBytes = progressQuery.value(QStringLiteral("acked_bytes")).toULongLong();
    const bool fullyAcked = chunkTotal > 0 && ackedCount >= chunkTotal;

    QSqlQuery taskQuery(m_db);
    taskQuery.prepare(QStringLiteral(
        "UPDATE ft_transfer_task SET "
        "status=IF(:is_finished=1, 'FINISHED', status), "
        "finished_at=IF(:is_finished=1, NOW(), finished_at), updated_at=NOW() "
        "WHERE transfer_id=:transfer_id"));
    Q_UNUSED(ackedBytes);
    taskQuery.bindValue(QStringLiteral(":is_finished"), fullyAcked ? 1 : 0);
    taskQuery.bindValue(QStringLiteral(":transfer_id"), transferId);
    return execPrepared(&taskQuery, QStringLiteral("update ack progress"));
}

bool FaTransferTaskService::findTimedOutChunkRetries(int timeoutSeconds,
                                                     int maxRetryCount,
                                                     int limit,
                                                     QList<ChunkRetryInfo> *retries)
{
    if (!retries) {
        return true;
    }
    retries->clear();

    const int safeTimeoutSeconds = qMax(1, timeoutSeconds);
    const int safeMaxRetryCount = qMax(1, maxRetryCount);
    const int safeLimit = qMax(1, limit);

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT t.transfer_id, t.source_node_id, t.target_node_id, t.file_relative_path, "
        "t.file_name, t.file_size, t.chunk_size AS transfer_chunk_size, "
        "c.chunk_index, c.chunk_offset, c.chunk_size, c.retry_count "
        "FROM ft_transfer_chunk c "
        "INNER JOIN ft_transfer_task t ON t.transfer_id=c.transfer_id "
        "WHERE c.state='SENT' "
        "AND c.updated_at < DATE_SUB(NOW(), INTERVAL %1 SECOND) "
        "AND c.retry_count < %2 "
        "AND t.route_mode='RELAY' AND t.status IN ('READY','TRANSFERRING') "
        "ORDER BY c.updated_at ASC LIMIT %3")
                      .arg(safeTimeoutSeconds)
                      .arg(safeMaxRetryCount)
                      .arg(safeLimit));
    if (!execPrepared(&query, QStringLiteral("find timed out chunk retries"))) {
        return false;
    }

    while (query.next()) {
        ChunkRetryInfo retry;
        const QJsonObject meta = parseTransferMeta(query.value(QStringLiteral("file_relative_path")).toString());
        retry.transferId = query.value(QStringLiteral("transfer_id")).toString();
        retry.transferMode = QStringLiteral("RELAY");
        retry.sourceNodeId = query.value(QStringLiteral("source_node_id")).toString();
        retry.targetNodeId = query.value(QStringLiteral("target_node_id")).toString();
        retry.sourcePath = meta.value(QStringLiteral("source_path")).toString();
        retry.targetPath = meta.value(QStringLiteral("target_path")).toString();
        retry.fileName = query.value(QStringLiteral("file_name")).toString();
        retry.fileSize = query.value(QStringLiteral("file_size")).toULongLong();
        retry.transferChunkSize = query.value(QStringLiteral("transfer_chunk_size")).toInt();
        retry.chunkIndex = query.value(QStringLiteral("chunk_index")).toInt();
        retry.chunkOffset = query.value(QStringLiteral("chunk_offset")).toULongLong();
        retry.chunkSize = query.value(QStringLiteral("chunk_size")).toInt();
        retry.retryCount = query.value(QStringLiteral("retry_count")).toInt();
        retry.maxRetryCount = safeMaxRetryCount;
        retries->append(retry);
    }

    return true;
}

bool FaTransferTaskService::markChunkRetryNotified(const QString &transferId, int chunkIndex)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE ft_transfer_chunk SET retry_count=retry_count+1, updated_at=NOW() "
        "WHERE transfer_id=:transfer_id AND chunk_index=:chunk_index AND state='SENT'"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    query.bindValue(QStringLiteral(":chunk_index"), chunkIndex);
    return execPrepared(&query, QStringLiteral("mark chunk retry notified"));
}

bool FaTransferTaskService::failExceededChunkRetries(int timeoutSeconds,
                                                     int maxRetryCount,
                                                     int limit,
                                                     QList<ChunkRetryInfo> *failedRetries)
{
    if (!failedRetries) {
        return true;
    }
    failedRetries->clear();

    const int safeTimeoutSeconds = qMax(1, timeoutSeconds);
    const int safeMaxRetryCount = qMax(1, maxRetryCount);
    const int safeLimit = qMax(1, limit);

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT t.transfer_id, t.source_node_id, t.target_node_id, t.file_relative_path, "
        "t.file_name, t.file_size, t.chunk_size AS transfer_chunk_size, "
        "c.chunk_index, c.chunk_offset, c.chunk_size, c.retry_count "
        "FROM ft_transfer_chunk c "
        "INNER JOIN ft_transfer_task t ON t.transfer_id=c.transfer_id "
        "WHERE c.state='SENT' "
        "AND c.updated_at < DATE_SUB(NOW(), INTERVAL %1 SECOND) "
        "AND c.retry_count >= %2 "
        "AND t.route_mode='RELAY' AND t.status IN ('READY','TRANSFERRING') "
        "ORDER BY c.updated_at ASC LIMIT %3")
                      .arg(safeTimeoutSeconds)
                      .arg(safeMaxRetryCount)
                      .arg(safeLimit));
    if (!execPrepared(&query, QStringLiteral("find exceeded chunk retries"))) {
        return false;
    }

    QSet<QString> failedTransfers;
    while (query.next()) {
        ChunkRetryInfo failedRetry;
        failedRetry.transferId = query.value(QStringLiteral("transfer_id")).toString();
        if (failedTransfers.contains(failedRetry.transferId)) {
            continue;
        }
        failedTransfers.insert(failedRetry.transferId);

        const QJsonObject meta = parseTransferMeta(query.value(QStringLiteral("file_relative_path")).toString());
        failedRetry.transferMode = QStringLiteral("RELAY");
        failedRetry.sourceNodeId = query.value(QStringLiteral("source_node_id")).toString();
        failedRetry.targetNodeId = query.value(QStringLiteral("target_node_id")).toString();
        failedRetry.sourcePath = meta.value(QStringLiteral("source_path")).toString();
        failedRetry.targetPath = meta.value(QStringLiteral("target_path")).toString();
        failedRetry.fileName = query.value(QStringLiteral("file_name")).toString();
        failedRetry.fileSize = query.value(QStringLiteral("file_size")).toULongLong();
        failedRetry.transferChunkSize = query.value(QStringLiteral("transfer_chunk_size")).toInt();
        failedRetry.chunkIndex = query.value(QStringLiteral("chunk_index")).toInt();
        failedRetry.chunkOffset = query.value(QStringLiteral("chunk_offset")).toULongLong();
        failedRetry.chunkSize = query.value(QStringLiteral("chunk_size")).toInt();
        failedRetry.retryCount = query.value(QStringLiteral("retry_count")).toInt();
        failedRetry.maxRetryCount = safeMaxRetryCount;

        QSqlQuery chunkUpdate(m_db);
        chunkUpdate.prepare(QStringLiteral(
            "UPDATE ft_transfer_chunk SET state='FAILED', updated_at=NOW() "
            "WHERE transfer_id=:transfer_id AND chunk_index=:chunk_index AND state='SENT'"));
        chunkUpdate.bindValue(QStringLiteral(":transfer_id"), failedRetry.transferId);
        chunkUpdate.bindValue(QStringLiteral(":chunk_index"), failedRetry.chunkIndex);
        if (!execPrepared(&chunkUpdate, QStringLiteral("mark chunk failed after retries"))) {
            return false;
        }

        const QString failedReason = QStringLiteral("chunk %1 retry exceeded max count %2")
            .arg(failedRetry.chunkIndex)
            .arg(safeMaxRetryCount);
        QSqlQuery taskUpdate(m_db);
        taskUpdate.prepare(QStringLiteral(
            "UPDATE ft_transfer_task SET status='FAILED', error_message=:error_message, updated_at=NOW() "
            "WHERE transfer_id=:transfer_id AND status IN ('READY','TRANSFERRING')"));
        taskUpdate.bindValue(QStringLiteral(":error_message"), failedReason);
        taskUpdate.bindValue(QStringLiteral(":transfer_id"), failedRetry.transferId);
        if (!execPrepared(&taskUpdate, QStringLiteral("fail transfer after chunk retries"))) {
            return false;
        }

        failedRetries->append(failedRetry);
    }

    return true;
}

bool FaTransferTaskService::recordServerCacheDownloadChunkSent(const QString &transferId,
                                                               int chunkIndex,
                                                               quint64 offset,
                                                               int chunkSize,
                                                               const QString &checksum)
{
    TransferInfo loaded;
    if (!loadTransfer(transferId, &loaded)) {
        return false;
    }
    if (loaded.transferMode != QStringLiteral("SERVER_CACHE")) {
        m_strLastError = QStringLiteral("transfer is not server cache mode");
        return false;
    }

    if (!upsertChunkState(transferId, chunkIndex, offset, chunkSize, QStringLiteral("SENT"), checksum)) {
        return false;
    }

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE ft_transfer_task SET status='TRANSFERRING', "
        "started_at=IF(started_at IS NULL, NOW(), started_at), updated_at=NOW() WHERE transfer_id=:transfer_id"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    return execPrepared(&query, QStringLiteral("record server cache download chunk sent"));
}

bool FaTransferTaskService::findTimedOutServerCacheDownloadRetries(int timeoutSeconds,
                                                                   int maxRetryCount,
                                                                   int limit,
                                                                   QList<ChunkRetryInfo> *retries)
{
    if (!retries) {
        return true;
    }
    retries->clear();

    const int safeTimeoutSeconds = qMax(1, timeoutSeconds);
    const int safeMaxRetryCount = qMax(1, maxRetryCount);
    const int safeLimit = qMax(1, limit);

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT t.transfer_id, t.source_node_id, t.target_node_id, t.file_relative_path, "
        "t.file_name, t.file_size, t.chunk_size AS transfer_chunk_size, "
        "f.cache_file_id, f.server_file_path, c.chunk_index, c.chunk_offset, c.chunk_size, c.retry_count "
        "FROM ft_transfer_chunk c "
        "INNER JOIN ft_transfer_task t ON t.transfer_id=c.transfer_id "
        "INNER JOIN ft_server_cache_file f ON f.transfer_id=t.transfer_id "
        "WHERE c.state='SENT' "
        "AND c.updated_at < DATE_SUB(NOW(), INTERVAL %1 SECOND) "
        "AND c.retry_count < %2 "
        "AND t.route_mode='SERVER_CACHE' AND t.status='TRANSFERRING' "
        "AND f.status='DOWNLOADING' "
        "ORDER BY c.updated_at ASC LIMIT %3")
                      .arg(safeTimeoutSeconds)
                      .arg(safeMaxRetryCount)
                      .arg(safeLimit));
    if (!execPrepared(&query, QStringLiteral("find timed out server cache download retries"))) {
        return false;
    }

    while (query.next()) {
        ChunkRetryInfo retry;
        const QJsonObject meta = parseTransferMeta(query.value(QStringLiteral("file_relative_path")).toString());
        retry.transferId = query.value(QStringLiteral("transfer_id")).toString();
        retry.transferMode = QStringLiteral("SERVER_CACHE");
        retry.sourceNodeId = query.value(QStringLiteral("source_node_id")).toString();
        retry.targetNodeId = query.value(QStringLiteral("target_node_id")).toString();
        retry.sourcePath = meta.value(QStringLiteral("source_path")).toString();
        retry.targetPath = meta.value(QStringLiteral("target_path")).toString();
        retry.fileName = query.value(QStringLiteral("file_name")).toString();
        retry.serverCacheToken = query.value(QStringLiteral("cache_file_id")).toString();
        retry.serverCachePath = query.value(QStringLiteral("server_file_path")).toString();
        retry.fileSize = query.value(QStringLiteral("file_size")).toULongLong();
        retry.transferChunkSize = query.value(QStringLiteral("transfer_chunk_size")).toInt();
        retry.chunkIndex = query.value(QStringLiteral("chunk_index")).toInt();
        retry.chunkOffset = query.value(QStringLiteral("chunk_offset")).toULongLong();
        retry.chunkSize = query.value(QStringLiteral("chunk_size")).toInt();
        retry.retryCount = query.value(QStringLiteral("retry_count")).toInt();
        retry.maxRetryCount = safeMaxRetryCount;
        retries->append(retry);
    }

    return true;
}

bool FaTransferTaskService::failExceededServerCacheDownloadRetries(int timeoutSeconds,
                                                                   int maxRetryCount,
                                                                   int limit,
                                                                   QList<ChunkRetryInfo> *failedRetries)
{
    if (!failedRetries) {
        return true;
    }
    failedRetries->clear();

    const int safeTimeoutSeconds = qMax(1, timeoutSeconds);
    const int safeMaxRetryCount = qMax(1, maxRetryCount);
    const int safeLimit = qMax(1, limit);

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT t.transfer_id, t.source_node_id, t.target_node_id, t.file_relative_path, "
        "t.file_name, t.file_size, t.chunk_size AS transfer_chunk_size, "
        "f.cache_file_id, f.server_file_path, c.chunk_index, c.chunk_offset, c.chunk_size, c.retry_count "
        "FROM ft_transfer_chunk c "
        "INNER JOIN ft_transfer_task t ON t.transfer_id=c.transfer_id "
        "INNER JOIN ft_server_cache_file f ON f.transfer_id=t.transfer_id "
        "WHERE c.state='SENT' "
        "AND c.updated_at < DATE_SUB(NOW(), INTERVAL %1 SECOND) "
        "AND c.retry_count >= %2 "
        "AND t.route_mode='SERVER_CACHE' AND t.status='TRANSFERRING' "
        "AND f.status='DOWNLOADING' "
        "ORDER BY c.updated_at ASC LIMIT %3")
                      .arg(safeTimeoutSeconds)
                      .arg(safeMaxRetryCount)
                      .arg(safeLimit));
    if (!execPrepared(&query, QStringLiteral("find exceeded server cache download retries"))) {
        return false;
    }

    QSet<QString> failedTransfers;
    while (query.next()) {
        ChunkRetryInfo failedRetry;
        failedRetry.transferId = query.value(QStringLiteral("transfer_id")).toString();
        if (failedTransfers.contains(failedRetry.transferId)) {
            continue;
        }
        failedTransfers.insert(failedRetry.transferId);

        const QJsonObject meta = parseTransferMeta(query.value(QStringLiteral("file_relative_path")).toString());
        failedRetry.transferMode = QStringLiteral("SERVER_CACHE");
        failedRetry.sourceNodeId = query.value(QStringLiteral("source_node_id")).toString();
        failedRetry.targetNodeId = query.value(QStringLiteral("target_node_id")).toString();
        failedRetry.sourcePath = meta.value(QStringLiteral("source_path")).toString();
        failedRetry.targetPath = meta.value(QStringLiteral("target_path")).toString();
        failedRetry.fileName = query.value(QStringLiteral("file_name")).toString();
        failedRetry.serverCacheToken = query.value(QStringLiteral("cache_file_id")).toString();
        failedRetry.serverCachePath = query.value(QStringLiteral("server_file_path")).toString();
        failedRetry.fileSize = query.value(QStringLiteral("file_size")).toULongLong();
        failedRetry.transferChunkSize = query.value(QStringLiteral("transfer_chunk_size")).toInt();
        failedRetry.chunkIndex = query.value(QStringLiteral("chunk_index")).toInt();
        failedRetry.chunkOffset = query.value(QStringLiteral("chunk_offset")).toULongLong();
        failedRetry.chunkSize = query.value(QStringLiteral("chunk_size")).toInt();
        failedRetry.retryCount = query.value(QStringLiteral("retry_count")).toInt();
        failedRetry.maxRetryCount = safeMaxRetryCount;

        QSqlQuery chunkUpdate(m_db);
        chunkUpdate.prepare(QStringLiteral(
            "UPDATE ft_transfer_chunk SET state='FAILED', updated_at=NOW() "
            "WHERE transfer_id=:transfer_id AND chunk_index=:chunk_index AND state='SENT'"));
        chunkUpdate.bindValue(QStringLiteral(":transfer_id"), failedRetry.transferId);
        chunkUpdate.bindValue(QStringLiteral(":chunk_index"), failedRetry.chunkIndex);
        if (!execPrepared(&chunkUpdate, QStringLiteral("mark server cache download chunk failed after retries"))) {
            return false;
        }

        const QString failedReason = QStringLiteral("server cache download chunk %1 retry exceeded max count %2")
            .arg(failedRetry.chunkIndex)
            .arg(safeMaxRetryCount);
        QSqlQuery taskUpdate(m_db);
        taskUpdate.prepare(QStringLiteral(
            "UPDATE ft_transfer_task SET status='FAILED', error_message=:error_message, updated_at=NOW() "
            "WHERE transfer_id=:transfer_id AND status='TRANSFERRING'"));
        taskUpdate.bindValue(QStringLiteral(":error_message"), failedReason);
        taskUpdate.bindValue(QStringLiteral(":transfer_id"), failedRetry.transferId);
        if (!execPrepared(&taskUpdate, QStringLiteral("fail server cache download after chunk retries"))) {
            return false;
        }

        failedRetries->append(failedRetry);
    }

    return true;
}

bool FaTransferTaskService::findTimedOutServerCacheUploadRetries(int timeoutSeconds,
                                                                 int maxRetryCount,
                                                                 int limit,
                                                                 QList<ChunkRetryInfo> *retries)
{
    if (!retries) {
        return true;
    }
    retries->clear();

    const int safeTimeoutSeconds = qMax(1, timeoutSeconds);
    const int safeMaxRetryCount = qMax(1, maxRetryCount);
    const int safeLimit = qMax(1, limit);

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT t.transfer_id, t.source_node_id, t.target_node_id, t.file_relative_path, "
        "t.file_name, t.file_size, t.chunk_size AS transfer_chunk_size, "
        "f.cache_file_id, f.server_file_path, c.chunk_index, c.chunk_offset, c.chunk_size, c.retry_count "
        "FROM ft_transfer_chunk c "
        "INNER JOIN ft_transfer_task t ON t.transfer_id=c.transfer_id "
        "INNER JOIN ft_server_cache_file f ON f.transfer_id=t.transfer_id "
        "WHERE c.state='SENT' "
        "AND c.updated_at < DATE_SUB(NOW(), INTERVAL %1 SECOND) "
        "AND c.retry_count < %2 "
        "AND t.route_mode='SERVER_CACHE' AND t.status='READY' "
        "AND f.status='READY' "
        "AND c.chunk_offset + c.chunk_size >= t.file_size "
        "ORDER BY c.updated_at ASC LIMIT %3")
                      .arg(safeTimeoutSeconds)
                      .arg(safeMaxRetryCount)
                      .arg(safeLimit));
    if (!execPrepared(&query, QStringLiteral("find timed out server cache upload retries"))) {
        return false;
    }

    while (query.next()) {
        ChunkRetryInfo retry;
        const QJsonObject meta = parseTransferMeta(query.value(QStringLiteral("file_relative_path")).toString());
        retry.transferId = query.value(QStringLiteral("transfer_id")).toString();
        retry.transferMode = QStringLiteral("SERVER_CACHE");
        retry.sourceNodeId = query.value(QStringLiteral("source_node_id")).toString();
        retry.targetNodeId = query.value(QStringLiteral("target_node_id")).toString();
        retry.sourcePath = meta.value(QStringLiteral("source_path")).toString();
        retry.targetPath = meta.value(QStringLiteral("target_path")).toString();
        retry.fileName = query.value(QStringLiteral("file_name")).toString();
        retry.serverCacheToken = query.value(QStringLiteral("cache_file_id")).toString();
        retry.serverCachePath = query.value(QStringLiteral("server_file_path")).toString();
        retry.fileSize = query.value(QStringLiteral("file_size")).toULongLong();
        retry.transferChunkSize = query.value(QStringLiteral("transfer_chunk_size")).toInt();
        retry.chunkIndex = query.value(QStringLiteral("chunk_index")).toInt();
        retry.chunkOffset = query.value(QStringLiteral("chunk_offset")).toULongLong();
        retry.chunkSize = query.value(QStringLiteral("chunk_size")).toInt();
        retry.retryCount = query.value(QStringLiteral("retry_count")).toInt();
        retry.maxRetryCount = safeMaxRetryCount;
        retry.retryStage = QStringLiteral("SERVER_CACHE_UPLOAD");
        retries->append(retry);
    }

    return true;
}

bool FaTransferTaskService::failExceededServerCacheUploadRetries(int timeoutSeconds,
                                                                 int maxRetryCount,
                                                                 int limit,
                                                                 QList<ChunkRetryInfo> *failedRetries)
{
    if (!failedRetries) {
        return true;
    }
    failedRetries->clear();

    const int safeTimeoutSeconds = qMax(1, timeoutSeconds);
    const int safeMaxRetryCount = qMax(1, maxRetryCount);
    const int safeLimit = qMax(1, limit);

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT t.transfer_id, t.source_node_id, t.target_node_id, t.file_relative_path, "
        "t.file_name, t.file_size, t.chunk_size AS transfer_chunk_size, "
        "f.cache_file_id, f.server_file_path, c.chunk_index, c.chunk_offset, c.chunk_size, c.retry_count "
        "FROM ft_transfer_chunk c "
        "INNER JOIN ft_transfer_task t ON t.transfer_id=c.transfer_id "
        "INNER JOIN ft_server_cache_file f ON f.transfer_id=t.transfer_id "
        "WHERE c.state='SENT' "
        "AND c.updated_at < DATE_SUB(NOW(), INTERVAL %1 SECOND) "
        "AND c.retry_count >= %2 "
        "AND t.route_mode='SERVER_CACHE' AND t.status='READY' "
        "AND f.status='READY' "
        "AND c.chunk_offset + c.chunk_size >= t.file_size "
        "ORDER BY c.updated_at ASC LIMIT %3")
                      .arg(safeTimeoutSeconds)
                      .arg(safeMaxRetryCount)
                      .arg(safeLimit));
    if (!execPrepared(&query, QStringLiteral("find exceeded server cache upload retries"))) {
        return false;
    }

    QSet<QString> failedTransfers;
    while (query.next()) {
        ChunkRetryInfo failedRetry;
        failedRetry.transferId = query.value(QStringLiteral("transfer_id")).toString();
        if (failedTransfers.contains(failedRetry.transferId)) {
            continue;
        }
        failedTransfers.insert(failedRetry.transferId);

        const QJsonObject meta = parseTransferMeta(query.value(QStringLiteral("file_relative_path")).toString());
        failedRetry.transferMode = QStringLiteral("SERVER_CACHE");
        failedRetry.sourceNodeId = query.value(QStringLiteral("source_node_id")).toString();
        failedRetry.targetNodeId = query.value(QStringLiteral("target_node_id")).toString();
        failedRetry.sourcePath = meta.value(QStringLiteral("source_path")).toString();
        failedRetry.targetPath = meta.value(QStringLiteral("target_path")).toString();
        failedRetry.fileName = query.value(QStringLiteral("file_name")).toString();
        failedRetry.serverCacheToken = query.value(QStringLiteral("cache_file_id")).toString();
        failedRetry.serverCachePath = query.value(QStringLiteral("server_file_path")).toString();
        failedRetry.fileSize = query.value(QStringLiteral("file_size")).toULongLong();
        failedRetry.transferChunkSize = query.value(QStringLiteral("transfer_chunk_size")).toInt();
        failedRetry.chunkIndex = query.value(QStringLiteral("chunk_index")).toInt();
        failedRetry.chunkOffset = query.value(QStringLiteral("chunk_offset")).toULongLong();
        failedRetry.chunkSize = query.value(QStringLiteral("chunk_size")).toInt();
        failedRetry.retryCount = query.value(QStringLiteral("retry_count")).toInt();
        failedRetry.maxRetryCount = safeMaxRetryCount;
        failedRetry.retryStage = QStringLiteral("SERVER_CACHE_UPLOAD");
        failedRetry.failedReason = QStringLiteral("server cache upload chunk %1 retry exceeded max count %2")
            .arg(failedRetry.chunkIndex)
            .arg(safeMaxRetryCount);

        QSqlQuery chunkUpdate(m_db);
        chunkUpdate.prepare(QStringLiteral(
            "UPDATE ft_transfer_chunk SET state='FAILED', updated_at=NOW() "
            "WHERE transfer_id=:transfer_id AND chunk_index=:chunk_index AND state='SENT'"));
        chunkUpdate.bindValue(QStringLiteral(":transfer_id"), failedRetry.transferId);
        chunkUpdate.bindValue(QStringLiteral(":chunk_index"), failedRetry.chunkIndex);
        if (!execPrepared(&chunkUpdate, QStringLiteral("mark server cache upload chunk failed after retries"))) {
            return false;
        }

        QSqlQuery taskUpdate(m_db);
        taskUpdate.prepare(QStringLiteral(
            "UPDATE ft_transfer_task SET status='FAILED', error_message=:error_message, updated_at=NOW() "
            "WHERE transfer_id=:transfer_id AND status='READY'"));
        taskUpdate.bindValue(QStringLiteral(":error_message"), failedRetry.failedReason);
        taskUpdate.bindValue(QStringLiteral(":transfer_id"), failedRetry.transferId);
        if (!execPrepared(&taskUpdate, QStringLiteral("fail server cache upload after chunk retries"))) {
            return false;
        }

        failedRetries->append(failedRetry);
    }

    return true;
}

bool FaTransferTaskService::handleCancel(const Protocol::MessageEnvelope &request,
                                         const QString &boundNodeId,
                                         Protocol::MessageEnvelope *response,
                                         TransferInfo *transferInfo)
{
    const QString transferId = request.body.value(QStringLiteral("transfer_id")).toString();
    TransferInfo loaded;
    if (!loadTransfer(transferId, &loaded)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::TransferCancelRsp),
                                      Protocol::ErrorCode::TransferNotFound,
                                      QStringLiteral("transfer not found"));
        return true;
    }

    if (loaded.sourceNodeId != boundNodeId && loaded.targetNodeId != boundNodeId) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::TransferCancelRsp),
                                      Protocol::ErrorCode::InvalidSession,
                                      QStringLiteral("node is not part of transfer"));
        return true;
    }

    if (loaded.taskStatus == QStringLiteral("FINISHED") ||
        loaded.taskStatus == QStringLiteral("CANCELED") ||
        loaded.taskStatus == QStringLiteral("EXPIRED")) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::TransferCancelRsp),
                                      Protocol::ErrorCode::TransferStateInvalid,
                                      QStringLiteral("transfer already in terminal state: %1").arg(loaded.taskStatus));
        return true;
    }

    if (!updateTransferStatus(loaded.transferId, QStringLiteral("CANCELED"), QStringLiteral("cancelled by user"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::TransferCancelRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_strLastError);
        return true;
    }

    if (loaded.transferMode == QStringLiteral("SERVER_CACHE")) {
        updateServerCacheFileStatus(loaded.transferId, QStringLiteral("CANCELED"));
    }

    loaded.taskStatus = QStringLiteral("CANCELED");
    loaded.failedReason = QStringLiteral("cancelled by user");
    if (transferInfo) {
        *transferInfo = loaded;
    }

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("cancelled"));
    body.insert(QStringLiteral("transfer"), transferToJson(loaded));
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::TransferCancelRsp), body);
    return true;
}

bool FaTransferTaskService::insertServerCacheFile(const TransferInfo &transferInfo)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_server_cache_file (cache_file_id, task_id, transfer_id, source_node_id, target_node_id, "
        "server_file_name, server_file_path, origin_file_name, file_size, file_hash, status, expire_at) "
        "VALUES (:cache_file_id, :task_id, :transfer_id, :source_node_id, :target_node_id, "
        ":server_file_name, :server_file_path, :origin_file_name, :file_size, '', 'UPLOADING', DATE_ADD(NOW(), INTERVAL 1 DAY))"));
    query.bindValue(QStringLiteral(":cache_file_id"), transferInfo.serverCacheToken);
    query.bindValue(QStringLiteral(":task_id"), transferInfo.transferId);
    query.bindValue(QStringLiteral(":transfer_id"), transferInfo.transferId);
    query.bindValue(QStringLiteral(":source_node_id"), transferInfo.sourceNodeId);
    query.bindValue(QStringLiteral(":target_node_id"), transferInfo.targetNodeId);
    query.bindValue(QStringLiteral(":server_file_name"), QFileInfo(transferInfo.serverCachePath).fileName());
    query.bindValue(QStringLiteral(":server_file_path"), transferInfo.serverCachePath);
    query.bindValue(QStringLiteral(":origin_file_name"), transferInfo.fileName);
    query.bindValue(QStringLiteral(":file_size"), QVariant::fromValue<qulonglong>(transferInfo.fileSize));
    return execPrepared(&query, QStringLiteral("insert server cache file"));
}

bool FaTransferTaskService::cleanupExpiredServerCacheFiles()
{
    QSqlQuery selectQuery(m_db);
    selectQuery.prepare(QStringLiteral(
        "SELECT id, transfer_id, server_file_path FROM ft_server_cache_file "
        "WHERE status IN ('UPLOADING','READY','DOWNLOADING') AND expire_at IS NOT NULL AND expire_at < NOW()"));
    if (!execPrepared(&selectQuery, QStringLiteral("select expired server cache files"))) {
        return false;
    }

    struct ExpiredCacheFile
    {
        quint64 id = 0;
        QString transferId;
        QString storagePath;
    };
    QList<ExpiredCacheFile> expiredFiles;
    while (selectQuery.next()) {
        ExpiredCacheFile expiredFile;
        expiredFile.id = selectQuery.value(QStringLiteral("id")).toULongLong();
        expiredFile.transferId = selectQuery.value(QStringLiteral("transfer_id")).toString();
        expiredFile.storagePath = selectQuery.value(QStringLiteral("server_file_path")).toString();
        expiredFiles.append(expiredFile);
    }

    for (const ExpiredCacheFile &expiredFile : expiredFiles) {
        if (!expiredFile.storagePath.isEmpty()) {
            QFile::remove(expiredFile.storagePath);
        }

        QSqlQuery updateCache(m_db);
        updateCache.prepare(QStringLiteral(
            "UPDATE ft_server_cache_file SET status='EXPIRED', updated_at=NOW() WHERE id=:id"));
        updateCache.bindValue(QStringLiteral(":id"), QVariant::fromValue<qulonglong>(expiredFile.id));
        if (!execPrepared(&updateCache, QStringLiteral("expire server cache file"))) {
            return false;
        }

        if (!expiredFile.transferId.isEmpty()) {
            QSqlQuery updateTask(m_db);
            updateTask.prepare(QStringLiteral(
                "UPDATE ft_transfer_task SET status='EXPIRED', updated_at=NOW() "
                "WHERE transfer_id=:transfer_id AND status <> 'FINISHED'"));
            updateTask.bindValue(QStringLiteral(":transfer_id"), expiredFile.transferId);
            if (!execPrepared(&updateTask, QStringLiteral("expire server cache transfer"))) {
                return false;
            }
        }
    }

    if (!expiredFiles.isEmpty()) {
        FaLogger::info(QStringLiteral("expired server cache files cleaned: %1").arg(expiredFiles.size()));
    }
    return true;
}

bool FaTransferTaskService::loadServerCacheFile(const QString &transferId,
                                                QString *cacheToken,
                                                QString *storagePath,
                                                QString *cacheStatus)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT cache_file_id, server_file_path, status FROM ft_server_cache_file "
        "WHERE transfer_id=:transfer_id LIMIT 1"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    if (!execPrepared(&query, QStringLiteral("load server cache file"))) {
        return false;
    }
    if (!query.next()) {
        m_strLastError = QStringLiteral("server cache file not found");
        return false;
    }
    if (cacheToken) {
        *cacheToken = query.value(QStringLiteral("cache_file_id")).toString();
    }
    if (storagePath) {
        *storagePath = query.value(QStringLiteral("server_file_path")).toString();
    }
    if (cacheStatus) {
        *cacheStatus = query.value(QStringLiteral("status")).toString();
    }
    return true;
}

bool FaTransferTaskService::updateServerCacheFileStatus(const QString &transferId, const QString &status)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE ft_server_cache_file SET status=:status, updated_at=NOW() "
        "WHERE transfer_id=:transfer_id"));
    query.bindValue(QStringLiteral(":status"), status);
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    return execPrepared(&query, QStringLiteral("update server cache file status"));
}

bool FaTransferTaskService::failTransferChunk(const TransferInfo &transferInfo,
                                              int chunkIndex,
                                              quint64 offset,
                                              int chunkSize,
                                              const QString &reason)
{
    if (!upsertChunkState(transferInfo.transferId,
                          chunkIndex,
                          offset,
                          chunkSize,
                          QStringLiteral("FAILED"),
                          QString())) {
        return false;
    }

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE ft_transfer_task SET status='FAILED', error_message=:error_message, updated_at=NOW() "
        "WHERE transfer_id=:transfer_id AND status <> 'FINISHED'"));
    query.bindValue(QStringLiteral(":error_message"), reason);
    query.bindValue(QStringLiteral(":transfer_id"), transferInfo.transferId);
    if (!execPrepared(&query, QStringLiteral("fail transfer chunk"))) {
        return false;
    }

    if (transferInfo.transferMode == QStringLiteral("SERVER_CACHE")) {
        QSqlQuery cacheQuery(m_db);
        cacheQuery.prepare(QStringLiteral(
            "UPDATE ft_server_cache_file SET status='FAILED', updated_at=NOW() "
            "WHERE transfer_id=:transfer_id AND status <> 'DELETED'"));
        cacheQuery.bindValue(QStringLiteral(":transfer_id"), transferInfo.transferId);
        if (!execPrepared(&cacheQuery, QStringLiteral("fail server cache file"))) {
            return false;
        }
    }

    return true;
}

QString FaTransferTaskService::createServerCacheToken(const QString &transferId) const
{
    return QStringLiteral("sct_%1_%2")
        .arg(transferId, QUuid::createUuid().toString(QUuid::WithoutBraces).left(12));
}

QString FaTransferTaskService::serverCacheStoragePath(const QString &transferId, const QString &fileName) const
{
    const QString safeName = QFileInfo(fileName).fileName().isEmpty() ? QStringLiteral("cache.bin") : QFileInfo(fileName).fileName();
    return QDir::toNativeSeparators(QDir::current().absoluteFilePath(
        QStringLiteral("server_cache/%1_%2").arg(transferId, safeName)));
}

} // 命名空间 Server
} // 命名空间 FileAuto
