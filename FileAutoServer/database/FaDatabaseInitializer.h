#pragma once

#include <QtCore/QString>
#include <QtSql/QSqlDatabase>

namespace FileAuto {
namespace Server {

class FaDatabaseInitializer
{
public:
    FaDatabaseInitializer();

    bool initialize(const QString &sqlScriptPath);
    QString lastError() const;

private:
    bool createDatabase();
    bool openApplicationDatabase(QSqlDatabase *database);
    bool executeSqlScript(QSqlDatabase &database, const QString &sqlScriptPath);

    QStringList cleanupSqlScript(const QString &script) const;
    QString m_lastError;
};

} // namespace Server
} // namespace FileAuto
