#pragma once

#include "FaDatabaseConfig.h"

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtSql/QSqlDatabase>

namespace FileAuto {
namespace Server {

// FaDatabaseInitializer：服务端数据库初始化器，负责创建业务库并执行 database.sql。
class FaDatabaseInitializer
{
public:
    // 使用外部配置创建初始化器。
    explicit FaDatabaseInitializer(const FaDatabaseConfig &config);

    // 按指定 SQL 脚本初始化数据库结构。
    bool initialize(const QString &sqlScriptPath);
    // 返回最近一次数据库初始化或执行失败的错误信息。
    QString lastError() const;

private:
    // 连接 MySQL 默认库并确保业务数据库存在。
    bool createDatabase();
    // 打开 FileAuto 业务数据库连接。
    bool openApplicationDatabase(QSqlDatabase *database);
    // 执行 database.sql 中的建表脚本。
    bool executeSqlScript(QSqlDatabase &database, const QString &sqlScriptPath);
    // 清理 SQL 脚本文本，拆分出可逐条执行的语句。
    QStringList cleanupSqlScript(const QString &script) const;
    // 数据库连接配置。
    FaDatabaseConfig m_dbConfig;
    // 最近一次错误信息。
    QString m_strLastError;
};

} // 命名空间 Server
} // 命名空间 FileAuto
