#include "FaConfigFile.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonParseError>
#include <QtCore/QJsonValue>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QVariant>

namespace FileAuto {
namespace {

QString optionValue(const QStringList &arguments, const QString &name)
{
    const QString prefix = QStringLiteral("--%1=").arg(name);
    for (int i = 1; i < arguments.size(); ++i) {
        if (arguments.at(i).startsWith(prefix)) {
            return arguments.at(i).mid(prefix.size());
        }
        if (arguments.at(i) == QStringLiteral("--%1").arg(name) && i + 1 < arguments.size()) {
            return arguments.at(i + 1);
        }
    }
    return QString();
}

bool readRootObject(const QString &path, QJsonObject *object, QString *errorMessage)
{
    if (path.trimmed().isEmpty()) {
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("open config failed: %1").arg(path);
        }
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("parse config failed: %1").arg(parseError.errorString());
        }
        return false;
    }
    if (!document.isObject()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("config root must be a JSON object");
        }
        return false;
    }

    if (object) {
        *object = document.object();
    }
    return true;
}

QString valueToString(const QJsonValue &value)
{
    if (value.isString()) {
        return value.toString();
    }
    if (value.isDouble()) {
        return QString::number(value.toVariant().toLongLong());
    }
    if (value.isBool()) {
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    }
    if (value.isArray()) {
        QStringList values;
        const QJsonArray array = value.toArray();
        for (const QJsonValue &item : array) {
            const QString text = valueToString(item).trimmed();
            if (!text.isEmpty()) {
                values.append(text);
            }
        }
        return values.join(QLatin1Char(','));
    }
    return QString();
}

QJsonValue firstValue(const QJsonObject &object, const QStringList &keys)
{
    for (const QString &key : keys) {
        if (object.contains(key)) {
            return object.value(key);
        }
    }
    return QJsonValue();
}

void appendOption(QStringList *arguments,
                  const QJsonObject &object,
                  const QString &optionName,
                  const QStringList &keys)
{
    const QString value = valueToString(firstValue(object, keys)).trimmed();
    if (!value.isEmpty()) {
        arguments->append(QStringLiteral("--%1=%2").arg(optionName, value));
    }
}

void appendFlag(QStringList *arguments,
                const QJsonObject &object,
                const QString &optionName,
                const QStringList &keys)
{
    const QJsonValue value = firstValue(object, keys);
    if (value.isBool() && value.toBool()) {
        arguments->append(QStringLiteral("--%1").arg(optionName));
    }
}

void appendArgumentsArray(QStringList *arguments, const QJsonObject &object)
{
    const QJsonArray array = object.value(QStringLiteral("arguments")).toArray();
    for (const QJsonValue &value : array) {
        const QString argument = value.toString().trimmed();
        if (!argument.isEmpty()) {
            arguments->append(argument);
        }
    }
}

