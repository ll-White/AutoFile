#pragma once

#include <QtCore/QString>

namespace FileAuto {
namespace Server {

// FaDatabaseConfig：服务端数据库连接配置，集中保存数据库驱动、地址、账号和库名。
struct FaDatabaseConfig
{
    // Qt SQL 驱动名称，当前默认使用 MySQL 驱动。
    QString driverName = QStringLiteral("QMYSQL");
    // 数据库服务地址，由命令行、环境变量或配置文件提供。
    QString hostName;
    // 数据库服务端口。
    int port = 3306;
    // 数据库登录用户名。
    QString userName;
    // 数据库登录密码。
    QString password;
    // FileAuto 使用的业务数据库名称。
    QString databaseName = QStringLiteral("FileAuto");
};

} // 命名空间 Server
} // 命名空间 FileAuto
