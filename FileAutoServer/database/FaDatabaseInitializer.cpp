#include "FaDatabaseInitializer.h"

#include "log/FaLogger.h"

#include <QtCore/QFile>
#include <QtCore/QTextStream>
#include <QtSql/QSqlError>
#include <QtSql/QSqlQuery>

namespace FileAuto {
namespace Server {

namespace {

const char kDriverName[] = "QMYSQL";
const char kHostName[] = "127.0.0.1";
const int kPort = 3306;
const char kUserName[] = "root";
const char kPassword[] = "123123";
const char kDatabaseName[] = "FileAuto";

QString connectionError(const QSqlDatabase &database)
{
    return database.lastError().text();
}

} // namespace

FaDatabaseInitializer::FaDatabaseInitializer()
{
}

bool FaDatabaseInitializer::initialize(const QString &sqlScriptPath)
{
    m_lastError.clear();

    if (!createDatabase()) {
        return false;
    }

    QSqlDatabase database;
    if (!openApplicationDatabase(&database)) {
        return false;
    }

    const bool ok = executeSqlScript(database, sqlScriptPath);
    database.close();
    return ok;
}

QString FaDatabaseInitializer::lastError() const
{
    return m_lastError;
}

bool FaDatabaseInitializer::createDatabase()
{
    const QString connectionName = QStringLiteral("FileAutoBootstrap");
    {
        QSqlDatabase database = QSqlDatabase::addDatabase(QString::fromLatin1(kDriverName), connectionName);
        database.setHostName(QString::fromLatin1(kHostName));
        database.setPort(kPort);
        database.setUserName(QString::fromLatin1(kUserName));
        database.setPassword(QString::fromLatin1(kPassword));

        if (!database.open()) {
            m_lastError = QStringLiteral("open mysql bootstrap connection failed: %1").arg(connectionError(database));
            return false;
        }

        QSqlQuery query(database);
        const QString sql = QStringLiteral(
            "CREATE DATABASE IF NOT EXISTS `%1` "
            "DEFAULT CHARACTER SET utf8mb4 DEFAULT COLLATE utf8mb4_unicode_ci")
            .arg(QString::fromLatin1(kDatabaseName));
        if (!query.exec(sql)) {
            m_lastError = QStringLiteral("create database failed: %1").arg(query.lastError().text());
            database.close();
            return false;
        }

        database.close();
    }
    QSqlDatabase::removeDatabase(connectionName);
    FaLogger::info(QStringLiteral("MySQL database ensured: %1").arg(QString::fromLatin1(kDatabaseName)));
    return true;
}

bool FaDatabaseInitializer::openApplicationDatabase(QSqlDatabase *database)
{
    if (!database) {
        m_lastError = QStringLiteral("database output is null");
        return false;
    }

    const QString connectionName = QStringLiteral("FileAutoApp");
    *database = QSqlDatabase::addDatabase(QString::fromLatin1(kDriverName), connectionName);
    database->setHostName(QString::fromLatin1(kHostName));
    database->setPort(kPort);
    database->setDatabaseName(QString::fromLatin1(kDatabaseName));
    database->setUserName(QString::fromLatin1(kUserName));
    database->setPassword(QString::fromLatin1(kPassword));

    if (!database->open()) {
        m_lastError = QStringLiteral("open FileAuto database failed: %1").arg(connectionError(*database));
        return false;
    }

    FaLogger::info(QStringLiteral("MySQL connected: %1:%2/%3")
                       .arg(QString::fromLatin1(kHostName))
                       .arg(kPort)
                       .arg(QString::fromLatin1(kDatabaseName)));
    return true;
}

bool FaDatabaseInitializer::executeSqlScript(QSqlDatabase &database, const QString &sqlScriptPath)
{
    QFile file(sqlScriptPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        m_lastError = QStringLiteral("open sql script failed: %1").arg(sqlScriptPath);
        return false;
    }

    QTextStream stream(&file);
    stream.setCodec("UTF-8");
    const QString script = stream.readAll();
    const QStringList statements = cleanupSqlScript(script);

    QSqlQuery query(database);
    int executed = 0;
    for (const QString &statement : statements) {
        if (statement.trimmed().isEmpty()) {
            continue;
        }

        if (!query.exec(statement)) {
            m_lastError = QStringLiteral("execute sql failed: %1, sql=%2")
                              .arg(query.lastError().text(), statement.left(240));
            return false;
        }
        ++executed;
    }

    FaLogger::info(QStringLiteral("database schema initialized, statements=%1").arg(executed));
    return true;
}

QStringList FaDatabaseInitializer::cleanupSqlScript(const QString &script) const
{
    QString cleaned;
    const QStringList lines = script.split('\n');
    for (QString line : lines) {
        line.remove('\r');
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QStringLiteral("--"))) {
            continue;
        }
        line.replace(QStringLiteral("utf8mb4_0900_ai_ci"), QStringLiteral("utf8mb4_unicode_ci"));
        cleaned.append(line);
        cleaned.append('\n');
    }

    QStringList result;
    const QStringList rawStatements = cleaned.split(';');
    for (QString statement : rawStatements) {
        statement = statement.trimmed();
        if (statement.isEmpty()) {
            continue;
        }

        const QString upper = statement.left(80).trimmed().toUpper();
        // 数据库名由服务端固定创建为 FileAuto，避免 database.sql 中的示例库名覆盖运行库。
        if (upper.startsWith(QStringLiteral("CREATE DATABASE"))) {
            continue;
        }
        if (upper.startsWith(QStringLiteral("USE "))) {
            continue;
        }

        result.append(statement);
    }
    return result;
}

} // namespace Server
} // namespace FileAuto
