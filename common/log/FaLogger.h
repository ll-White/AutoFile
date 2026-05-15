#pragma once

#include <QtCore/QString>

namespace FileAuto {

// 日志工具类：统一安装 Qt 日志处理器，并提供简洁的 info/warn/error 输出入口。
class FaLogger
{
public:
    // 安装全局 Qt 消息处理器，使 qDebug/qWarning 等输出进入统一格式。
    static void install();

    // 输出普通信息日志。
    static void info(const QString &message);

    // 输出警告日志。
    static void warn(const QString &message);

    // 输出错误日志。
    static void error(const QString &message);

    // 将 Qt 日志级别转换为可读文本。
    static QString levelName(QtMsgType type);
};

} // 命名空间 FileAuto
