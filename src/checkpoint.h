#pragma once
#include <QList>
#include <QString>
#include <QStringList>

// Save points are commits kept beside the branch, under kRefs. Each holds
// every tracked and new file, but not ignored ones. HEAD, the branch and the
// staging area are never touched, and Tern never pushes them.
// These calls block, so run them off the UI thread.
namespace checkpoint {
inline const QString kRefs = "refs/worktree/tern/";
inline const QString kAtCommit = "At commit: "; // starts the title of a point that equals a commit

// Automatic points are tidied away after a while; kept ones never are.
enum Kind { Kept, Automatic };
constexpr int kAutoDays = 14, kAutoCount = 300;

struct Result {
    bool ok = false;
    bool unchanged = false; // nothing needed doing
    QString error;
    QString commit;         // the point made or reused; for restores, the state before
};

// Without a title, it is named after the files that changed.
Result create(const QString &workDir, const QString &title, Kind kind = Kept);
// The current files as a bare tree, for comparing. Its id is in `commit`.
Result currentTree(const QString &workDir);
// Makes the files match the point exactly, removing newer ones. The state
// before is always a save point too, so this can be undone.
Result restore(const QString &workDir, const QString &commit, const QString &name);
Result restoreFile(const QString &workDir, const QString &commit, const QString &path);
// Gives a point a title and keeps it for good.
Result rename(const QString &workDir, const QString &ref, const QString &title);

struct Point { QString ref, commit, title; qint64 time; Kind kind; QString tree, parent; };
QStringList listArgs();
QList<Point> parseList(const QByteArray &out); // newest first
}
