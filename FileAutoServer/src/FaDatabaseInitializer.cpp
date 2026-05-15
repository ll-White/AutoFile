#include "FaDatabaseInitializer.h"

#include "log/FaLogger.h"

#include <QtCore/QFile>
#include <QtCore/QTextStream>
#include <QtSql/QSqlError>
#include <QtSql/QSqlQuery>

namespace FileAuto {
namespace Server {

namespace {

QString connectionError(const QSqlDatabase &database)
{
    return database.lastError().text();
}

} // 匿名命名空间

FaDatabaseInitializer::FaDatabaseInitializer(const FaDatabaseConfig &config)
    : m_dbConfig(config)
{
}

bool FaDatabaseInitializer::initialize(const QString &sqlScriptPath)
{
    m_strLastError.clear();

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
    return m_strLastError;
}

bool FaDatabaseInitializer::createDatabase()
{
    const QString connectionName = QStringLiteral("FileAutoBootstrap");
    {
        QSqlDatabase database = QSqlDatabase::addDatabase(m_dbConfig.driverName, connectionName);
        database.setHostName(m_dbConfig.hostName);
        database.setPort(m_dbConfig.port);
        database.setUserName(m_dbConfig.userName);
        database.setPassword(m_dbConfig.password);

        if (!database.open()) {
            m_strLastError = QStringLiteral("open mysql bootstrap connection failed: %1").arg(connectionError(database));
            return false;
        }

        QSqlQuery query(database);
        const QString sql = QStringLiteral(
            "CREATE DATABASE IF NOT EXISTS `%1` "
            "DEFAULT CHARACTER SET utf8mb4 DEFAULT COLLATE utf8mb4_unicode_ci")
            .arg(m_dbConfig.databaseName);
        if (!query.exec(sql)) {
            m_strLastError = QStringLiteral("create database failed: %1").arg(query.lastError().text());
            database.close();
            return false;
        }

        database.close();
    }
    QSqlDatabase::removeDatabase(connectionName);
    FaLogger::info(QStringLiteral("MySQL database ensured: %1").arg(m_dbConfig.databaseName));
    return true;
}

bool FaDatabaseInitializer::openApplicationDatabase(QSqlDatabase *database)
{
    if (!database) {
        m_strLastError = QStringLiteral("database output is null");
        return false;
    }

    const QString connectionName = QStringLiteral("FileAutoApp");
    *database = QSqlDatabase::addDatabase(m_dbConfig.driverName, connectionName);
    database->setHostName(m_dbConfig.hostName);
    database->setPort(m_dbConfig.port);
    database->setDatabaseName(m_dbConfig.databaseName);
    database->setUserName(m_dbConfig.userName);
    database->setPassword(m_dbConfig.password);

    if (!database->open()) {
        m_strLastError = QStringLiteral("open FileAuto database failed: %1").arg(connectionError(*database));
        return false;
    }

    FaLogger::info(QStringLiteral("MySQL connected: %1:%2/%3")
                       .arg(m_dbConfig.hostName)
                       .arg(m_dbConfig.port)
                       .arg(m_dbConfig.databaseName));
    return true;
}

bool FaDatabaseInitializer::executeSqlScript(QSqlDatabase &database, const QString &sqlScriptPath)
{
    QFile file(sqlScriptPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        m_strLastError = QStringLiteral("open sql script failed: %1").arg(sqlScriptPath);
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
            m_strLastError = QStringLiteral("execute sql failed: %1, sql=%2")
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

        const QString upperStatement = statement.left(80).trimmed().toUpper();
        // 跳过脚本中的建库与切库语句，运行库名由启动配置决定。
        if (upperStatement.startsWith(QStringLiteral("CREATE DATABASE"))) {
            continue;
        }
        if (upperStatement.startsWith(QStringLiteral("USE "))) {
            continue;
        }

        result.append(statement);
    }
    return result;
}

} // 命名空间 Server
} // 命名空间 FileAuto
