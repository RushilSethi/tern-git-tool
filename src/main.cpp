#include "app.h"
#include "crashlog.h"
#include "mainwindow.h"
#include <QProcess>
#include <QSettings>

int main(int argc, char **argv)
{
#ifdef Q_OS_MACOS
    // Opened from the Finder, an app gets a short PATH, on which git cannot
    // find helpers from Homebrew such as git-lfs or gh.
    QByteArray path = qgetenv("PATH");
    for (const char *dir : {"/opt/homebrew/bin", "/usr/local/bin"})
        if (!path.split(':').contains(dir)) path += QByteArray(":") + dir;
    qputenv("PATH", path);
#endif
    QApplication app(argc, argv);
    app.setApplicationName("Tern");
    app.setApplicationVersion(TERN_VERSION);
    app.setDesktopFileName("tern");
    crashlog::start();
    const QString program = app.applicationFilePath(); // an update replaces the file, so ask before
    const Updater::Kind kind = Updater::kind();
    if (kind == Updater::Folder)
        Updater::removeLeftovers(Updater::installRoot(kind, program));
    applyLook(app);
    bool restart = false;
    int code = 0;
    {
        MainWindow w;
        w.show();
        QSettings settings("Tern", "Tern");
        QObject::connect(&w, &MainWindow::repositoryOpened, &w, [&](const QString &path) { settings.setValue("lastRepository", path); });
        w.setAutoSave(settings.value("autoSave", true).toBool());
        QObject::connect(&w, &MainWindow::autoSaveChanged, &w, [&](bool on) { settings.setValue("autoSave", on); });
        w.setCheckOnStart(settings.value("checkForUpdates", false).toBool());
        QObject::connect(&w, &MainWindow::checkOnStartChanged, &w, [&](bool on) { settings.setValue("checkForUpdates", on); });
        QObject::connect(&w, &MainWindow::restartRequested, &w, [&] { restart = true; });
        const QString last = settings.value("lastRepository").toString();
        if (const QStringList args = app.arguments(); args.size() > 1) {
            w.openOrOffer(args[1]);
        } else {
            if (!last.isEmpty())
                w.openOrOffer(last);
            if (!w.hasRepository())
                w.showHelp();
        }
        if (const QString log = crashlog::lastCrash(); !log.isEmpty())
            w.showCrash(log);
        if (settings.value("checkForUpdates", false).toBool())
            QTimer::singleShot(3000, &w, [&w] { w.checkForUpdates(true); });
        code = app.exec();
    }
    if (restart)
#ifdef Q_OS_MACOS
        QProcess::startDetached("/usr/bin/open", {"-n", Updater::installRoot(Updater::Bundle, program)});
#else
        QProcess::startDetached(program, {});
#endif
    return code;
}
