#include "checkpoint.h"
#include "git.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <algorithm>

namespace checkpoint {
namespace {

// A private copy of the index. Starting from the real one keeps its cached
// file times, so unchanged files need not be read again.
class Snapshot {
public:
    explicit Snapshot(const QString &dir) : git(dir), m_dir(dir)
    {
        const auto r = git.run({"rev-parse", "--absolute-git-dir", "--git-path", "index"});
        const auto lines = QString::fromUtf8(r.out).split('\n');
        if (!r.ok() || lines.size() < 2) {
            error = QString::fromUtf8(r.err);
            return;
        }
        m_index = lines[0].trimmed() + "/tern-index-" + QUuid::createUuid().toString(QUuid::Id128);
        const QString real = QDir(dir).absoluteFilePath(lines[1].trimmed());
        const QFileInfo info(real);
        if (info.exists()) {
            // Keep the index's own time. Git compares it with each file's time to
            // spot edits made right after the index was written; a newer time on
            // the copy would make it miss them. Read first, so it is never too new.
            const QDateTime written = info.lastModified();
            QFile copy(m_index);
            if (!QFile::copy(real, m_index) || !copy.open(QIODevice::ReadWrite)
                || !copy.setFileTime(written, QFileDevice::FileModificationTime)) {
                error = "Could not copy the index to " + m_index;
                return;
            }
        }
        if (!step({"add", "-A"}).ok())
            return;
        tree = QString::fromLatin1(step({"write-tree"}).out).trimmed();
    }
    ~Snapshot()
    {
        if (!m_index.isEmpty()) {
            QFile::remove(m_index);
            QFile::remove(m_index + ".lock");
        }
    }
    GitResult step(const QStringList &args)
    {
        const auto r = git.run(QStringList{"-c", "core.hooksPath=/dev/null", "-c", "advice.addEmbeddedRepo=false"} + args,
                               {}, {{"GIT_INDEX_FILE", m_index}});
        if (!r.ok())
            error = QString::fromUtf8(r.err);
        return r;
    }
    Git git;
    QString tree, error;
private:
    QString m_dir, m_index;
};

Result failed(const QString &why) { return {false, false, why.trimmed(), {}}; }

QString treeOf(const Git &git, const QString &commit)
{
    const auto r = git.run({"rev-parse", "--verify", "--quiet", commit + "^{tree}"});
    return r.ok() ? QString::fromLatin1(r.out).trimmed() : QString();
}

QString line(const GitResult &r) { return QString::fromUtf8(r.out).trimmed(); }

QString refFor(Kind k) { return kRefs + (k == Kept ? "checkpoints/" : "auto/"); }

QList<Point> points(const Git &git) { return parseList(git.run(listArgs()).out); }

// Points stay local, so they work before an identity is configured.
GitResult commitTree(const Git &git, const QString &tree, const QString &parent, const QString &title, const QString &date = {})
{
    QMap<QString, QString> env{{"GIT_AUTHOR_NAME", "Tern"}, {"GIT_AUTHOR_EMAIL", "tern@localhost"},
                               {"GIT_COMMITTER_NAME", "Tern"}, {"GIT_COMMITTER_EMAIL", "tern@localhost"}};
    if (!date.isEmpty()) {
        env["GIT_AUTHOR_DATE"] = date;
        env["GIT_COMMITTER_DATE"] = date;
    }
    QStringList args{"commit-tree", "--no-gpg-sign", tree, "-F", "-"};
    if (!parent.isEmpty())
        args << "-p" << parent;
    return git.run(args, title.toUtf8() + '\n', env);
}

// Which files differ between two trees, as a short title.
QString describe(const Git &git, const QString &from, const QString &to)
{
    const auto r = git.run({"diff-tree", "-r", "--name-only", "-z", "--no-renames", from, to});
    QStringList names;
    int count = 0;
    for (const QByteArray &p : r.out.split('\0')) {
        if (p.isEmpty())
            continue;
        if (++count <= 2)
            names << QString::fromUtf8(p).section('/', -1);
    }
    if (!count)
        return "No file changes";
    return names.join(", ") + (count > 2 ? QString(" and %1 more").arg(count - 2) : QString());
}

Result store(const Git &git, const QString &tree, const QString &head, const QString &title, Kind kind)
{
    const auto c = commitTree(git, tree, head, title);
    if (!c.ok())
        return failed(QString::fromUtf8(c.err));
    const QString id = line(c);
    // Names sort by time. The empty old value means "must not exist yet".
    const qint64 stamp = QDateTime::currentMSecsSinceEpoch();
    GitResult r;
    for (int i = 0; i < 20; ++i) {
        r = git.run({"update-ref", refFor(kind) + QString::number(stamp + i), id, QString(id.size(), '0')});
        if (r.ok())
            return {true, false, {}, id};
    }
    return failed(QString::fromUtf8(r.err));
}

// Reuses the newest point when it already holds these files.
Result save(Snapshot &s, const QString &title, Kind kind)
{
    const Git &git = s.git;
    // Fails, leaving all three empty, before the first commit.
    const QStringList at = line(git.run({"log", "-1", "--no-show-signature", "--format=%H%n%T%n%s", "HEAD"})).split('\n');
    const QString head = at.value(0), headTree = at.value(1), subject = at.value(2);
    const auto all = points(git);
    const QString last = all.isEmpty() ? QString() : all.first().commit;
    const QString lastTree = all.isEmpty() ? QString() : all.first().tree;
    const bool sameHead = !last.isEmpty() && all.first().parent == head;
    if (lastTree == s.tree) {
        // A new commit earns its own mark even though no file changed.
        const bool committed = kind == Automatic && title.isEmpty() && s.tree == headTree && !sameHead;
        if (!committed && (title.isEmpty() || kind == Automatic || all.first().title == title))
            return {true, true, {}, last};
    }
    QString name = title;
    if (name.isEmpty()) {
        if (s.tree == headTree)
            name = kAtCommit + subject;
        else if (!lastTree.isEmpty() && sameHead && lastTree != s.tree)
            name = describe(git, lastTree, s.tree);
        else
            name = headTree.isEmpty() ? QString("First save point") : describe(git, headTree, s.tree);
    }
    return store(git, s.tree, head, name, kind);
}

void tidy(const Git &git)
{
    const qint64 oldest = QDateTime::currentSecsSinceEpoch() - qint64(kAutoDays) * 86400;
    QByteArray commands;
    int n = 0;
    for (const Point &p : points(git))
        if (p.kind == Automatic && (++n > kAutoCount || p.time < oldest) && n > 1)
            commands += "delete " + p.ref.toUtf8() + ' ' + p.commit.toUtf8() + '\n';
    if (!commands.isEmpty())
        git.run({"update-ref", "--stdin"}, commands);
}

} // namespace

Result create(const QString &workDir, const QString &title, Kind kind)
{
    Snapshot s(workDir);
    if (s.tree.isEmpty())
        return failed(s.error);
    const Result r = save(s, title, kind);
    if (r.ok && !r.unchanged && kind == Automatic)
        tidy(s.git);
    return r;
}

Result currentTree(const QString &workDir)
{
    Snapshot s(workDir);
    return s.tree.isEmpty() ? failed(s.error) : Result{true, false, {}, s.tree};
}

Result restore(const QString &workDir, const QString &commit, const QString &name)
{
    Snapshot s(workDir);
    if (s.tree.isEmpty())
        return failed(s.error);
    const QString target = treeOf(s.git, commit);
    if (target.isEmpty())
        return failed("That save point no longer exists.");
    if (target == s.tree)
        return {true, true, {}, {}};
    Result before = save(s, "Before going back", Automatic);
    if (!before.ok)
        return before;
    // A two-way read-tree checks everything first and changes nothing if a
    // file was edited since the snapshot.
    if (!s.step({"read-tree", "-m", "-u", s.tree, target}).ok())
        return {false, false, s.error, before.commit};
    store(s.git, target, line(s.git.run({"rev-parse", "--verify", "--quiet", "HEAD"})), "Went back to: " + name, Automatic);
    before.unchanged = false;
    return before;
}

Result restoreFile(const QString &workDir, const QString &commit, const QString &path)
{
    Snapshot s(workDir);
    if (s.tree.isEmpty())
        return failed(s.error);
    const auto has = s.git.run({"ls-tree", "-z", "--full-tree", commit, "--", path});
    if (!has.ok())
        return failed(QString::fromUtf8(has.err));
    Result before = save(s, "Before bringing back " + path.section('/', -1), Automatic);
    if (!before.ok)
        return before;
    if (has.out.isEmpty()) {
        const QString file = QDir(workDir).filePath(path);
        if (QFile::exists(file) && !QFile::remove(file))
            return {false, false, "Could not remove " + path, before.commit};
    } else if (!s.step({"restore", "--source=" + commit, "--worktree", "--", path}).ok()) {
        return {false, false, s.error, before.commit};
    }
    create(workDir, "Brought back " + path.section('/', -1), Automatic);
    before.unchanged = false;
    return before;
}

Result rename(const QString &workDir, const QString &ref, const QString &title)
{
    const Git git(workDir);
    const QString old = line(git.run({"rev-parse", "--verify", "--quiet", ref}));
    if (old.isEmpty())
        return failed("That save point no longer exists.");
    const auto c = commitTree(git, treeOf(git, old), line(git.run({"rev-parse", "--verify", "--quiet", old + "^"})), title,
                              line(git.run({"log", "-1", "--format=%ct +0000", old})));
    if (!c.ok())
        return failed(QString::fromUtf8(c.err));
    const QString id = line(c), kept = refFor(Kept) + ref.section('/', -1);
    // Same place in the timeline, and both changes happen together or not at all.
    const QByteArray commands = kept == ref ? "update " + ref.toUtf8() + ' ' + id.toUtf8() + ' ' + old.toUtf8() + '\n'
        : "create " + kept.toUtf8() + ' ' + id.toUtf8() + "\ndelete " + ref.toUtf8() + ' ' + old.toUtf8() + '\n';
    const auto r = git.run({"update-ref", "--stdin"}, commands);
    return r.ok() ? Result{true, false, {}, id} : failed(QString::fromUtf8(r.err));
}

QStringList listArgs()
{
    return {"for-each-ref", "--format=%(refname)%00%(objectname)%00%(committerdate:unix)%00%(contents:subject)%00%(tree)%00%(parent)", kRefs};
}

QList<Point> parseList(const QByteArray &out)
{
    QList<Point> all;
    for (const QByteArray &l : out.split('\n')) {
        const auto f = l.split('\0');
        if (f.size() < 6)
            continue;
        const QString ref = QString::fromUtf8(f[0]);
        all.append({ref, QString::fromLatin1(f[1]), QString::fromUtf8(f[3]), f[2].toLongLong(),
                    ref.startsWith(refFor(Automatic)) ? Automatic : Kept,
                    QString::fromLatin1(f[4]), QString::fromLatin1(f[5])});
    }
    std::sort(all.begin(), all.end(), [](const Point &a, const Point &b) {
        return a.ref.section('/', -1).toLongLong() > b.ref.section('/', -1).toLongLong();
    });
    return all;
}
}
