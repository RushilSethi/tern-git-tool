#pragma once
#include <QByteArray>
#include <QList>
#include <QMap>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <functional>

struct GitResult {
    int code = -1;
    QByteArray out;
    QByteArray err;
    bool ok() const { return code == 0; }
};

struct StatusEntry {
    QString path;
    char staged = '.';   // index vs HEAD
    char unstaged = '.'; // working tree vs index; '?' when untracked
    bool conflict = false;
};
QList<StatusEntry> parseStatus(const QByteArray &z);

// Runs the user's own git, so config, hooks and credentials all apply.
class Git : public QObject {
    Q_OBJECT
public:
    explicit Git(QString workDir, QObject *parent = nullptr);
    QString workDir() const { return m_dir; }
    // Full path of git. Never looked up in the current folder, which Windows
    // would otherwise do, running a git.exe that a project happens to contain.
    static QString program();

    using Callback = std::function<void(const GitResult &)>;
    QProcess *start(const QStringList &args, Callback done, const QByteArray &input = {});
    // For anything that can go away first, such as a tab: once `owner` is
    // deleted, the command is stopped and `done` is never called.
    QProcess *start(const QObject *owner, const QStringList &args, Callback done);
    GitResult run(const QStringList &args, const QByteArray &input = {},
                  const QMap<QString, QString> &env = {}) const; // blocking; safe on any thread

    static QStringList statusArgs();
    static constexpr int kWholeFile = 100000000; // context lines
    static QStringList diffArgs(const QString &path, bool staged, int context = 3);
    static QStringList untrackedDiffArgs(const QString &path, int context = 3); // exits 1 on success
    static QStringList commitFilesArgs(const QString &hash); // against the first parent
    static QStringList commitDiffArgs(const QString &hash, const QString &path, int context = 3);
    static QStringList rangeDiffArgs(const QString &from, const QString &to, const QString &path, int context = 3);
    static QStringList applyArgs(bool toIndex, bool reverse);

private:
    void prepare(QProcess &p, const QStringList &args, const QMap<QString, QString> &extra = {}) const;
    QString m_dir;
};
