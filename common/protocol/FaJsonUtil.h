#pragma once

#include "FaProtocolTypes.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace FileAuto {
namespace Protocol {

class FaJsonUtil
{
public:
    static QByteArray toCompactJson(const QJsonObject &object);
    static bool parseObject(const QByteArray &data, QJsonObject *object, QString *errorMessage);

    static QByteArray serializeEnvelope(const MessageEnvelope &envelope);
    static QByteArray serializeEnvelopeLine(const MessageEnvelope &envelope);
    static bool parseEnvelope(const QByteArray &data, MessageEnvelope *envelope, QString *errorMessage);
};

} // namespace Protocol
} // namespace FileAuto
