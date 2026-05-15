#include "FaDatabaseInitializer.h"
#include "config/FaConfigFile.h"
#include "log/FaLogger.h"
#include "FaTcpServer.h"
#include "FaNodeRegistryService.h"
#include "FaRepoService.h"
#include "FaTransferTaskService.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QProcessEnvironment>

using FileAuto::FaLogger;
using FileAuto::FaConfigFile;
using FileAuto::Server::FaDatabaseConfig;
using FileAuto::Server::FaDatabaseInitializer;
using FileAuto::Server::FaNodeRegistryService;
using FileAuto::Server::FaRepoService;
using FileAuto::Server::FaTcpServer;
using FileAuto::Server::FaTransferTaskService;

namespace {

QString findDatabaseScript()
{
    const QString current = QDir::current().absoluteFilePath(QStringLiteral("database.sql"));
    if (QFile::exists(current)) {
        return current;
    }

    const QString appDir = QCoreApplication::applicationDirPath();
    const QString besideApp = QDir(appDir).absoluteFilePath(QStringLiteral("database.sql"));
    if (QFile::exists(besideApp)) {
        return besideApp;
    }

    return current;
}

int parsePositiveIntOption(const QStringList &args, const QString &name, int fallback);

quint16 parsePort(const QStringList &args)
{
    const int optionPort = parsePositiveIntOption(args, QStringLiteral("port"), 0);
    if (optionPort > 0 && optionPort <= 65535) {
        return static_cast<quint16>(optionPort);
    }

    if (args.size() >= 2) {
        bool ok = false;
        const int port = args.at(1).toInt(&ok);
        if (ok && port > 0 && port <= 65535) {
            return static_cast<quint16>(port);
        }
    }
    return 29300;
}

QString parseStringOption(const QStringList &args, const QString &name, const QString &fallback)
{
    const QString prefix = QStringLiteral("--%1=").arg(name);
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i).startsWith(prefix)) {
            return args.at(i).mid(prefix.size());
        }
        if (args.at(i) == QStringLiteral("--%1").arg(name) && i + 1 < args.size()) {
            return args.at(i + 1);
        }
    }
    return fallback;
}

int parsePositiveIntOption(const QStringList &args, const QString &name, int fallback)
{
    const QString prefix = QStringLiteral("--%1=").arg(name);
    for (int i = 1; i < args.size(); ++i) {
        QString valueText;
        if (args.at(i).startsWith(prefix)) {
            valueText = args.at(i).mid(prefix.size());
        } else if (args.at(i) == QStringLiteral("--%1").arg(name) && i + 1 < args.size()) {
            valueText = args.at(i + 1);
        } else {
            continue;
        }

        bool ok = false;
        const int value = valueText.toInt(&ok);
        if (ok && value > 0) {
            return value;
        }
        FaLogger::warn(QStringLiteral("ignore invalid option --%1=%2").arg(name, valueText));
        return fallback;
    }
    return fallback;
}

int parseEnvInt(const QProcessEnvironment &env, const QString &name, int fallback)
{
    bool ok = false;
    const int value = env.value(name).toInt(&ok);
    return ok && value > 0 ? value : fallback;
}

FaDatabaseConfig parseDatabaseConfig(const QStringList &args)
{
    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    FaDatabaseConfig config;
    config.driverName = parseStringOption(args,
                                          QStringLiteral("db-driver"),
                                          env.value(QStringLiteral("FILEAUTO_DB_DRIVER"), config.driverName));
    config.hostName = parseStringOption(args,
                                        QStringLiteral("db-host"),
                                        env.value(QStringLiteral("FILEAUTO_DB_HOST"), config.hostName));
    config.port = parsePositiveIntOption(args,
                                         QStringLiteral("db-port"),
                                         parseEnvInt(env, QStringLiteral("FILEAUTO_DB_PORT"), config.port));
    config.userName = parseStringOption(args,
                                        QStringLiteral("db-user"),
                                        env.value(QStringLiteral("FILEAUTO_DB_USER")));
    config.password = parseStringOption(args,
                                        QStringLiteral("db-password"),
                                        env.value(QStringLiteral("FILEAUTO_DB_PASSWORD")));
    config.databaseName = parseStringOption(args,
                                            QStringLiteral("db-name"),
                                            env.value(QStringLiteral("FILEAUTO_DB_NAME"), config.databaseName));
    return config;
}

