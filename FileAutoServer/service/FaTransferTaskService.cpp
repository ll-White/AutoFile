#include "FaTransferTaskService.h"

#include "log/FaLogger.h"

#include <QtCore/QDateTime>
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

const char kDriverName[] = "QMYSQL";
const char kHostName[] = "127.0.0.1";
const int kPort = 3306;
const char kUserName[] = "root";
const char kPassword[] = "123123";
const char kDatabaseName[] = "FileAuto";

QString bodyString(const QJsonObject &body, const QString &key, const QString &fallback = QString())
{
    const QString value = body.value(key).toString();
    return value.isEmpty() ? fallback : value;
}

} // namespace

FaTransferTaskService::FaTransferTaskService(QObject *parent)
    : QObject(parent)
    , m_connectionName(QStringLiteral("FileAutoTransferTaskService"))
{
}

FaTransferTaskService::~FaTransferTaskService()
{
    const QString connectionName = m_connectionName;
    if (m_database.isValid()) {
        m_database.close();
        m_database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
    }
}

bool FaTransferTaskService::open()
{
    m_database = QSqlDatabase::addDatabase(QString::fromLatin1(kDriverName), m_connectionName);
    m_database.setHostName(QString::fromLatin1(kHostName));
    m_database.setPort(kPort);
    m_database.setDatabaseName(QString::fromLatin1(kDatabaseName));
    m_database.setUserName(QString::fromLatin1(kUserName));
    m_database.setPassword(QString::fromLatin1(kPassword));

    if (!m_database.open()) {
        m_lastError = m_database.lastError().text();
        return false;
    }

    FaLogger::info(QStringLiteral("transfer task database connection ready"));
    cleanupExpiredServerCacheFiles();
    return true;
}

QString FaTransferTaskService::lastError() const
{
    return m_lastError;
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
    created.taskStatus = created.transferMode == QStringLiteral("SERVER_CACHE") ? QStringLiteral("READY") : QStringLiteral("PENDING_ACCEPT");
    if (created.transferMode == QStringLiteral("SERVER_CACHE")) {
        created.serverCacheToken = createServerCacheToken(created.transferId);
        created.serverCachePath = serverCacheStoragePath(created.transferId, created.fileName);
    }

    if (created.sourceNodeId != boundNodeId || created.targetNodeId.isEmpty() ||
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
                                      m_lastError);
        return true;
    }

    if (created.transferMode == QStringLiteral("SERVER_CACHE") && !insertServerCacheFile(created)) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::TransferCreateRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_lastError);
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
    if (!updateTransferStatus(loaded.transferId, loaded.taskStatus, failedReason)) {
        *statusNotify = makeErrorResponse(response,
                                          QString::fromLatin1(Protocol::Command::TransferStatusNotify),
                                          Protocol::ErrorCode::InternalError,
                                          m_lastError);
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
        m_lastError = QStringLiteral("chunk source node mismatch");
        return false;
    }

    const int chunkIndex = chunk.body.value(QStringLiteral("chunk_index")).toInt();
    const quint64 offset = chunk.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkSize = chunk.body.value(QStringLiteral("chunk_size")).toInt();
    const QString checksum = chunk.body.value(QStringLiteral("chunk_checksum")).toString();
    if (!upsertChunkState(transferId, chunkIndex, offset, chunkSize, QStringLiteral("SENT"), checksum)) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE ft_transfer_task SET task_status='TRANSFERRING', sent_bytes=GREATEST(sent_bytes, :sent_bytes), "
        "started_at=IF(started_at IS NULL, NOW(), started_at), updated_at=NOW() WHERE transfer_id=:transfer_id"));
    query.bindValue(QStringLiteral(":sent_bytes"), QVariant::fromValue<qulonglong>(offset + static_cast<quint64>(chunkSize)));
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
        m_lastError = QStringLiteral("chunk ack target node mismatch");
        return false;
    }

    const int chunkIndex = ack.body.value(QStringLiteral("chunk_index")).toInt();
    const quint64 offset = ack.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkSize = ack.body.value(QStringLiteral("received_size")).toInt();
    const bool isLastChunk = ack.body.value(QStringLiteral("is_last_chunk")).toBool(false);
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

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT chunk_index FROM ft_transfer_chunk "
        "WHERE transfer_id=:transfer_id AND chunk_status='ACKED' ORDER BY chunk_index"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    if (!execPrepared(&query, QStringLiteral("query resume chunks"))) {
        *response = makeErrorResponse(request,
                                      QString::fromLatin1(Protocol::Command::FileTransferResumeQueryRsp),
                                      Protocol::ErrorCode::InternalError,
                                      m_lastError);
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
    const quint64 resumeFromOffset = qMin<quint64>(
        loaded.fileSize,
        static_cast<quint64>(resumeFromChunk) * static_cast<quint64>(loaded.chunkSize));

    QJsonObject body = Protocol::makeResultBody(Protocol::ErrorCode::Success, QStringLiteral("ok"));
    body.insert(QStringLiteral("transfer_id"), loaded.transferId);
    body.insert(QStringLiteral("resume_from_chunk"), resumeFromChunk);
    body.insert(QStringLiteral("resume_from_offset"), QString::number(resumeFromOffset));
    body.insert(QStringLiteral("received_chunk_indexes"), receivedChunks);
    body.insert(QStringLiteral("task_status"), loaded.taskStatus);
    *response = makeResponse(request, QString::fromLatin1(Protocol::Command::FileTransferResumeQueryRsp), body);
    return true;
}

