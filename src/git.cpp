#include "git.h"
#include <QPointer>
#include <QProcessEnvironment>
#include <QStandardPaths>

QList<StatusEntry> parseStatus(const QByteArray &z)
{
    QList<StatusEntry> out;
    const auto records = z.split('\0');
    for (const QByteArray &r : records) {
        if (r.size() < 3)
            continue;
        // Fields before the path in porcelain v2: 8 for "1", 10 for "u".
        const int skip = r[0] == '1' ? 8 : r[0] == 'u' ? 10 : r[0] == '?' ? 1 : 0;
        if (!skip)
            continue;
        qsizetype at = 0;
        for (int i = 0; i < skip && at >= 0; ++i)
            at = r.indexOf(' ', at) + 1;
        StatusEntry e;
        e.path = QString::fromUtf8(r.mid(at));
        if (r[0] == '?') {
            e.unstaged = '?';
        } else {
            e.staged = r[2];
            e.unstaged = r[3];
            e.conflict = r[0] == 'u';
        }
        out.append(e);
    }
    return out;
}

QString Git::program()
{
    static const QString path = [] {
        const QString found = QStandardPaths::findExecutable("git");
#ifdef Q_OS_WIN
        // Not on the PATH, but in the usual place.
        if (found.isEmpty())
            for (const char *root : {"ProgramFiles", "LocalAppData"}) {
                const QString dir = qEnvironmentVariable(root) + (qstrcmp(root, "LocalAppData") ? "" : "/Programs");
                if (const QString git = QStandardPaths::findExecutable("git", {dir + "/Git/cmd"}); !git.isEmpty())
                    return git;
            }
#endif
        return found;
    }();
    return path;
}

static QByteArray notStarted(const QProcess &p)
{
    if (!Git::program().isEmpty())
        return "Could not start git: " + p.errorString().toUtf8();
#if defined(Q_OS_WIN)
    return "Git is not installed. Get it from https://git-scm.com/download/win, then open Tern again.";
#elif defined(Q_OS_MACOS)
    return "Git is not installed. Run \"xcode-select --install\" in Terminal, then open Tern again.";
#else
    return "Git is not installed. Install the \"git\" package, then open Tern again.";
#endif
}

Git::Git(QString workDir, QObject *parent) : QObject(parent), m_dir(std::move(workDir)) {}

void Git::prepare(QProcess &p, const QStringList &args, const QMap<QString, QString> &extra) const
{
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_TERMINAL_PROMPT", "0"); // there is no terminal to answer in
    env.insert("GIT_OPTIONAL_LOCKS", "0");  // background reads never block the user's git
    // Names like "[id].ts" are files, not patterns. Only where paths are given:
    // git passes this on to its own helpers, and stash relies on a pattern.
    if (args.contains("--"))
        env.insert("GIT_LITERAL_PATHSPECS", "1");
    env.insert("LC_ALL", "C.UTF-8");
    env.insert("LANGUAGE", "en"); // some Linux desktops set it, and it beats LC_ALL
    env.insert("GIT_EDITOR", "true"); // keep prepared messages when continuing a merge or rebase
    for (auto i = extra.begin(); i != extra.end(); ++i)
        env.insert(i.key(), i.value());
    p.setProcessEnvironment(env);
    p.setWorkingDirectory(m_dir);
    p.setProgram(program().isEmpty() ? QString("git-not-found") : program());
    p.setArguments(args);
}

QProcess *Git::start(const QStringList &args, Callback done, const QByteArray &input)
{
    auto *p = new QProcess(this);
    prepare(*p, args);
    connect(p, &QProcess::finished, this, [p, done](int code, QProcess::ExitStatus st) {
        done({st == QProcess::NormalExit ? code : -1, p->readAllStandardOutput(), p->readAllStandardError()});
        p->deleteLater();
    });
    connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        done({-1, {}, notStarted(*p)});
        p->deleteLater();
    });
    p->start();
    if (!input.isEmpty())
        p->write(input);
    p->closeWriteChannel();
    return p;
}

QProcess *Git::start(const QObject *owner, const QStringList &args, Callback done)
{
    auto *p = start(args, [alive = QPointer<const QObject>(owner), done](const GitResult &r) {
        if (alive)
            done(r);
    });
    connect(owner, &QObject::destroyed, p, &QProcess::kill);
    return p;
}

GitResult Git::run(const QStringList &args, const QByteArray &input, const QMap<QString, QString> &env) const
{
    QProcess p;
    prepare(p, args, env);
    p.start();
    if (!p.waitForStarted())
        return {-1, {}, notStarted(p)};
    if (!input.isEmpty())
        p.write(input);
    p.closeWriteChannel();
    p.waitForFinished(-1);
    return {p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1,
            p.readAllStandardOutput(), p.readAllStandardError()};
}

QStringList Git::statusArgs()
{
    return {"status", "--porcelain=v2", "-z", "--untracked-files=all", "--no-renames"};
}

// Pinned so that personal diff settings cannot change what gets parsed.
static const QStringList kDiffOptions{"--no-color", "--no-ext-diff", "--no-textconv", "--no-renames",
                               "--src-prefix=a/", "--dst-prefix=b/",
                               "--inter-hunk-context=0", "--submodule=short"};

static QString unified(int n) { return "--unified=" + QString::number(n); }

QStringList Git::diffArgs(const QString &path, bool staged, int context)
{
    QStringList a = QStringList{"diff", unified(context)} + kDiffOptions;
    if (staged)
        a << "--cached";
    return a << "--" << path;
}

QStringList Git::untrackedDiffArgs(const QString &path, int context)
{
    return QStringList{"diff", unified(context)} + kDiffOptions + QStringList{"--no-index", "--", "/dev/null", path};
}

QStringList Git::commitFilesArgs(const QString &hash)
{
    return {"show", "--format=", "-m", "--first-parent", "--name-status", "-z", "--no-renames", hash, "--"};
}

QStringList Git::commitDiffArgs(const QString &hash, const QString &path, int context)
{
    return QStringList{"show", unified(context), "--format=", "-m", "--first-parent"} + kDiffOptions + QStringList{hash, "--", path};
}

QStringList Git::rangeDiffArgs(const QString &from, const QString &to, const QString &path, int context)
{
    return QStringList{"diff", unified(context)} + kDiffOptions + QStringList{from, to, "--", path};
}

QStringList Git::applyArgs(bool toIndex, bool reverse)
{
    QStringList a{"apply", "--whitespace=nowarn"};
    if (toIndex) a << "--cached";
    if (reverse) a << "--reverse";
    return a << "-";
}
