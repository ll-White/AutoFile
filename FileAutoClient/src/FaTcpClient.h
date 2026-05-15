#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtNetwork/QTcpSocket>

#include "protocol/FaBinaryFrameCodec.h"
#include "protocol/FaProtocolTypes.h"

class QFileInfo;

namespace FileAuto {
namespace Client {

// FaTcpClient：客户端 TCP 协议入口，负责连接云端、注册心跳、目录浏览、仓库操作和文件传输。
class FaTcpClient : public QObject
{
    Q_OBJECT

public:
    // 创建客户端对象并初始化定时器与 socket 信号。
    explicit FaTcpClient(QObject *parent = nullptr);

    // 启动客户端连接，并配置节点、演示流程、鉴权和能力上报参数。
    void start(const QString &host,
               quint16 port,
               bool reportDemoChildren = false,
               const QString &nodeIdOverride = QString(),
               const QString &transferTargetNodeId = QString(),
               bool enableDemoTransfer = true,
               bool enableServerCacheDemo = false,
               bool enableResumeDemo = false,
               bool enableSparseResumeDemo = false,
               bool enableReconnectResumeDemo = false,
               bool enableRetryDemo = false,
               bool enableRetryFailDemo = false,
               bool enableServerCacheRetryDemo = false,
               bool enableServerCacheUploadRetryDemo = false,
               bool enableRepoDemoFlow = true,
               const QString &authToken = QString(),
               const QString &capabilities = QString());
    // 发送一行 JSON 协议消息。
    void sendJsonLine(const QByteArray &jsonLine);
    // 发送一个二进制协议帧。
    void sendBinaryFrame(FileAuto::Protocol::FaBinaryFrameCodec::FrameType frameType,
                         const FileAuto::Protocol::MessageEnvelope &envelope,
                         const QByteArray &payload);

public slots:
    // 请求在线节点列表。
    void requestOnlineNodes();
    // 请求完整节点树。
    void requestNodeTree();
    // 请求目标节点可浏览根目录。
    void requestBrowseRoots(const QString &targetNodeId = QString());
    // 请求目标节点目录列表。
    void requestBrowseList(const QString &targetNodeId, const QString &path);
    // 注册本地目录为仓库。
    void registerRepository(const QString &repoName,
                            const QString &sharePath,
                            const QString &scopeType = QString(),
                            const QString &scopeValue = QString());
    // 请求仓库列表。
    void requestRepoList(const QString &keyword = QString());
    // 请求浏览指定仓库路径。
    void requestRepoBrowse(quint64 repoId, const QString &path = QStringLiteral("/"));
    // 请求禁用指定仓库。
    void disableRepository(quint64 repoId);
    // 创建演示传输任务。
    void createDemoTransfer(const QString &targetNodeId, bool serverCacheMode);
    // 创建指定源路径和目标路径的传输任务。
    void createTransfer(const QString &targetNodeId,
                        const QString &sourcePath,
                        const QString &targetPath,
                        const QString &transferMode,
                        int chunkSize);
    // 创建仓库文件下载任务。
    void createRepoDownload(quint64 repoId,
                            const QString &repoPath,
                            const QString &targetPath,
                            const QString &transferMode,
                            int chunkSize);
    // 手动断开连接（停止重连定时器）。
    void slotDisconnect();
    // 请求取消传输任务。
    void requestCancelTransfer(const QString &transferId);

signals:
    // 连接状态或业务状态变化。
    void sigStatusChanged(const QString &status);
    // 客户端日志消息。
    void sigLogMessage(const QString &message);
    // 节点注册成功。
    void sigRegistered(const QString &nodeId, const QString &sessionId);
    // 在线节点列表更新。
    void sigNodeListUpdated(const QJsonArray &nodes);
    // 节点树更新。
    void sigNodeTreeUpdated(const QJsonArray &nodes);
    // 目录浏览结果更新。
    void sigBrowseResultUpdated(const QString &cmd, const QJsonArray &entries);
    // 仓库列表更新。
    void sigRepoListUpdated(const QJsonArray &repos);
    // 仓库浏览结果更新。
    void sigRepoBrowseUpdated(const QJsonArray &entries);
    // 传输任务状态更新。
    void sigTransferUpdated(const QJsonObject &transfer);
    // 重连状态变化（是否正在重连、倒计时秒数）。
    void sigReconnectState(bool isReconnecting, int countdownSec);

private slots:
    // 发起或重试连接服务端。
    void slotConnectToServer();
    // 处理 TCP 连接成功。
    void slotConnected();
    // 处理 TCP 断开并安排重连。
    void slotDisconnected();
    // 处理 socket 错误。
    void slotError(QAbstractSocket::SocketError socketError);
    // 读取 socket 缓冲区并解析协议消息。
    void slotReadyRead();
    // 发送节点心跳。
    void slotSendHeartbeat();
    // 发送在线节点列表请求。
    void slotSendOnlineNodeListRequest();
    // 发送节点树请求。
    void slotSendNodeTreeRequest();
    // 发送可浏览根目录请求。
    void slotSendBrowseRootsRequest(const QString &targetNodeId = QString());
    // 发送目录列表请求。
    void slotSendBrowseListRequest(const QString &targetNodeId, const QString &path);
    // 发送仓库注册请求。
    void slotSendRepoRegisterRequest(const QString &repoName = QString(),
                                 const QString &sharePath = QString(),
                                 const QString &scopeType = QString(),
                                 const QString &scopeValue = QString());
    // 发送仓库列表请求。
    void slotSendRepoListRequest(const QString &keyword = QString());
    // 发送仓库浏览请求。
    void slotSendRepoBrowseRequest(quint64 repoId, const QString &path = QStringLiteral("/"));
    // 发送仓库禁用请求。
    void slotSendRepoDisableRequest(quint64 repoId);
    // 发送默认演示传输创建请求。
    void slotSendTransferCreateRequest(bool allowDuplicate = false);
    // 发送指定参数的传输创建请求。
    void slotSendTransferCreateRequest(const QString &targetNodeId,
                                   const QString &sourcePath,
                                   const QString &targetPath,
                                   const QString &transferMode,
                                   int chunkSize,
                                   bool allowDuplicate);
    // 重连倒计时滴答。
    void slotReconnectCountdown();

private:
    // TransferRuntime：客户端本地传输运行态，用于续传、ACK 统计和分块发送。
    struct TransferRuntime
    {
        // 传输任务业务 ID。
        QString transferId;
        // 目标节点 ID。
        QString targetNodeId;
        // 源文件路径。
        QString sourcePath;
        // 目标文件路径。
        QString targetPath;
        // 文件总大小。
        quint64 fileSize = 0;
        // 分块大小。
        int chunkSize = 1024;
        // 总分块数。
        int totalChunks = 0;
        // 已确认分块数。
        int ackedChunks = 0;
        // SERVER_CACHE 已上传分块数。
        int uploadedChunks = 0;
        // 是否已经发送断点续传查询。
        bool resumeQuerySent = false;
        // 传输模式。
        QString transferMode;
        // SERVER_CACHE 缓存令牌。
        QString serverCacheToken;
    };