bool FaTransferTaskService::recordServerCacheUploadChunk(const Protocol::MessageEnvelope &chunk,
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
        m_lastError = QStringLiteral("transfer is not server cache mode");
        return false;
    }
    if (loaded.sourceNodeId != boundNodeId) {
        m_lastError = QStringLiteral("server cache upload source node mismatch");
        return false;
    }

    QString cacheToken;
    QString storagePath;
    QString cacheStatus;
    if (!loadServerCacheFile(transferId, &cacheToken, &storagePath, &cacheStatus)) {
        return false;
    }

    const QByteArray payload = QByteArray::fromBase64(chunk.body.value(QStringLiteral("payload_base64")).toString().toUtf8());
    const int chunkIndex = chunk.body.value(QStringLiteral("chunk_index")).toInt();
    const quint64 offset = chunk.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkSize = payload.size();
    const bool isLastChunk = chunk.body.value(QStringLiteral("is_last_chunk")).toBool(false);
    const QString checksum = chunk.body.value(QStringLiteral("chunk_checksum")).toString();

    QDir dir(QFileInfo(storagePath).absolutePath());
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        m_lastError = QStringLiteral("create server cache dir failed: %1").arg(dir.absolutePath());
        return false;
    }

    QFile file(storagePath);
    if (!file.open(QIODevice::ReadWrite)) {
        m_lastError = QStringLiteral("open server cache file failed: %1").arg(storagePath);
        return false;
    }
    if (!file.seek(static_cast<qint64>(offset))) {
        m_lastError = QStringLiteral("seek server cache file failed: %1").arg(storagePath);
        return false;
    }
    if (file.write(payload) != payload.size()) {
        m_lastError = QStringLiteral("write server cache file failed: %1").arg(storagePath);
        return false;
    }
    file.close();

    if (!upsertChunkState(transferId, chunkIndex, offset, chunkSize, QStringLiteral("SENT"), checksum)) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE ft_transfer_task SET task_status=:task_status, sent_bytes=GREATEST(sent_bytes, :sent_bytes), "
        "started_at=IF(started_at IS NULL, NOW(), started_at), updated_at=NOW() WHERE transfer_id=:transfer_id"));
    query.bindValue(QStringLiteral(":task_status"), isLastChunk ? QStringLiteral("READY") : QStringLiteral("TRANSFERRING"));
    query.bindValue(QStringLiteral(":sent_bytes"), QVariant::fromValue<qulonglong>(offset + static_cast<quint64>(chunkSize)));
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
        m_lastError = QStringLiteral("transfer is not server cache mode");
        return false;
    }
    if (loaded.targetNodeId != boundNodeId) {
        m_lastError = QStringLiteral("server cache download target node mismatch");
        return false;
    }

    const int chunkIndex = ack.body.value(QStringLiteral("chunk_index")).toInt();
    const quint64 offset = ack.body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong();
    const int chunkSize = ack.body.value(QStringLiteral("received_size")).toInt();
    const bool isLastChunk = ack.body.value(QStringLiteral("is_last_chunk")).toBool(false);
    if (!updateProgressAfterAck(transferId, chunkIndex, offset, chunkSize, isLastChunk)) {
        return false;
    }
    if (isLastChunk && !updateServerCacheFileStatus(transferId, QStringLiteral("READY"))) {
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

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_transfer_task (transfer_id, transfer_mode, direction, source_node_id, target_node_id, relay_path_json, "
        "source_path, target_path, file_name, file_size, chunk_size, chunk_total, task_status) "
        "VALUES (:transfer_id, :transfer_mode, :direction, :source_node_id, :target_node_id, :relay_path_json, "
        ":source_path, :target_path, :file_name, :file_size, :chunk_size, :chunk_total, :task_status)"));
    query.bindValue(QStringLiteral(":transfer_id"), transferInfo.transferId);
    query.bindValue(QStringLiteral(":transfer_mode"), transferInfo.transferMode);
    query.bindValue(QStringLiteral(":direction"), transferInfo.direction);
    query.bindValue(QStringLiteral(":source_node_id"), transferInfo.sourceNodeId);
    query.bindValue(QStringLiteral(":target_node_id"), transferInfo.targetNodeId);
    query.bindValue(QStringLiteral(":relay_path_json"), relayPathJson);
    query.bindValue(QStringLiteral(":source_path"), transferInfo.sourcePath);
    query.bindValue(QStringLiteral(":target_path"), transferInfo.targetPath);
    query.bindValue(QStringLiteral(":file_name"), transferInfo.fileName);
    query.bindValue(QStringLiteral(":file_size"), QVariant::fromValue<qulonglong>(transferInfo.fileSize));
    query.bindValue(QStringLiteral(":chunk_size"), transferInfo.chunkSize);
    const int chunkTotal = transferInfo.fileSize == 0 ? 0 : static_cast<int>((transferInfo.fileSize + transferInfo.chunkSize - 1) / transferInfo.chunkSize);
    query.bindValue(QStringLiteral(":chunk_total"), chunkTotal);
    query.bindValue(QStringLiteral(":task_status"), transferInfo.taskStatus);
    return execPrepared(&query, QStringLiteral("insert transfer task"));
}