QStringList sectionArguments(const QJsonObject &section, const QString &sectionName)
{
    QStringList arguments;
    appendArgumentsArray(&arguments, section);

    if (sectionName == QStringLiteral("server")) {
        appendOption(&arguments, section, QStringLiteral("port"), QStringList() << QStringLiteral("port"));
        appendOption(&arguments, section, QStringLiteral("auth-token"), QStringList() << QStringLiteral("auth_token") << QStringLiteral("auth-token"));
        appendOption(&arguments, section, QStringLiteral("ack-protocol-version"), QStringList() << QStringLiteral("ack_protocol_version") << QStringLiteral("ack-protocol-version"));
        appendOption(&arguments, section, QStringLiteral("cache-cleanup-sec"), QStringList() << QStringLiteral("cache_cleanup_sec") << QStringLiteral("cache-cleanup-sec"));
        appendOption(&arguments, section, QStringLiteral("retry-scan-sec"), QStringList() << QStringLiteral("retry_scan_sec") << QStringLiteral("retry-scan-sec"));
        appendOption(&arguments, section, QStringLiteral("retry-timeout-sec"), QStringList() << QStringLiteral("retry_timeout_sec") << QStringLiteral("retry-timeout-sec"));
        appendOption(&arguments, section, QStringLiteral("retry-max-count"), QStringList() << QStringLiteral("retry_max_count") << QStringLiteral("retry-max-count"));
        appendOption(&arguments, section, QStringLiteral("retry-batch-limit"), QStringList() << QStringLiteral("retry_batch_limit") << QStringLiteral("retry-batch-limit"));

        const QJsonObject db = section.value(QStringLiteral("db")).toObject();
        appendOption(&arguments, db, QStringLiteral("db-driver"), QStringList() << QStringLiteral("driver") << QStringLiteral("driver_name"));
        appendOption(&arguments, db, QStringLiteral("db-host"), QStringList() << QStringLiteral("host") << QStringLiteral("host_name"));
        appendOption(&arguments, db, QStringLiteral("db-port"), QStringList() << QStringLiteral("port"));
        appendOption(&arguments, db, QStringLiteral("db-user"), QStringList() << QStringLiteral("user") << QStringLiteral("user_name"));
        appendOption(&arguments, db, QStringLiteral("db-password"), QStringList() << QStringLiteral("password"));
        appendOption(&arguments, db, QStringLiteral("db-name"), QStringList() << QStringLiteral("name") << QStringLiteral("database") << QStringLiteral("database_name"));

        const QJsonObject retry = section.value(QStringLiteral("retry")).toObject();
        appendOption(&arguments, retry, QStringLiteral("retry-scan-sec"), QStringList() << QStringLiteral("scan_sec") << QStringLiteral("scan_interval_sec"));
        appendOption(&arguments, retry, QStringLiteral("retry-timeout-sec"), QStringList() << QStringLiteral("timeout_sec") << QStringLiteral("ack_timeout_sec"));
        appendOption(&arguments, retry, QStringLiteral("retry-max-count"), QStringList() << QStringLiteral("max_count") << QStringLiteral("max_retry_count"));
        appendOption(&arguments, retry, QStringLiteral("retry-batch-limit"), QStringList() << QStringLiteral("batch_limit"));
    } else if (sectionName == QStringLiteral("client")) {
        appendOption(&arguments, section, QStringLiteral("host"), QStringList() << QStringLiteral("host") << QStringLiteral("server_host"));
        appendOption(&arguments, section, QStringLiteral("port"), QStringList() << QStringLiteral("port") << QStringLiteral("server_port"));
        appendOption(&arguments, section, QStringLiteral("node-id"), QStringList() << QStringLiteral("node_id") << QStringLiteral("node-id"));
        appendOption(&arguments, section, QStringLiteral("target-node"), QStringList() << QStringLiteral("target_node") << QStringLiteral("target-node"));
        appendOption(&arguments, section, QStringLiteral("auth-token"), QStringList() << QStringLiteral("auth_token") << QStringLiteral("auth-token"));
        appendOption(&arguments, section, QStringLiteral("capabilities"), QStringList() << QStringLiteral("capabilities"));
        appendOption(&arguments, section, QStringLiteral("transfer-chunk-size"), QStringList() << QStringLiteral("transfer_chunk_size") << QStringLiteral("transfer-chunk-size"));
        appendFlag(&arguments, section, QStringLiteral("auto-connect"), QStringList() << QStringLiteral("auto_connect") << QStringLiteral("auto-connect"));
        appendFlag(&arguments, section, QStringLiteral("no-demo-transfer"), QStringList() << QStringLiteral("no_demo_transfer") << QStringLiteral("no-demo-transfer"));
        appendFlag(&arguments, section, QStringLiteral("no-repo-demo-flow"), QStringList() << QStringLiteral("no_repo_demo_flow") << QStringLiteral("no-repo-demo-flow"));
    }

    return arguments;
}

QJsonObject loadSection(const QStringList &arguments,
                        const QString &sectionName,
                        QString *loadedPath,
                        QString *errorMessage)
{
    const QString path = FaConfigFile::pathFromArguments(arguments);
    if (loadedPath) {
        *loadedPath = QString();
    }
    if (path.isEmpty()) {
        return QJsonObject();
    }

    QJsonObject root;
    if (!readRootObject(path, &root, errorMessage)) {
        return QJsonObject();
    }
    if (!root.contains(sectionName)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("config section missing: %1").arg(sectionName);
        }
        return QJsonObject();
    }
    if (!root.value(sectionName).isObject()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("config section must be a JSON object: %1").arg(sectionName);
        }
        return QJsonObject();
    }
    if (loadedPath) {
        *loadedPath = path;
    }
    return root.value(sectionName).toObject();
}

} // namespace

QString FaConfigFile::pathFromArguments(const QStringList &arguments)
{
    const QString argumentPath = optionValue(arguments, QStringLiteral("config"));
    if (!argumentPath.trimmed().isEmpty()) {
        return argumentPath.trimmed();
    }
    return QProcessEnvironment::systemEnvironment().value(QStringLiteral("FILEAUTO_CONFIG_FILE")).trimmed();
}

QStringList FaConfigFile::mergeArguments(const QStringList &arguments,
                                         const QString &sectionName,
                                         QString *loadedPath,
                                         QString *errorMessage)
{
    const QJsonObject section = loadSection(arguments, sectionName, loadedPath, errorMessage);
    if (section.isEmpty()) {
        return arguments;
    }

    QStringList merged = arguments;
    merged.append(sectionArguments(section, sectionName));
    return merged;
}

QString FaConfigFile::sectionStringValue(const QStringList &arguments,
                                         const QString &sectionName,
                                         const QString &keyName,
                                         QString *loadedPath,
                                         QString *errorMessage)
{
    const QJsonObject section = loadSection(arguments, sectionName, loadedPath, errorMessage);
    if (section.isEmpty()) {
        return QString();
    }
    QString normalizedKey = keyName;
    normalizedKey.replace(QLatin1Char('-'), QLatin1Char('_'));
    return valueToString(firstValue(section, QStringList() << keyName << normalizedKey));
}

} // namespace FileAuto