    // 发送节点注册请求。
    void sendRegister();
    // 按协议命令分发响应、事件和请求。
    void handleEnvelope(const Protocol::MessageEnvelope &envelope);
    // 获取本机局域网 IP。
    QString localLanIp() const;
    // 构造节点注册上报的 JSON。
    QJsonObject buildNodeJson() const;
    // 构造演示子节点列表。
    QJsonArray buildDemoChildren() const;
    // 判断命令是否为目录浏览请求。
    bool isBrowseRequest(const QString &cmd) const;
    // 判断命令是否为目录浏览响应。
    bool isBrowseResponse(const QString &cmd) const;
    // 添加允许被浏览或写入的本地根目录。
    void addAllowedBrowseRoot(const QString &path);
    // 归一化已存在的本地路径。
    QString normalizedExistingPath(const QString &path) const;
    // 判断路径是否位于允许根目录内。
    bool isPathAllowed(const QString &path) const;
    // 判断目标落盘路径是否位于允许根目录内。
    bool isTargetPathAllowed(const QString &targetPath) const;
    // 将传输分块写入临时文件，最后一块完成后收敛为目标文件。
    bool writeTransferChunkToTempFile(const QString &targetPath,
                                      quint64 offset,
                                      const QByteArray &payload,
                                      bool isLastChunk);
    // 处理来自服务端转发的目录浏览请求。
    void handleBrowseRequest(const Protocol::MessageEnvelope &request);
    // 处理服务端转发的传输接受请求。
    void handleTransferAcceptRequest(const Protocol::MessageEnvelope &request);
    // 处理 JSON 路径承载的文件分块。
    void handleFileChunk(const Protocol::MessageEnvelope &chunk);
    // 处理二进制帧承载的文件分块。
    void handleBinaryFileChunk(const Protocol::MessageEnvelope &chunk, const QByteArray &payload);
    // 处理文件分块 ACK。
    void handleFileChunkAck(const Protocol::MessageEnvelope &ack);
    // 解码 ACK v2 二进制 payload 并回填 ACK body。
    bool decodeBinaryAckPayload(Protocol::MessageEnvelope *ack,
                                const QByteArray &payload,
                                const QString &context);
    // 按当前 ACK 协商结果发送 ACK envelope。
    void sendChunkAckEnvelope(const Protocol::MessageEnvelope &ack);
    // 发送文件分块 ACK。
    void sendFileChunkAck(const Protocol::MessageEnvelope &chunk,
                          int chunkIndex,
                          quint64 offset,
                          int receivedSize,
                          bool isLastChunk,
                          bool checksumOk,
                          const QString &message = QString());
    // 处理分块重试通知。
    void handleFileChunkRetryNotify(const Protocol::MessageEnvelope &notify);
    // 处理断点续传查询响应。
    void handleResumeQueryResponse(const Protocol::MessageEnvelope &response);
    // 处理 SERVER_CACHE 上传 ACK。
    void handleServerCacheUploadAck(const Protocol::MessageEnvelope &ack);
    // 处理 JSON 路径承载的 SERVER_CACHE 下载分块。
    void handleServerCacheDownloadChunk(const Protocol::MessageEnvelope &chunk);
    // 处理二进制帧承载的 SERVER_CACHE 下载分块。
    void handleBinaryServerCacheDownloadChunk(const Protocol::MessageEnvelope &chunk, const QByteArray &payload);
    // 发送 SERVER_CACHE 下载分块 ACK。
    void sendServerCacheDownloadAck(const Protocol::MessageEnvelope &chunk,
                                    int chunkIndex,
                                    quint64 offset,
                                    int receivedSize,
                                    bool isLastChunk,
                                    bool checksumOk,
                                    const QString &message = QString());
    // 创建演示源文件。
    bool createDemoSourceFile(const QString &path, quint64 size);
    // 从头发送指定传输的所有分块。
    void sendFileChunks(const QString &transferId);
    // 从指定分块开始发送文件分块。
    void sendFileChunksFrom(const QString &transferId, int startChunk, int maxChunks = -1);
    // 发送指定序号集合的文件分块。
    void sendFileChunkIndexes(const QString &transferId, const QList<int> &chunkIndexes);
    // 发送断点续传查询。
    void sendResumeQuery(const QString &transferId);
    // 从头上传 SERVER_CACHE 分块。
    void sendServerCacheUploadChunks(const QString &transferId);
    // 从指定分块开始上传 SERVER_CACHE 分块。
    void sendServerCacheUploadChunksFrom(const QString &transferId, int startChunk, int maxChunks = -1);
    // 请求下载 SERVER_CACHE 文件。
    void sendServerCacheDownloadRequest(const QString &transferId);
    // 构造目录浏览响应。
    Protocol::MessageEnvelope makeBrowseResponse(const Protocol::MessageEnvelope &request,
                                                 const QString &responseCmd,
                                                 const QJsonObject &body) const;
    // 将本地文件信息转换为目录项 JSON。
    QJsonObject fileInfoToEntry(const QFileInfo &fileInfo) const;
    // 生成根目录浏览响应 body。
    QJsonObject handleBrowseRootsBody(const Protocol::MessageEnvelope &request) const;
    // 生成目录列表响应 body。
    QJsonObject handleBrowseListBody(const Protocol::MessageEnvelope &request) const;
    // 生成文件属性响应 body。
    QJsonObject handleBrowseStatBody(const Protocol::MessageEnvelope &request) const;