bool FaTransferTaskService::updateTransferStatus(const QString &transferId, const QString &status, const QString &failedReason)
{
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE ft_transfer_task SET task_status=:task_status, failed_reason=:failed_reason, "
        "accepted_at=IF(:task_status='READY', NOW(), accepted_at), updated_at=NOW() "
        "WHERE transfer_id=:transfer_id"));
    query.bindValue(QStringLiteral(":task_status"), status);
    query.bindValue(QStringLiteral(":failed_reason"), failedReason);
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    return execPrepared(&query, QStringLiteral("update transfer status"));
}

bool FaTransferTaskService::loadTransfer(const QString &transferId, TransferInfo *transferInfo)
{
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT transfer_id, transfer_mode, direction, source_node_id, target_node_id, file_name, source_path, target_path, "
        "file_size, chunk_size, task_status FROM ft_transfer_task WHERE transfer_id=:transfer_id LIMIT 1"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    if (!execPrepared(&query, QStringLiteral("load transfer"))) {
        return false;
    }
    if (!query.next()) {
        m_lastError = QStringLiteral("transfer not found");
        return false;
    }

    if (transferInfo) {
        transferInfo->transferId = query.value(QStringLiteral("transfer_id")).toString();
        transferInfo->transferMode = query.value(QStringLiteral("transfer_mode")).toString();
        transferInfo->direction = query.value(QStringLiteral("direction")).toString();
        transferInfo->sourceNodeId = query.value(QStringLiteral("source_node_id")).toString();
        transferInfo->targetNodeId = query.value(QStringLiteral("target_node_id")).toString();
        transferInfo->fileName = query.value(QStringLiteral("file_name")).toString();
        transferInfo->sourcePath = query.value(QStringLiteral("source_path")).toString();
        transferInfo->targetPath = query.value(QStringLiteral("target_path")).toString();
        transferInfo->fileSize = query.value(QStringLiteral("file_size")).toULongLong();
        transferInfo->chunkSize = query.value(QStringLiteral("chunk_size")).toInt();
        transferInfo->taskStatus = query.value(QStringLiteral("task_status")).toString();
    }
    return true;
}

