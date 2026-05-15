#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

namespace FileAuto {

// 配置文件辅助类：负责从命令行或环境变量定位 JSON 配置，并把配置段合并为运行参数。
class FaConfigFile
{
public:
    // 从命令行 `--config` 或 `FILEAUTO_CONFIG_FILE` 环境变量中解析配置文件路径。
    static QString pathFromArguments(const QStringList &arguments);

    // 读取指定配置段，并将配置项转换为当前程序已有的命令行参数列表。
    static QStringList mergeArguments(const QStringList &arguments,
                                      const QString &sectionName,
                                      QString *loadedPath = nullptr,
                                      QString *errorMessage = nullptr);

    // 读取指定配置段中的字符串值，主要用于不适合直接映射为命令行参数的配置项。
    static QString sectionStringValue(const QStringList &arguments,
                                      const QString &sectionName,
                                      const QString &keyName,
                                      QString *loadedPath = nullptr,
                                      QString *errorMessage = nullptr);
};

} // 命名空间 FileAuto