    // 服务端主机地址。
    QString m_strHost;
    // 服务端 TCP 端口。
    quint16 m_nPort = 0;
    // 客户端 TCP socket。
    QTcpSocket m_tcpSocket;
    // 断线重连定时器。
    QTimer m_timerReconnect;
    // 重连倒计时定时器（每秒发射重连状态）。
    QTimer m_timerReconnectCountdown;
    // 心跳定时器。
    QTimer m_timerHeartbeat;
    // 尚未解析完成的网络接收缓冲。
    QByteArray m_byteBuffer;
    // 当前节点 ID。
    QString m_strNodeId;
    // 当前会话 ID。
    QString m_strSessionId;
    // 注册鉴权票据。
    QString m_strAuthToken;
    // 节点注册上报的能力列表。
    QStringList m_listCapabilities;
    // 心跳周期，单位秒。
    int m_nHeartbeatIntervalSec = 3;
    // 是否上报演示子节点。
    bool m_bReportDemoChildren = false;
    // 演示传输目标节点 ID。
    QString m_strTransferTargetNodeId;
    // 是否启用普通演示传输流程。
    bool m_bEnableDemoTransfer = true;
    // 是否启用 SERVER_CACHE 演示流程。
    bool m_bEnableServerCacheDemo = false;
    // 是否启用断点续传演示。
    bool m_bEnableResumeDemo = false;
    // 是否启用稀疏分块续传演示。
    bool m_bEnableSparseResumeDemo = false;
    // 是否启用断线重连续传演示。
    bool m_bEnableReconnectResumeDemo = false;
    // 是否启用 ACK 丢失后重试演示。
    bool m_bEnableRetryDemo = false;
    // 是否启用 ACK 持续丢失失败演示。
    bool m_bEnableRetryFailDemo = false;
    // 是否启用 SERVER_CACHE 下载重试演示。
    bool m_bEnableServerCacheRetryDemo = false;
    // 是否启用 SERVER_CACHE 上传重试演示。
    bool m_bEnableServerCacheUploadRetryDemo = false;
    // 是否启用校验和失败注入，仅自动化验证使用。
    bool m_bEnableChecksumFailureInjection = false;
    // 当前会话是否使用二进制 ACK。
    bool m_bEnableBinaryAck = true;
    // 当前会话协商出的 ACK 协议版本。
    int m_nAckProtocolVersion = Protocol::AckProtocol::CurrentVersion;
    // 注册时是否上报二进制 ACK 支持。
    bool m_bReportBinaryAckSupport = true;
    // 是否强制使用旧 JSON ACK，仅自动化验证使用。
    bool m_bUseLegacyJsonAckForTest = false;
    // 是否启用仓库演示流程。
    bool m_bEnableRepoDemoFlow = true;
    // 最近一次注册或查询到的仓库 ID。
    quint64 m_nLastRepoId = 0;
    // 是否已经发送过自动传输创建请求。
    bool m_bTransferCreateSent = false;
    // 当前客户端允许浏览和写入的本地根目录。
    QStringList m_listAllowedBrowseRoots;
    // 传输 ID 到本地传输运行态的映射。
    QHash<QString, TransferRuntime> m_mapTransfers;
    // 重试演示中已主动丢弃 ACK 的分块标记。
    QSet<QString> m_setRetryDemoDroppedAcks;
    // 断线重连续传演示中等待恢复的传输 ID 集合。
    QSet<QString> m_setReconnectResumePendingTransfers;
    // 重连倒计时剩余秒数。
    int m_nReconnectCountdown = 3;
};

} // 命名空间 Client
} // 命名空间 FileAuto
