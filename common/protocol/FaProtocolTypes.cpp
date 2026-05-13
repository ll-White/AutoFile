#include "FaProtocolTypes.h"

#include "FaRequestId.h"

#include <QtCore/QDateTime>
#include <QtCore/QJsonArray>

namespace FileAuto {
namespace Protocol {

namespace {

QString requiredString(const QJsonObject &json, const QString &key, QString *errorMessage)
{
    const QJsonValue value = json.value(key);
    if (!value.isString()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("missing or invalid string field: %1").arg(key);
        }
        return QString();
    }
    return value.toString();
}

QStringList arrayToStringList(const QJsonValue &value)
{
    QStringList list;
    if (!value.isArray()) {
        return list;
    }

    const QJsonArray array = value.toArray();
    for (int i = 0; i < array.size(); ++i) {
        if (array.at(i).isString()) {
            list.append(array.at(i).toString());
        }
    }
    return list;
}

QJsonArray stringListToArray(const QStringList &list)
{
    QJsonArray array;
    for (const QString &item : list) {
        array.append(item);
    }
    return array;
}

} // namespace

MessageHeader createHeader(const QString &msgType,
                           const QString &cmd,
                           const QString &fromNodeId,
                           const QString &toNodeId,
                           bool needAck)
{
    MessageHeader header;
    header.version = 1;
    header.msgType = msgType;
    header.cmd = cmd;
    header.requestId = FaRequestId::create();
    header.fromNodeId = fromNodeId;
    header.toNodeId = toNodeId;
    header.timestamp = QDateTime::currentSecsSinceEpoch();
    header.needAck = needAck;
    return header;
}

QJsonObject headerToJson(const MessageHeader &header)
{
    QJsonObject json;
    json.insert(QStringLiteral("version"), header.version);
    json.insert(QStringLiteral("msg_type"), header.msgType);
    json.insert(QStringLiteral("cmd"), header.cmd);
    json.insert(QStringLiteral("request_id"), header.requestId);
    json.insert(QStringLiteral("session_id"), header.sessionId);
    json.insert(QStringLiteral("from_node_id"), header.fromNodeId);
    json.insert(QStringLiteral("to_node_id"), header.toNodeId);
    json.insert(QStringLiteral("route_path"), stringListToArray(header.routePath));
    json.insert(QStringLiteral("timestamp"), QString::number(header.timestamp));
    json.insert(QStringLiteral("need_ack"), header.needAck);
    return json;
}

bool headerFromJson(const QJsonObject &json, MessageHeader *header, QString *errorMessage)
{
    if (!header) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("header output is null");
        }
        return false;
    }

    MessageHeader result;
    result.version = json.value(QStringLiteral("version")).toInt(0);
    if (result.version <= 0) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("missing or invalid field: version");
        }
        return false;
    }

    result.msgType = requiredString(json, QStringLiteral("msg_type"), errorMessage);
    if (result.msgType.isEmpty()) {
        return false;
    }

    result.cmd = requiredString(json, QStringLiteral("cmd"), errorMessage);
    if (result.cmd.isEmpty()) {
        return false;
    }

    result.requestId = requiredString(json, QStringLiteral("request_id"), errorMessage);
    if (result.requestId.isEmpty()) {
        return false;
    }

    result.sessionId = json.value(QStringLiteral("session_id")).toString();
    result.fromNodeId = requiredString(json, QStringLiteral("from_node_id"), errorMessage);
    if (result.fromNodeId.isEmpty()) {
        return false;
    }

    result.toNodeId = requiredString(json, QStringLiteral("to_node_id"), errorMessage);
    if (result.toNodeId.isEmpty()) {
        return false;
    }

    result.routePath = arrayToStringList(json.value(QStringLiteral("route_path")));
    const QJsonValue timestampValue = json.value(QStringLiteral("timestamp"));
    if (timestampValue.isString()) {
        result.timestamp = timestampValue.toString().toLongLong();
    } else {
        result.timestamp = static_cast<qint64>(timestampValue.toDouble(0));
    }

    if (result.timestamp <= 0) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("missing or invalid field: timestamp");
        }
        return false;
    }

    result.needAck = json.value(QStringLiteral("need_ack")).toBool(false);
    *header = result;
    return true;
}

QJsonObject envelopeToJson(const MessageEnvelope &envelope)
{
    QJsonObject json;
    json.insert(QStringLiteral("header"), headerToJson(envelope.header));
    json.insert(QStringLiteral("body"), envelope.body);
    return json;
}

bool envelopeFromJson(const QJsonObject &json, MessageEnvelope *envelope, QString *errorMessage)
{
    if (!envelope) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("envelope output is null");
        }
        return false;
    }

    if (!json.value(QStringLiteral("header")).isObject()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("missing object field: header");
        }
        return false;
    }

    if (!json.value(QStringLiteral("body")).isObject()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("missing object field: body");
        }
        return false;
    }

    MessageEnvelope parsed;
    if (!headerFromJson(json.value(QStringLiteral("header")).toObject(), &parsed.header, errorMessage)) {
        return false;
    }

    parsed.body = json.value(QStringLiteral("body")).toObject();
    *envelope = parsed;
    return true;
}

QJsonObject makeResultBody(int result, const QString &message)
{
    QJsonObject body;
    body.insert(QStringLiteral("result"), result);
    body.insert(QStringLiteral("message"), message);
    return body;
}

QJsonObject makeChunkAckBody(int result,
                             const QString &message,
                             const QString &transferId,
                             int chunkIndex,
                             quint64 chunkOffset,
                             int receivedSize,
                             bool isLastChunk,
                             bool checksumOk)
{
    QJsonObject body = makeResultBody(result, message);
    body.insert(QStringLiteral("transfer_id"), transferId);
    body.insert(QStringLiteral("chunk_index"), chunkIndex);
    body.insert(QStringLiteral("chunk_offset"), QString::number(chunkOffset));
    body.insert(QStringLiteral("received_size"), receivedSize);
    body.insert(QStringLiteral("is_last_chunk"), isLastChunk);
    body.insert(QStringLiteral("chunk_checksum_ok"), checksumOk);
    return body;
}

} // namespace Protocol
} // namespace FileAuto
