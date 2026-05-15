#pragma once

#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <QtCore/QStringList>

namespace FileAuto {
namespace Protocol {

// 协议消息类型常量。
namespace MessageType {
// 命令请求消息。
const char Cmd[] = "CMD";
// 命令响应消息。
const char Rsp[] = "RSP";
// 事件通知消息。
const char Event[] = "EVENT";
// 二进制相关消息标记。
const char Bin[] = "BIN";
} // 命名空间 MessageType

// 协议命令常量，集中定义控制面和数据面命令名称。
namespace Command {
// 节点注册请求。
const char NodeRegisterReq[] = "NODE_REGISTER_REQ";
// 节点注册响应。
const char NodeRegisterRsp[] = "NODE_REGISTER_RSP";
// 节点心跳请求。
const char NodeHeartbeatReq[] = "NODE_HEARTBEAT_REQ";
// 节点心跳响应。
const char NodeHeartbeatRsp[] = "NODE_HEARTBEAT_RSP";
// 全量节点列表请求。
const char NodeListReq[] = "NODE_LIST_REQ";
// 全量节点列表响应。
const char NodeListRsp[] = "NODE_LIST_RSP";
// 在线节点列表请求。
const char OnlineNodeListReq[] = "ONLINE_NODE_LIST_REQ";
// 在线节点列表响应。
const char OnlineNodeListRsp[] = "ONLINE_NODE_LIST_RSP";
// 节点树请求。
const char NodeTreeReq[] = "NODE_TREE_REQ";
// 节点树响应。
const char NodeTreeRsp[] = "NODE_TREE_RSP";
// 根目录浏览请求。
const char BrowseRootsReq[] = "BROWSE_ROOTS_REQ";
// 根目录浏览响应。
const char BrowseRootsRsp[] = "BROWSE_ROOTS_RSP";
// 目录列表浏览请求。
const char BrowseListReq[] = "BROWSE_LIST_REQ";
// 目录列表浏览响应。
const char BrowseListRsp[] = "BROWSE_LIST_RSP";
// 文件属性查询请求。
const char BrowseStatReq[] = "BROWSE_STAT_REQ";
// 文件属性查询响应。
const char BrowseStatRsp[] = "BROWSE_STAT_RSP";
// 仓库注册请求。
const char RepoRegisterReq[] = "REPO_REGISTER_REQ";
// 仓库注册响应。
const char RepoRegisterRsp[] = "REPO_REGISTER_RSP";
// 仓库禁用请求。
const char RepoDisableReq[] = "REPO_DISABLE_REQ";
// 仓库禁用响应。
const char RepoDisableRsp[] = "REPO_DISABLE_RSP";
// 仓库列表请求。
const char RepoListReq[] = "REPO_LIST_REQ";
// 仓库列表响应。
const char RepoListRsp[] = "REPO_LIST_RSP";
// 仓库目录浏览请求。
const char RepoBrowseReq[] = "REPO_BROWSE_REQ";
// 仓库目录浏览响应。
const char RepoBrowseRsp[] = "REPO_BROWSE_RSP";
// 传输任务创建请求。
const char TransferCreateReq[] = "TRANSFER_CREATE_REQ";
// 传输任务创建响应。
const char TransferCreateRsp[] = "TRANSFER_CREATE_RSP";
// 传输任务接受请求。
const char TransferAcceptReq[] = "TRANSFER_ACCEPT_REQ";
// 传输任务接受响应。
const char TransferAcceptRsp[] = "TRANSFER_ACCEPT_RSP";
// 传输任务状态通知。
const char TransferStatusNotify[] = "TRANSFER_STATUS_NOTIFY";
// 断点续传查询请求。
const char FileTransferResumeQueryReq[] = "FILE_TRANSFER_RESUME_QUERY_REQ";
// 断点续传查询响应。
const char FileTransferResumeQueryRsp[] = "FILE_TRANSFER_RESUME_QUERY_RSP";
// 普通文件分块。
const char FileChunk[] = "FILE_CHUNK";
// 普通文件分块 ACK。
const char FileChunkAck[] = "FILE_CHUNK_ACK";
// 普通文件分块重试通知。
const char FileChunkRetryNotify[] = "FILE_CHUNK_RETRY_NOTIFY";
// 文件流结束标记。
const char FileStreamEnd[] = "FILE_STREAM_END";
// SERVER_CACHE 上传分块。
const char ServerCacheUploadChunk[] = "SERVER_CACHE_UPLOAD_CHUNK";
// SERVER_CACHE 上传 ACK。
const char ServerCacheUploadAck[] = "SERVER_CACHE_UPLOAD_ACK";
// SERVER_CACHE 下载请求。
const char ServerCacheDownloadReq[] = "SERVER_CACHE_DOWNLOAD_REQ";
// SERVER_CACHE 下载分块。
const char ServerCacheDownloadChunk[] = "SERVER_CACHE_DOWNLOAD_CHUNK";
// SERVER_CACHE 下载 ACK。
const char ServerCacheDownloadAck[] = "SERVER_CACHE_DOWNLOAD_ACK";
// 传输任务取消请求。
const char TransferCancelReq[] = "TRANSFER_CANCEL_REQ";
// 传输任务取消响应。
const char TransferCancelRsp[] = "TRANSFER_CANCEL_RSP";
// 未知命令占位。
const char Unknown[] = "UNKNOWN";
} // 命名空间 Command

// 统一错误码常量。
namespace ErrorCode {
// 成功。
const int Success = 0;
// 访问票据无效。
const int InvalidToken = 1001;
// 会话无效。
const int InvalidSession = 1002;
// 节点未注册。
const int NodeNotRegistered = 1003;
// 节点被禁用。
const int DisabledNode = 1004;
// 请求参数无效。
const int InvalidParam = 1501;
// 消息格式错误。
const int BadMessage = 1502;
// 内部错误。
const int InternalError = 1503;
// 仓库不存在。
const int RepoNotFound = 1401;
// 仓库不可用。
const int RepoUnavailable = 1402;
// 仓库访问被拒绝。
const int RepoPermissionDenied = 1403;
// 通用访问拒绝。
const int AccessDenied = 1404;
// 传输任务不存在。
const int TransferNotFound = 1301;
// 传输任务状态不允许当前操作。
const int TransferStateInvalid = 1302;
// 分块校验或内容不匹配。
const int ChunkMismatch = 1305;
// 传输超时。
const int TransferTimeout = 1306;
// 传输被用户取消。
const int TransferCancelled = 1307;
} // 命名空间 ErrorCode

// 节点上报的协议能力名称。
namespace ProtocolFeature {
// 支持二进制分块 ACK。
const char BinaryChunkAck[] = "binary_chunk_ack";
// 支持旧 JSON 分块 ACK。
const char LegacyJsonChunkAck[] = "legacy_json_chunk_ack";
} // 命名空间 ProtocolFeature

// ACK 传输方式名称。
namespace AckTransport {
// 使用二进制帧承载 ACK。
const char BinaryFrame[] = "binary_frame";
// 使用旧 JSON 行承载 ACK。
const char LegacyJson[] = "legacy_json";
} // 命名空间 AckTransport

// ACK 协议版本与兼容策略常量。
namespace AckProtocol {
// 当前默认 ACK 协议版本。
const int CurrentVersion = 1;
// 旧 JSON ACK 自该版本开始标记为废弃。
const int LegacyJsonDeprecatedSinceVersion = 1;
// 旧 JSON ACK 自该版本开始不再接受新发送路径。
const int LegacyJsonRemoveInVersion = 2;
// ACK v1 的二进制载荷格式：body 仍放在 HeaderJson envelope 中。
const char HeaderJsonEnvelope[] = "header_json_envelope";
// ACK v2 的二进制载荷格式：body 使用结构化 payload。
const char StructuredPayloadV2[] = "structured_payload_v2";

// 判断指定 ACK 协议版本是否仍允许旧 JSON ACK。
inline bool acceptsLegacyJsonAck(int ackProtocolVersion)
{
    return ackProtocolVersion < LegacyJsonRemoveInVersion;
}

// 返回指定 ACK 协议版本对应的二进制 ACK payload 格式名称。
inline const char *binaryPayloadFormat(int ackProtocolVersion)
{
    return ackProtocolVersion >= LegacyJsonRemoveInVersion ? StructuredPayloadV2 : HeaderJsonEnvelope;
}
} // 命名空间 AckProtocol

// 统一消息头：承载路由、会话、命令和追踪字段。
struct MessageHeader
{
    // 协议版本号。
    int version = 1;
    // 消息类型，例如 CMD/RSP/EVENT。
    QString msgType;
    // 协议命令名称。
    QString cmd;
    // 请求追踪 ID。
    QString requestId;
    // 当前连接会话 ID。
    QString sessionId;
    // 发送节点 ID。
    QString fromNodeId;
    // 接收节点 ID。
    QString toNodeId;
    // 可视化路由路径。
    QStringList routePath;
    // 发送时间戳。
    qint64 timestamp = 0;
    // 是否需要业务 ACK。
    bool needAck = false;
};

// 统一消息信封：由消息头和 JSON body 组成。
struct MessageEnvelope
{
    // 消息头。
    MessageHeader header;
    // 消息体。
    QJsonObject body;
};

// 创建带基础字段的消息头。
MessageHeader createHeader(const QString &msgType,
                           const QString &cmd,
                           const QString &fromNodeId,
                           const QString &toNodeId,
                           bool needAck);

// 将消息头转换为 JSON 对象。
QJsonObject headerToJson(const MessageHeader &header);

// 从 JSON 对象解析消息头。
bool headerFromJson(const QJsonObject &json, MessageHeader *header, QString *errorMessage);

// 将消息信封转换为 JSON 对象。
QJsonObject envelopeToJson(const MessageEnvelope &envelope);

// 从 JSON 对象解析消息信封。
bool envelopeFromJson(const QJsonObject &json, MessageEnvelope *envelope, QString *errorMessage);

// 构造只包含 result/message 的通用响应 body。
QJsonObject makeResultBody(int result, const QString &message);

// 构造统一分块 ACK body。
QJsonObject makeChunkAckBody(int result,
                             const QString &message,
                             const QString &transferId,
                             int chunkIndex,
                             quint64 chunkOffset,
                             int receivedSize,
                             bool isLastChunk,
                             bool checksumOk);

} // 命名空间 Protocol
} // 命名空间 FileAuto
