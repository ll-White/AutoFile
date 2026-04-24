#include "log/FaLogger.h"
#include "network/FaTcpClient.h"

#include <QtCore/QCoreApplication>

using FileAuto::Client::FaTcpClient;
using FileAuto::FaLogger;

namespace {

QString parseHost(const QStringList &args)
{
    if (args.size() >= 2) {
        return args.at(1);
    }
    return QStringLiteral("127.0.0.1");
}

quint16 parsePort(const QStringList &args)
{
    if (args.size() >= 3) {
        bool ok = false;
        const int port = args.at(2).toInt(&ok);
        if (ok && port > 0 && port <= 65535) {
            return static_cast<quint16>(port);
        }
    }
    return 29300;
}

bool parseReportDemoChildren(const QStringList &args)
{
    return args.contains(QStringLiteral("--demo-children"));
}

QString parseOptionValue(const QStringList &args, const QString &prefix)
{
    for (const QString &arg : args) {
        if (arg.startsWith(prefix)) {
            return arg.mid(prefix.size());
        }
    }
    return QString();
}

bool parseEnableDemoTransfer(const QStringList &args)
{
    return !args.contains(QStringLiteral("--no-demo-transfer"));
}

bool parseEnableServerCacheDemo(const QStringList &args)
{
    return args.contains(QStringLiteral("--cache-demo"));
}

bool parseEnableResumeDemo(const QStringList &args)
{
    return args.contains(QStringLiteral("--resume-demo"));
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("FileAutoClient"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    FaLogger::install();

    FaTcpClient client;
    client.start(parseHost(app.arguments()),
                 parsePort(app.arguments()),
                 parseReportDemoChildren(app.arguments()),
                 parseOptionValue(app.arguments(), QStringLiteral("--node-id=")),
                 parseOptionValue(app.arguments(), QStringLiteral("--target-node=")),
                 parseEnableDemoTransfer(app.arguments()),
                 parseEnableServerCacheDemo(app.arguments()),
                 parseEnableResumeDemo(app.arguments()));

    return app.exec();
}