bool FaTransferTaskService::execPrepared(QSqlQuery *query, const QString &context)
{
    if (!query->exec()) {
        m_lastError = QStringLiteral("%1 failed: %2").arg(context, query->lastError().text());
        FaLogger::error(m_lastError);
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
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_transfer_chunk (transfer_id, chunk_index, chunk_offset, chunk_size, chunk_checksum, chunk_status, last_send_time) "
        "VALUES (:transfer_id, :chunk_index, :chunk_offset, :chunk_size, :chunk_checksum, :chunk_status, NOW()) "
        "ON DUPLICATE KEY UPDATE chunk_offset=VALUES(chunk_offset), chunk_size=VALUES(chunk_size), "
        "chunk_checksum=VALUES(chunk_checksum), chunk_status=VALUES(chunk_status), last_send_time=NOW(), updated_at=NOW()"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    query.bindValue(QStringLiteral(":chunk_index"), chunkIndex);
    query.bindValue(QStringLiteral(":chunk_offset"), QVariant::fromValue<qulonglong>(offset));
    query.bindValue(QStringLiteral(":chunk_size"), chunkSize);
    query.bindValue(QStringLiteral(":chunk_checksum"), checksum);
    query.bindValue(QStringLiteral(":chunk_status"), state);
    return execPrepared(&query, QStringLiteral("upsert chunk state"));
}

bool FaTransferTaskService::updateProgressAfterAck(const QString &transferId,
                                                   int chunkIndex,
                                                   quint64 offset,
                                                   int chunkSize,
                                                   bool isLastChunk)
{
    QSqlQuery chunkQuery(m_database);
    chunkQuery.prepare(QStringLiteral(
        "UPDATE ft_transfer_chunk SET chunk_status='ACKED', ack_time=NOW(), updated_at=NOW() "
        "WHERE transfer_id=:transfer_id AND chunk_index=:chunk_index"));
    chunkQuery.bindValue(QStringLiteral(":transfer_id"), transferId);
    chunkQuery.bindValue(QStringLiteral(":chunk_index"), chunkIndex);
    if (!execPrepared(&chunkQuery, QStringLiteral("ack chunk"))) {
        return false;
    }

    QSqlQuery taskQuery(m_database);
    taskQuery.prepare(QStringLiteral(
        "UPDATE ft_transfer_task SET acked_bytes=GREATEST(acked_bytes, :acked_bytes), "
        "progress_bytes=GREATEST(progress_bytes, :acked_bytes), "
        "task_status=IF(:is_finished=1, 'FINISHED', task_status), "
        "finished_at=IF(:is_finished=1, NOW(), finished_at), updated_at=NOW() "
        "WHERE transfer_id=:transfer_id"));
    taskQuery.bindValue(QStringLiteral(":acked_bytes"), QVariant::fromValue<qulonglong>(offset + static_cast<quint64>(chunkSize)));
    taskQuery.bindValue(QStringLiteral(":is_finished"), isLastChunk ? 1 : 0);
    taskQuery.bindValue(QStringLiteral(":transfer_id"), transferId);
    return execPrepared(&taskQuery, QStringLiteral("update ack progress"));
}

bool FaTransferTaskService::insertServerCacheFile(const TransferInfo &transferInfo)
{
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO ft_server_cache_file (cache_file_id, transfer_id, source_node_id, target_node_id, cache_token, "
        "file_name, file_size, checksum_type, storage_path, cache_status, expire_time) "
        "VALUES (:cache_file_id, :transfer_id, :source_node_id, :target_node_id, :cache_token, "
        ":file_name, :file_size, 'sha256', :storage_path, 'UPLOADING', DATE_ADD(NOW(), INTERVAL 1 DAY))"));
    query.bindValue(QStringLiteral(":cache_file_id"), QStringLiteral("cache_%1").arg(transferInfo.transferId));
    query.bindValue(QStringLiteral(":transfer_id"), transferInfo.transferId);
    query.bindValue(QStringLiteral(":source_node_id"), transferInfo.sourceNodeId);
    query.bindValue(QStringLiteral(":target_node_id"), transferInfo.targetNodeId);
    query.bindValue(QStringLiteral(":cache_token"), transferInfo.serverCacheToken);
    query.bindValue(QStringLiteral(":file_name"), transferInfo.fileName);
    query.bindValue(QStringLiteral(":file_size"), QVariant::fromValue<qulonglong>(transferInfo.fileSize));
    query.bindValue(QStringLiteral(":storage_path"), transferInfo.serverCachePath);
    return execPrepared(&query, QStringLiteral("insert server cache file"));
}

