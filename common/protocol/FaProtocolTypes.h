#pragma once

#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <QtCore/QStringList>

namespace FileAuto {
namespace Protocol {

namespace MessageType {
const char Cmd[] = "CMD";
const char Rsp[] = "RSP";
const char Event[] = "EVENT";
const char Bin[] = "BIN";
} // namespace MessageType

namespace Command {
const char NodeRegisterReq[] = "NODE_REGISTER_REQ";
const char NodeRegisterRsp[] = "NODE_REGISTER_RSP";
const char NodeHeartbeatReq[] = "NODE_HEARTBEAT_REQ";
const char NodeHeartbeatRsp[] = "NODE_HEARTBEAT_RSP";
const char NodeListReq[] = "NODE_LIST_REQ";
const char NodeListRsp[] = "NODE_LIST_RSP";
const char OnlineNodeListReq[] = "ONLINE_NODE_LIST_REQ";
const char OnlineNodeListRsp[] = "ONLINE_NODE_LIST_RSP";
const char NodeTreeReq[] = "NODE_TREE_REQ";
const char NodeTreeRsp[] = "NODE_TREE_RSP";
const char BrowseRootsReq[] = "BROWSE_ROOTS_REQ";
const char BrowseRootsRsp[] = "BROWSE_ROOTS_RSP";
const char BrowseListReq[] = "BROWSE_LIST_REQ";
const char BrowseListRsp[] = "BROWSE_LIST_RSP";
const char BrowseStatReq[] = "BROWSE_STAT_REQ";
const char BrowseStatRsp[] = "BROWSE_STAT_RSP";
const char RepoRegisterReq[] = "REPO_REGISTER_REQ";
const char RepoRegisterRsp[] = "REPO_REGISTER_RSP";
const char RepoDisableReq[] = "REPO_DISABLE_REQ";
const char RepoDisableRsp[] = "REPO_DISABLE_RSP";
const char RepoListReq[] = "REPO_LIST_REQ";
const char RepoListRsp[] = "REPO_LIST_RSP";
const char RepoBrowseReq[] = "REPO_BROWSE_REQ";
const char RepoBrowseRsp[] = "REPO_BROWSE_RSP";
const char TransferCreateReq[] = "TRANSFER_CREATE_REQ";
const char TransferCreateRsp[] = "TRANSFER_CREATE_RSP";
const char TransferAcceptReq[] = "TRANSFER_ACCEPT_REQ";
const char TransferAcceptRsp[] = "TRANSFER_ACCEPT_RSP";
const char TransferStatusNotify[] = "TRANSFER_STATUS_NOTIFY";
const char FileTransferResumeQueryReq[] = "FILE_TRANSFER_RESUME_QUERY_REQ";
const char FileTransferResumeQueryRsp[] = "FILE_TRANSFER_RESUME_QUERY_RSP";
const char FileChunk[] = "FILE_CHUNK";
const char FileChunkAck[] = "FILE_CHUNK_ACK";
const char FileChunkRetryNotify[] = "FILE_CHUNK_RETRY_NOTIFY";
const char FileStreamEnd[] = "FILE_STREAM_END";
const char ServerCacheUploadChunk[] = "SERVER_CACHE_UPLOAD_CHUNK";
const char ServerCacheUploadAck[] = "SERVER_CACHE_UPLOAD_ACK";
const char ServerCacheDownloadReq[] = "SERVER_CACHE_DOWNLOAD_REQ";
const char ServerCacheDownloadChunk[] = "SERVER_CACHE_DOWNLOAD_CHUNK";
const char ServerCacheDownloadAck[] = "SERVER_CACHE_DOWNLOAD_ACK";
const char Unknown[] = "UNKNOWN";
} // namespace Command

namespace ErrorCode {
const int Success = 0;
const int InvalidToken = 1001;
const int InvalidSession = 1002;
const int NodeNotRegistered = 1003;
const int DisabledNode = 1004;
const int InvalidParam = 1501;
const int BadMessage = 1502;
const int InternalError = 1503;
const int RepoNotFound = 1401;
const int RepoUnavailable = 1402;
const int RepoPermissionDenied = 1403;
const int AccessDenied = 1404;
const int TransferNotFound = 1301;
const int TransferStateInvalid = 1302;
const int ChunkMismatch = 1305;
const int TransferTimeout = 1306;
} // namespace ErrorCode

namespace ProtocolFeature {
const char BinaryChunkAck[] = "binary_chunk_ack";
const char LegacyJsonChunkAck[] = "legacy_json_chunk_ack";
} // namespace ProtocolFeature

namespace AckTransport {
const char BinaryFrame[] = "binary_frame";
const char LegacyJson[] = "legacy_json";
} // namespace AckTransport

namespace AckProtocol {
const int CurrentVersion = 1;
const int LegacyJsonDeprecatedSinceVersion = 1;
const int LegacyJsonRemoveInVersion = 2;
const char HeaderJsonEnvelope[] = "header_json_envelope";
const char StructuredPayloadV2[] = "structured_payload_v2";
inline bool acceptsLegacyJsonAck(int ackProtocolVersion)
{
    return ackProtocolVersion < LegacyJsonRemoveInVersion;
}
inline const char *binaryPayloadFormat(int ackProtocolVersion)
{
    return ackProtocolVersion >= LegacyJsonRemoveInVersion ? StructuredPayloadV2 : HeaderJsonEnvelope;
}
} // namespace AckProtocol

struct MessageHeader
{
    int version = 1;
    QString msgType;
    QString cmd;
    QString requestId;
    QString sessionId;
    QString fromNodeId;
    QString toNodeId;
    QStringList routePath;
    qint64 timestamp = 0;
    bool needAck = false;
};

struct MessageEnvelope
{
    MessageHeader header;
    QJsonObject body;
};

MessageHeader createHeader(const QString &msgType,
                           const QString &cmd,
                           const QString &fromNodeId,
                           const QString &toNodeId,
                           bool needAck);

QJsonObject headerToJson(const MessageHeader &header);
bool headerFromJson(const QJsonObject &json, MessageHeader *header, QString *errorMessage);

QJsonObject envelopeToJson(const MessageEnvelope &envelope);
bool envelopeFromJson(const QJsonObject &json, MessageEnvelope *envelope, QString *errorMessage);

QJsonObject makeResultBody(int result, const QString &message);
QJsonObject makeChunkAckBody(int result,
                             const QString &message,
                             const QString &transferId,
                             int chunkIndex,
                             quint64 chunkOffset,
                             int receivedSize,
                             bool isLastChunk,
                             bool checksumOk);

} // namespace Protocol
} // namespace FileAuto
