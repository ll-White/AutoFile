#pragma once

#include "FaProtocolTypes.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace FileAuto {
namespace Protocol {

// 二进制帧编解码器：负责文件分块、ACK 控制帧和 SERVER_CACHE 数据帧的封包与拆包。
class FaBinaryFrameCodec
{
public:
    // 二进制帧类型，区分文件正文、ACK、流结束和服务端缓存分块。
    enum FrameType
    {
        // 普通 RELAY 文件分块。
        FileChunk = 1,
        // 数据面 ACK 控制帧。
        FileChunkAck = 2,
        // 文件流正常结束标记。
        FileStreamEnd = 3,
        // 文件流错误标记。
        FileStreamError = 4,
        // SERVER_CACHE 上传分块。
        ServerCacheUploadChunk = 5,
        // SERVER_CACHE 下载分块。
        ServerCacheDownloadChunk = 6
    };

    // 帧魔数，用于区分二进制帧和 JSON 行消息。
    static const quint32 Magic;

    // 固定帧头长度，包含魔数、版本、类型和长度字段。
    static const int FixedHeaderSize;

    // 将协议 envelope 与二进制 payload 编码为完整帧。
    static QByteArray encode(FrameType frameType,
                             const MessageEnvelope &envelope,
                             const QByteArray &payload);

    // 判断缓冲区起始位置是否为 FileAuto 二进制帧。
    static bool startsWithMagic(const QByteArray &buffer);

    // 尝试从缓冲区解析一帧，成功后会移除已消费的数据。
    static bool tryDecode(QByteArray *buffer,
                          FrameType *frameType,
                          MessageEnvelope *envelope,
                          QByteArray *payload,
                          QString *errorMessage);

    // 将 ACK v2 body 编码为结构化二进制 payload。
    static QByteArray encodeChunkAckPayloadV2(const QJsonObject &body);

    // 从 ACK v2 二进制 payload 解码出统一 ACK body。
    static bool decodeChunkAckPayloadV2(const QByteArray &payload,
                                        QJsonObject *body,
                                        QString *errorMessage);
};

} // 命名空间 Protocol
} // 命名空间 FileAuto
