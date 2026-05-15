#pragma once

#include "FaProtocolTypes.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace FileAuto {
namespace Protocol {

// JSON 协议工具类：负责普通对象和统一消息 envelope 的序列化与解析。
class FaJsonUtil
{
public:
    // 将 JSON 对象序列化为无多余空白的 UTF-8 文本。
    static QByteArray toCompactJson(const QJsonObject &object);

    // 将 UTF-8 JSON 文本解析为对象，并返回可读错误信息。
    static bool parseObject(const QByteArray &data, QJsonObject *object, QString *errorMessage);

    // 将消息 envelope 序列化为 JSON 文本。
    static QByteArray serializeEnvelope(const MessageEnvelope &envelope);

    // 将消息 envelope 序列化为带换行的 JSON 行帧。
    static QByteArray serializeEnvelopeLine(const MessageEnvelope &envelope);

    // 从 JSON 文本解析消息 envelope。
    static bool parseEnvelope(const QByteArray &data, MessageEnvelope *envelope, QString *errorMessage);
};

} // 命名空间 Protocol
} // 命名空间 FileAuto
