#include "FaJsonUtil.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonParseError>

namespace FileAuto {
namespace Protocol {

QByteArray FaJsonUtil::toCompactJson(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

bool FaJsonUtil::parseObject(const QByteArray &data, QJsonObject *object, QString *errorMessage)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("json parse error: %1").arg(parseError.errorString());
        }
        return false;
    }

    if (!document.isObject()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("json root is not object");
        }
        return false;
    }

    if (object) {
        *object = document.object();
    }
    return true;
}

QByteArray FaJsonUtil::serializeEnvelope(const MessageEnvelope &envelope)
{
    return toCompactJson(envelopeToJson(envelope));
}

QByteArray FaJsonUtil::serializeEnvelopeLine(const MessageEnvelope &envelope)
{
    QByteArray data = serializeEnvelope(envelope);
    data.append('\n');
    return data;
}

bool FaJsonUtil::parseEnvelope(const QByteArray &data, MessageEnvelope *envelope, QString *errorMessage)
{
    QJsonObject object;
    if (!parseObject(data.trimmed(), &object, errorMessage)) {
        return false;
    }
    return envelopeFromJson(object, envelope, errorMessage);
}

} // namespace Protocol
} // namespace FileAuto
