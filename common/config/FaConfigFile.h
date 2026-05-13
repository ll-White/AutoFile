#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

namespace FileAuto {

class FaConfigFile
{
public:
    static QString pathFromArguments(const QStringList &arguments);
    static QStringList mergeArguments(const QStringList &arguments,
                                      const QString &sectionName,
                                      QString *loadedPath = nullptr,
                                      QString *errorMessage = nullptr);
    static QString sectionStringValue(const QStringList &arguments,
                                      const QString &sectionName,
                                      const QString &keyName,
                                      QString *loadedPath = nullptr,
                                      QString *errorMessage = nullptr);
};

} // namespace FileAuto
