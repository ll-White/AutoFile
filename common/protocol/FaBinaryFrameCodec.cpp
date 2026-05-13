#include "FaBinaryFrameCodec.h"

#include "FaJsonUtil.h"

#include <QtCore/QJsonObject>
#include <QtCore/QDataStream>
#include <QtCore/QIODevice>
#include <QtCore/QVariant>
#include <QtCore/QtEndian>

namespace FileAuto {
namespace Protocol {

const quint32 FaBinaryFrameCodec::Magic = 0x46544631; // FTF1
const int FaBinaryFrameCodec::FixedHeaderSize = 20;

QByteArray FaBinaryFrameCodec::encode(FrameType frameType,
                                      const MessageEnvelope &envelope,
                                      const QByteArray &payload)
{
    const QByteArray headerJson = FaJsonUtil::serializeEnvelope(envelope);

    QByteArray frame;
    frame.resize(FixedHeaderSize);
    qToBigEndian<quint32>(Magic, reinterpret_cast<uchar *>(frame.data()));
    qToBigEndian<quint16>(static_cast<quint16>(1), reinterpret_cast<uchar *>(frame.data() + 4));
    qToBigEndian<quint16>(static_cast<quint16>(frameType), reinterpret_cast<uchar *>(frame.data() + 6));
    qToBigEndian<quint32>(static_cast<quint32>(headerJson.size()), reinterpret_cast<uchar *>(frame.data() + 8));
    qToBigEndian<quint64>(static_cast<quint64>(payload.size()), reinterpret_cast<uchar *>(frame.data() + 12));
    frame.append(headerJson);
    frame.append(payload);
    return frame;
}

bool FaBinaryFrameCodec::startsWithMagic(const QByteArray &buffer)
{
    if (buffer.size() < 4) {
        return false;
    }
    const quint32 value = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(buffer.constData()));
    return value == Magic;
}

bool FaBinaryFrameCodec::tryDecode(QByteArray *buffer,
                                   FrameType *frameType,
                                   MessageEnvelope *envelope,
                                   QByteArray *payload,
                                   QString *errorMessage)
{
    if (!buffer) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("binary frame buffer is null");
        }
        return false;
    }

    if (buffer->size() < FixedHeaderSize) {
        return false;
    }
    if (!startsWithMagic(*buffer)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("binary frame magic mismatch");
        }
        return false;
    }

    const char *data = buffer->constData();
    const quint16 version = qFromBigEndian<quint16>(reinterpret_cast<const uchar *>(data + 4));
    const quint16 type = qFromBigEndian<quint16>(reinterpret_cast<const uchar *>(data + 6));
    const quint32 headerLength = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(data + 8));
    const quint64 payloadLength = qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(data + 12));
    const quint64 totalLength = static_cast<quint64>(FixedHeaderSize) + headerLength + payloadLength;

    if (version != 1) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("unsupported binary frame version: %1").arg(version);
        }
        return false;
    }
    if (headerLength == 0 || headerLength > 1024 * 1024) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("invalid binary frame header length: %1").arg(headerLength);
        }
        return false;
    }
    if (payloadLength > static_cast<quint64>(1024) * 1024 * 1024) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("invalid binary frame payload length: %1").arg(payloadLength);
        }
        return false;
    }
    if (static_cast<quint64>(buffer->size()) < totalLength) {
        return false;
    }

    const QByteArray headerJson = buffer->mid(FixedHeaderSize, static_cast<int>(headerLength));
    MessageEnvelope parsedEnvelope;
    if (!FaJsonUtil::parseEnvelope(headerJson, &parsedEnvelope, errorMessage)) {
        return false;
    }

    QByteArray parsedPayload = buffer->mid(FixedHeaderSize + static_cast<int>(headerLength),
                                          static_cast<int>(payloadLength));
    buffer->remove(0, static_cast<int>(totalLength));

    if (frameType) {
        *frameType = static_cast<FrameType>(type);
    }
    if (envelope) {
        *envelope = parsedEnvelope;
    }
    if (payload) {
        *payload = parsedPayload;
    }
    return true;
}

QByteArray FaBinaryFrameCodec::encodeChunkAckPayloadV2(const QJsonObject &body)
{
    QByteArray payload;
    QDataStream stream(&payload, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::BigEndian);
    stream.setVersion(QDataStream::Qt_5_12);

    const quint16 payloadVersion = 2;
    stream << payloadVersion;
    stream << static_cast<qint32>(body.value(QStringLiteral("result")).toInt());
    stream << body.value(QStringLiteral("message")).toString();
    stream << body.value(QStringLiteral("transfer_id")).toString();
    stream << static_cast<qint32>(body.value(QStringLiteral("chunk_index")).toInt());
    stream << static_cast<quint64>(body.value(QStringLiteral("chunk_offset")).toVariant().toULongLong());
    stream << static_cast<qint32>(body.value(QStringLiteral("received_size")).toInt());
    stream << static_cast<quint8>(body.value(QStringLiteral("is_last_chunk")).toBool(false) ? 1 : 0);
    stream << static_cast<quint8>(body.value(QStringLiteral("chunk_checksum_ok")).toBool(true) ? 1 : 0);
    stream << body.value(QStringLiteral("cache_token")).toString();
    return payload;
}

bool FaBinaryFrameCodec::decodeChunkAckPayloadV2(const QByteArray &payload,
                                                 QJsonObject *body,
                                                 QString *errorMessage)
{
    if (!body) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("chunk ACK body output is null");
        }
        return false;
    }
    if (payload.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("chunk ACK v2 payload is empty");
        }
        return false;
    }

    QDataStream stream(payload);
    stream.setByteOrder(QDataStream::BigEndian);
    stream.setVersion(QDataStream::Qt_5_12);

    quint16 payloadVersion = 0;
    qint32 result = 0;
    QString message;
    QString transferId;
    qint32 chunkIndex = 0;
    quint64 chunkOffset = 0;
    qint32 receivedSize = 0;
    quint8 isLastChunk = 0;
    quint8 checksumOk = 0;
    QString cacheToken;

    stream >> payloadVersion;
    if (payloadVersion != 2) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("unsupported chunk ACK payload version: %1").arg(payloadVersion);
        }
        return false;
    }

    stream >> result
           >> message
           >> transferId
           >> chunkIndex
           >> chunkOffset
           >> receivedSize
           >> isLastChunk
           >> checksumOk
           >> cacheToken;
    if (stream.status() != QDataStream::Ok) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("invalid chunk ACK v2 payload");
        }
        return false;
    }

    QJsonObject decoded;
    decoded.insert(QStringLiteral("result"), result);
    decoded.insert(QStringLiteral("message"), message);
    decoded.insert(QStringLiteral("transfer_id"), transferId);
    decoded.insert(QStringLiteral("chunk_index"), chunkIndex);
    decoded.insert(QStringLiteral("chunk_offset"), QString::number(chunkOffset));
    decoded.insert(QStringLiteral("received_size"), receivedSize);
    decoded.insert(QStringLiteral("is_last_chunk"), isLastChunk != 0);
    decoded.insert(QStringLiteral("chunk_checksum_ok"), checksumOk != 0);
    if (!cacheToken.isEmpty()) {
        decoded.insert(QStringLiteral("cache_token"), cacheToken);
    }
    *body = decoded;
    return true;
}

} // namespace Protocol
} // namespace FileAuto
