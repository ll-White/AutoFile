#include "FaLogger.h"

#include <QtCore/QDateTime>
#include <QtCore/QDebug>
#include <QtCore/QMutex>
#include <QtCore/QTextStream>

namespace FileAuto {

namespace {

QMutex g_logMutex;

void messageHandler(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    QMutexLocker locker(&g_logMutex);
    QTextStream stream(stderr);
    stream << QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz")
           << " [" << FaLogger::levelName(type) << "] "
           << message << endl;
}

} // namespace

void FaLogger::install()
{
    qInstallMessageHandler(messageHandler);
}

void FaLogger::info(const QString &message)
{
    qInfo().noquote() << message;
}

void FaLogger::warn(const QString &message)
{
    qWarning().noquote() << message;
}

void FaLogger::error(const QString &message)
{
    qCritical().noquote() << message;
}

QString FaLogger::levelName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return QStringLiteral("DEBUG");
    case QtInfoMsg:
        return QStringLiteral("INFO");
    case QtWarningMsg:
        return QStringLiteral("WARN");
    case QtCriticalMsg:
        return QStringLiteral("ERROR");
    case QtFatalMsg:
        return QStringLiteral("FATAL");
    }
    return QStringLiteral("LOG");
}

} // namespace FileAuto
