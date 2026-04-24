#include "database/FaDatabaseInitializer.h"
#include "log/FaLogger.h"
#include "network/FaTcpServer.h"
#include "service/FaNodeRegistryService.h"
#include "service/FaRepoService.h"
#include "service/FaTransferTaskService.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>

using FileAuto::FaLogger;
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

quint16 parsePort(const QStringList &args)
{
    if (args.size() >= 2) {
        bool ok = false;
        const int port = args.at(1).toInt(&ok);
        if (ok && port > 0 && port <= 65535) {
            return static_cast<quint16>(port);
        }
    }
    return 29300;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("FileAutoServer"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    FaLogger::install();

    FaLogger::info(QStringLiteral("FileAutoServer starting"));

    FaDatabaseInitializer databaseInitializer;
    const QString sqlScriptPath = findDatabaseScript();
    if (!databaseInitializer.initialize(sqlScriptPath)) {
        FaLogger::error(QStringLiteral("database initialize failed: %1").arg(databaseInitializer.lastError()));
        return 2;
    }

    FaNodeRegistryService nodeRegistryService;
    if (!nodeRegistryService.open()) {
        FaLogger::error(QStringLiteral("node registry service open failed: %1").arg(nodeRegistryService.lastError()));
        return 4;
    }

    FaRepoService repoService;
    if (!repoService.open()) {
        FaLogger::error(QStringLiteral("repo service open failed: %1").arg(repoService.lastError()));
        return 5;
    }

    FaTransferTaskService transferTaskService;
    if (!transferTaskService.open()) {
        FaLogger::error(QStringLiteral("transfer task service open failed: %1").arg(transferTaskService.lastError()));
        return 6;
    }

    FaTcpServer server(&nodeRegistryService, &repoService, &transferTaskService);
    if (!server.start(parsePort(app.arguments()))) {
        return 3;
    }

    return app.exec();
}