FaTcpServer::TransferRetryOptions parseTransferRetryOptions(const QStringList &args)
{
    FaTcpServer::TransferRetryOptions options;
    options.scanIntervalSeconds = parsePositiveIntOption(args,
                                                         QStringLiteral("retry-scan-sec"),
                                                         options.scanIntervalSeconds);
    options.ackTimeoutSeconds = parsePositiveIntOption(args,
                                                       QStringLiteral("retry-timeout-sec"),
                                                       options.ackTimeoutSeconds);
    options.maxRetryCount = parsePositiveIntOption(args,
                                                   QStringLiteral("retry-max-count"),
                                                   options.maxRetryCount);
    options.batchLimit = parsePositiveIntOption(args,
                                                QStringLiteral("retry-batch-limit"),
                                                options.batchLimit);
    options.cacheCleanupIntervalSeconds = parsePositiveIntOption(args,
                                                                 QStringLiteral("cache-cleanup-sec"),
                                                                 options.cacheCleanupIntervalSeconds);
    return options;
}

} // 匿名命名空间

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("FileAutoServer"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    FaLogger::install();

    FaLogger::info(QStringLiteral("FileAutoServer starting"));

    QString configPath;
    QString configError;
    const QStringList arguments = FaConfigFile::mergeArguments(app.arguments(),
                                                               QStringLiteral("server"),
                                                               &configPath,
                                                               &configError);
    if (!configError.isEmpty()) {
        FaLogger::error(configError);
        return 2;
    } else if (!configPath.isEmpty()) {
        FaLogger::info(QStringLiteral("server config loaded: %1").arg(configPath));
    }

    const FaDatabaseConfig databaseConfig = parseDatabaseConfig(arguments);
    FaLogger::info(QStringLiteral("database config: %1:%2/%3 user=%4")
                       .arg(databaseConfig.hostName)
                       .arg(databaseConfig.port)
                       .arg(databaseConfig.databaseName,
                            databaseConfig.userName.isEmpty() ? QStringLiteral("<empty>") : databaseConfig.userName));
    if (databaseConfig.hostName.isEmpty() ||
        databaseConfig.userName.isEmpty() ||
        databaseConfig.databaseName.isEmpty()) {
        FaLogger::error(QStringLiteral("database config missing, use --db-host/--db-user/--db-name or FILEAUTO_DB_*"));
        return 2;
    }

    FaDatabaseInitializer databaseInitializer(databaseConfig);
    const QString sqlScriptPath = findDatabaseScript();
    if (!databaseInitializer.initialize(sqlScriptPath)) {
        FaLogger::error(QStringLiteral("database initialize failed: %1").arg(databaseInitializer.lastError()));
        return 2;
    }

    FaNodeRegistryService nodeRegistryService(databaseConfig);
    nodeRegistryService.setExpectedAuthToken(parseStringOption(arguments,
                                                               QStringLiteral("auth-token"),
                                                               QProcessEnvironment::systemEnvironment().value(
                                                                   QStringLiteral("FILEAUTO_AUTH_TOKEN"),
                                                                   QStringLiteral("pre_shared_token"))));
    nodeRegistryService.setAckProtocolVersion(parsePositiveIntOption(arguments,
                                                                     QStringLiteral("ack-protocol-version"),
                                                                     parseEnvInt(QProcessEnvironment::systemEnvironment(),
                                                                                 QStringLiteral("FILEAUTO_ACK_PROTOCOL_VERSION"),
                                                                                 FileAuto::Protocol::AckProtocol::CurrentVersion)));
    if (!nodeRegistryService.open()) {
        FaLogger::error(QStringLiteral("node registry service open failed: %1").arg(nodeRegistryService.lastError()));
        return 4;
    }

    FaRepoService repoService(databaseConfig);
    if (!repoService.open()) {
        FaLogger::error(QStringLiteral("repo service open failed: %1").arg(repoService.lastError()));
        return 5;
    }

    FaTransferTaskService transferTaskService(databaseConfig);
    if (!transferTaskService.open()) {
        FaLogger::error(QStringLiteral("transfer task service open failed: %1").arg(transferTaskService.lastError()));
        return 6;
    }

    FaTcpServer server(&nodeRegistryService, &repoService, &transferTaskService);
    server.setTransferRetryOptions(parseTransferRetryOptions(arguments));
    if (!server.start(parsePort(arguments))) {
        return 3;
    }

    return app.exec();
}
