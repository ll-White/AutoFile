#include "config/FaConfigFile.h"
#include "log/FaLogger.h"
#include "FaClientMainWindow.h"

#include <QtCore/QByteArray>
#include <QtWidgets/QApplication>

using FileAuto::Client::FaClientMainWindow;
using FileAuto::FaConfigFile;
using FileAuto::FaLogger;

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("FileAutoClient"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    FaLogger::install();

    QString configPath;
    QString configError;
    const QStringList arguments = FaConfigFile::mergeArguments(app.arguments(),
                                                               QStringLiteral("client"),
                                                               &configPath,
                                                               &configError);
    if (!configError.isEmpty()) {
        FaLogger::error(configError);
        return 2;
    } else if (!configPath.isEmpty()) {
        FaLogger::info(QStringLiteral("client config loaded: %1").arg(configPath));
    }

    QString browseRootsError;
    const QString browseRoots = FaConfigFile::sectionStringValue(app.arguments(),
                                                                 QStringLiteral("client"),
                                                                 QStringLiteral("browse_roots"),
                                                                 nullptr,
                                                                 &browseRootsError);
    if (!browseRoots.isEmpty()) {
        qputenv("FILEAUTO_BROWSE_ROOTS", browseRoots.toUtf8());
    }

    FaClientMainWindow window(arguments);
    window.show();

    return app.exec();
}