bool FaTransferTaskService::cleanupExpiredServerCacheFiles()
{
    QSqlQuery selectQuery(m_database);
    selectQuery.prepare(QStringLiteral(
        "SELECT id, transfer_id, storage_path FROM ft_server_cache_file "
        "WHERE cache_status IN ('UPLOADING','READY','DOWNLOADING') AND expire_time IS NOT NULL AND expire_time < NOW()"));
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
        expiredFile.storagePath = selectQuery.value(QStringLiteral("storage_path")).toString();
        expiredFiles.append(expiredFile);
    }

    for (const ExpiredCacheFile &expiredFile : expiredFiles) {
        if (!expiredFile.storagePath.isEmpty()) {
            QFile::remove(expiredFile.storagePath);
        }

        QSqlQuery updateCache(m_database);
        updateCache.prepare(QStringLiteral(
            "UPDATE ft_server_cache_file SET cache_status='EXPIRED', updated_at=NOW() WHERE id=:id"));
        updateCache.bindValue(QStringLiteral(":id"), QVariant::fromValue<qulonglong>(expiredFile.id));
        if (!execPrepared(&updateCache, QStringLiteral("expire server cache file"))) {
            return false;
        }

        if (!expiredFile.transferId.isEmpty()) {
            QSqlQuery updateTask(m_database);
            updateTask.prepare(QStringLiteral(
                "UPDATE ft_transfer_task SET task_status='EXPIRED', updated_at=NOW() "
                "WHERE transfer_id=:transfer_id AND task_status <> 'FINISHED'"));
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
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT cache_token, storage_path, cache_status FROM ft_server_cache_file "
        "WHERE transfer_id=:transfer_id LIMIT 1"));
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    if (!execPrepared(&query, QStringLiteral("load server cache file"))) {
        return false;
    }
    if (!query.next()) {
        m_lastError = QStringLiteral("server cache file not found");
        return false;
    }
    if (cacheToken) {
        *cacheToken = query.value(QStringLiteral("cache_token")).toString();
    }
    if (storagePath) {
        *storagePath = query.value(QStringLiteral("storage_path")).toString();
    }
    if (cacheStatus) {
        *cacheStatus = query.value(QStringLiteral("cache_status")).toString();
    }
    return true;
}

bool FaTransferTaskService::updateServerCacheFileStatus(const QString &transferId, const QString &status)
{
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE ft_server_cache_file SET cache_status=:cache_status, updated_at=NOW() "
        "WHERE transfer_id=:transfer_id"));
    query.bindValue(QStringLiteral(":cache_status"), status);
    query.bindValue(QStringLiteral(":transfer_id"), transferId);
    return execPrepared(&query, QStringLiteral("update server cache file status"));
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

} // namespace Server
} // namespace FileAuto
