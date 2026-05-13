#pragma once

#include "FaProtocolTypes.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace FileAuto {
namespace Protocol {

class FaBinaryFrameCodec
{
public:
    enum FrameType
    {
        FileChunk = 1,
        FileChunkAck = 2,
        FileStreamEnd = 3,
        FileStreamError = 4,
        ServerCacheUploadChunk = 5,
        ServerCacheDownloadChunk = 6
    };

    static const quint32 Magic;
    static const int FixedHeaderSize;

    static QByteArray encode(FrameType frameType,
                             const MessageEnvelope &envelope,
                             const QByteArray &payload);
    static bool startsWithMagic(const QByteArray &buffer);
    static bool tryDecode(QByteArray *buffer,
                          FrameType *frameType,
                          MessageEnvelope *envelope,
                          QByteArray *payload,
                          QString *errorMessage);
    static QByteArray encodeChunkAckPayloadV2(const QJsonObject &body);
    static bool decodeChunkAckPayloadV2(const QByteArray &payload,
                                        QJsonObject *body,
                                        QString *errorMessage);
};

} // namespace Protocol
} // namespace FileAuto
