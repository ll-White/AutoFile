#pragma once

#include <QtCore/QString>

namespace FileAuto {

class FaLogger
{
public:
    static void install();

    static void info(const QString &message);
    static void warn(const QString &message);
    static void error(const QString &message);
    static QString levelName(QtMsgType type);
};

} // namespace FileAuto
