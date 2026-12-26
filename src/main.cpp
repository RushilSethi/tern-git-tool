#include "app.h"
#include "mainwindow.h"
#include <QSettings>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("Tern");
    app.setApplicationVersion(TERN_VERSION);
    app.setDesktopFileName("tern");
    applyLook(app);
    MainWindow w;
    w.show();
    QSettings settings("Tern", "Tern");
    QObject::connect(&w, &MainWindow::repositoryOpened, &w, [&](const QString &path) { settings.setValue("lastRepository", path); });
    w.setAutoSave(settings.value("autoSave", true).toBool());
    QObject::connect(&w, &MainWindow::autoSaveChanged, &w, [&](bool on) { settings.setValue("autoSave", on); });
    const QString last = settings.value("lastRepository").toString();
    QString error;
    if (const QStringList args = app.arguments(); args.size() > 1) {
        if (!w.openRepository(args[1], &error))
            w.fail(error);
    } else if (last.isEmpty() || !w.openRepository(last)) {
        w.showHelp();
    }
    return app.exec();
}
