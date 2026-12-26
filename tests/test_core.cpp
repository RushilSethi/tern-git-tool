#include "checkpoint.h"
#include "diff.h"
#include "git.h"
#include "graph.h"
#include "merge3.h"
#include "syntax.h"
#include <QDir>
#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QtTest>

static void put(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

struct Repo {
    QTemporaryDir dir;
    Git git{dir.path()};
    Repo()
    {
        git.run({"init", "-q"});
        git.run({"config", "user.name", "Test"});
        git.run({"config", "user.email", "test@example.invalid"});
        git.run({"config", "core.autocrlf", "false"});
        git.run({"config", "commit.gpgsign", "false"});
        git.run({"config", "core.hooksPath", "no-hooks"});
        // Hostile diff settings: parsing must not depend on them.
        git.run({"config", "diff.noprefix", "true"});
        git.run({"config", "color.ui", "always"});
    }
    QString file(const QString &n) const { return dir.filePath(n); }
    QByteArray index(const QString &n) const { return git.run({"show", ":" + n}).out; }
    FileDiff diff(const QString &n, bool staged) const
    {
        const auto d = parseDiff(git.run(Git::diffArgs(n, staged)).out);
        return d.isEmpty() ? FileDiff{} : d.first();
    }
};

struct L { QByteArray text; bool noEol; };
static QList<L> split(const QByteArray &d)
{
    QList<L> out;
    qsizetype p = 0;
    while (p < d.size()) {
        const auto n = d.indexOf('\n', p);
        if (n < 0) { out.append({d.mid(p), true}); break; }
        out.append({d.mid(p, n - p), false});
        p = n + 1;
    }
    return out;
}

// What the file should become, worked out without going through a patch.
static QByteArray expected(const QByteArray &base, const FileDiff &f, const LineSet &sel, bool fwd)
{
    const auto lines = split(base);
    QList<L> out;
    int at = 0;
    for (int h = 0; h < f.hunks.size(); ++h) {
        const Hunk &k = f.hunks[h];
        const int count = fwd ? k.oldCount : k.newCount;
        const int first = (fwd ? k.oldStart : k.newStart) - (count ? 1 : 0);
        while (at < first) out.append(lines[at++]);
        for (int i = 0; i < k.lines.size(); ++i) {
            const DiffLine &l = k.lines[i];
            const bool inBase = l.kind == DiffLine::Context || l.kind == (fwd ? DiffLine::Del : DiffLine::Add);
            const bool chosen = sel.contains({h, i});
            if (l.kind == DiffLine::Context || inBase != chosen) out.append({l.text, l.noEol});
            at += inBase;
        }
    }
    while (at < lines.size()) out.append(lines[at++]);
    QByteArray r;
    for (int i = 0; i < out.size(); ++i)
        r += out[i].text + (out[i].noEol && i == out.size() - 1 ? "" : "\n");
    return r;
}

static QByteArray randomText(QRandomGenerator &g, int n)
{
    static const char *pool[] = {"a", "b", "", "--- x", "+++ y", "@@ -1 +1 @@", "\\ z", "tab\t", "cr\r", "\xc3\xa9"};
    QByteArray r;
    for (int i = 0; i < n; ++i) r += QByteArray(pool[g.bounded(10)]) + '\n';
    if (n && g.bounded(2)) r.chop(1);
    return r;
}
static QByteArray mutate(QRandomGenerator &g, const QByteArray &src)
{
    QByteArray r;
    for (const L &l : split(src)) {
        const int k = g.bounded(8);
        if (k == 0) continue;
        if (k == 1) r += "new" + QByteArray::number(g.bounded(5)) + '\n';
        r += (k == 2 ? "edit " + l.text : l.text) + '\n';
    }
    if (!r.isEmpty() && g.bounded(2)) r.chop(1);
    return r;
}
static LineSet pick(QRandomGenerator &g, const FileDiff &f)
{
    LineSet s;
    for (int h = 0; h < f.hunks.size(); ++h)
        for (int i = 0; i < f.hunks[h].lines.size(); ++i)
            if (f.hunks[h].lines[i].kind != DiffLine::Context && g.bounded(2)) s.insert({h, i});
    return s;
}

class TestCore : public QObject {
    Q_OBJECT
    void roundTrip(bool stage)
    {
        Repo r;
        QRandomGenerator g(stage ? 11 : 22);
        int applied = 0;
        for (int i = 0; i < 150; ++i) {
            const QByteArray a = randomText(g, 1 + g.bounded(40));
            const QByteArray b = mutate(g, a);
            put(r.file("f"), a);
            QVERIFY(r.git.run({"add", "f"}).ok());
            if (!stage)
                QVERIFY(r.git.run({"commit", "-q", "--allow-empty", "-m", "x"}).ok());
            put(r.file("f"), b);
            if (!stage)
                QVERIFY(r.git.run({"add", "f"}).ok());
            const FileDiff d = r.diff("f", !stage);
            const LineSet sel = pick(g, d);
            const auto dir = stage ? PatchDirection::Forward : PatchDirection::Reverse;
            const QByteArray patch = buildPatch(d, sel, dir);
            QCOMPARE(patch.isEmpty(), sel.isEmpty());
            if (sel.isEmpty()) continue;
            const auto res = r.git.run(Git::applyArgs(true, !stage), patch);
            QVERIFY2(res.ok(), "case " + QByteArray::number(i) + ": " + res.err + patch);
            QCOMPARE(r.index("f"), expected(stage ? a : b, d, sel, stage));
            ++applied;
        }
        QVERIFY(applied > 90);
    }
private slots:
    void parse()
    {
        const auto d = parseDiff("diff --git a/x b/x\nindex 1..2 100644\n--- a/x\n+++ b/x\n"
                                 "@@ -1,2 +1,2 @@ fn()\n one\n--- two\n+++ 2\n\\ No newline at end of file\n"
                                 "diff --git a/y b/y\nBinary files a/y and b/y differ\n");
        QCOMPARE(d.size(), 2);
        QCOMPARE(d[0].hunks.size(), 1);
        QCOMPARE(d[0].hunks[0].section, QByteArray("fn()"));
        QCOMPARE(d[0].hunks[0].lines.size(), 3);
        QCOMPARE(d[0].hunks[0].lines[1].text, QByteArray("-- two"));
        QCOMPARE(d[0].hunks[0].lines[1].oldNo, 2);
        QVERIFY(d[0].hunks[0].lines[2].noEol);
        QVERIFY(d[1].binary);
    }
    void wordSpan()
    {
        const auto s = ::wordSpan("int count = 1;", "int counter = 1;");
        QCOMPARE(QByteArray("int count = 1;").mid(s.aStart, s.aLen), QByteArray("count"));
        QCOMPARE(QByteArray("int counter = 1;").mid(s.bStart, s.bLen), QByteArray("counter"));
        const auto e = ::wordSpan("same", "same");
        QCOMPARE(e.aLen + e.bLen, 0);
    }
    void statusParse()
    {
        Repo r;
        put(r.file("a b"), "1\n");
        put(r.file("gone"), "1\n");
        r.git.run({"add", "."});
        r.git.run({"commit", "-qm", "x"});
        put(r.file("a b"), "2\n");
        r.git.run({"add", "a b"});
        put(r.file("a b"), "3\n");
        QFile::remove(r.file("gone"));
        put(r.file("new"), "n\n");
        const auto s = parseStatus(r.git.run(Git::statusArgs()).out);
        QCOMPARE(s.size(), 3);
        QCOMPARE(s[0].path, QString("a b"));
        QCOMPARE(s[0].staged, 'M');
        QCOMPARE(s[0].unstaged, 'M');
        QCOMPARE(s[1].unstaged, 'D');
        QCOMPARE(s[2].path, QString("new"));
        QCOMPARE(s[2].unstaged, '?');
        // Conflicts
        Repo c;
        put(c.file("f"), "0\n"); c.git.run({"add", "."}); c.git.run({"commit", "-qm", "0"});
        c.git.run({"checkout", "-qb", "side"});
        put(c.file("f"), "1\n"); c.git.run({"commit", "-qam", "1"});
        c.git.run({"checkout", "-q", "-"});
        put(c.file("f"), "2\n"); c.git.run({"commit", "-qam", "2"});
        QVERIFY(!c.git.run({"merge", "side"}).ok());
        const auto u = parseStatus(c.git.run(Git::statusArgs()).out);
        QCOMPARE(u.size(), 1);
        QVERIFY(u[0].conflict);
        QCOMPARE(u[0].path, QString("f"));
    }
    void graph()
    {
        // m merges s into a; both come from r.
        GraphLayout g;
        const auto m = g.add("m", {"a", "s"});
        QCOMPARE(m.column, short(0));
        QCOMPARE(m.bottom.size(), 2);
        QCOMPARE(g.add("s", {"r"}).column, short(1));
        const auto a = g.add("a", {"r"});
        QCOMPARE(a.column, short(0));
        const auto root = g.add("r", {});
        QCOMPARE(root.top.size(), 1);
        QVERIFY(root.bottom.isEmpty());
        QCOMPARE(g.add("other", {}).column, short(0));
    }
    void stageLines() { roundTrip(true); }
    void unstageLines() { roundTrip(false); }
    void newFile()
    {
        Repo r;
        put(r.file("n"), "1\n2\n3");
        const auto raw = r.git.run(Git::untrackedDiffArgs("n"));
        QCOMPARE(raw.code, 1);
        const FileDiff d = parseDiff(raw.out).value(0);
        QVERIFY(d.isNew);
        auto res = r.git.run(Git::applyArgs(true, false), buildPatch(d, {{0, 0}, {0, 2}}, PatchDirection::Forward));
        QVERIFY2(res.ok(), res.err);
        QCOMPARE(r.index("n"), QByteArray("1\n3"));
        // Unstage one line of the newly added file: it must stay staged.
        const FileDiff s = r.diff("n", true);
        res = r.git.run(Git::applyArgs(true, true), buildPatch(s, {{0, 1}}, PatchDirection::Reverse));
        QVERIFY2(res.ok(), res.err);
        QCOMPARE(r.index("n"), QByteArray("1\n"));
    }
    void deletedFile()
    {
        Repo r;
        put(r.file("d"), "1\n2\n3\n");
        r.git.run({"add", "."});
        r.git.run({"commit", "-qm", "x"});
        QFile::remove(r.file("d"));
        const FileDiff d = r.diff("d", false);
        QVERIFY(d.isDeleted);
        auto res = r.git.run(Git::applyArgs(true, false), buildPatch(d, {{0, 1}}, PatchDirection::Forward));
        QVERIFY2(res.ok(), res.err);
        QCOMPARE(r.index("d"), QByteArray("1\n3\n"));
    }
    void ownerGone()
    {
        Repo r;
        bool ran = false;
        auto *owner = new QObject;
        QPointer<QProcess> p = r.git.start(owner, {"status"}, [&](const GitResult &) { ran = true; });
        delete owner;
        QTRY_VERIFY(!p);
        QVERIFY(!ran);
    }
    void oddPaths()
    {
#ifdef Q_OS_WIN
        const QString kOdd = "[x]"; // Windows does not allow * in names
#else
        const QString kOdd = "[x]*";
#endif
        for (const QString &n : {QString("with space"), QString::fromUtf8("caf\xc3\xa9 \xe2\x9c\x93"), kOdd}) {
            Repo r;
            put(r.file(n), "1\n2\n");
            r.git.run({"add", "."});
            const FileDiff d = r.diff(n, true);
            const auto res = r.git.run(Git::applyArgs(true, true), buildPatch(d, {{0, 0}}, PatchDirection::Reverse));
            QVERIFY2(res.ok(), res.err);
            QCOMPARE(r.index(n), QByteArray("2\n"));
        }
    }
    // Every file outside .git, with its content.
    static QMap<QString, QByteArray> disk(const Repo &r, const QString &sub = {})
    {
        QMap<QString, QByteArray> m;
        const auto all = QDir(r.file(sub)).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
        for (const auto &i : all) {
            const QString p = sub.isEmpty() ? i.fileName() : sub + "/" + i.fileName();
            if (p == ".git") continue;
            if (i.isDir()) { m.insert(disk(r, p)); continue; }
            QFile f(i.filePath());
            if (f.open(QIODevice::ReadOnly)) m[p] = f.readAll();
        }
        return m;
    }
    static QByteArray repoState(const Repo &r)
    {
        return r.git.run({"rev-parse", "HEAD"}).out + r.git.run({"ls-files", "-s"}).out + r.git.run({"branch", "-a"}).out;
    }
    void checkpointRestore()
    {
        Repo r;
        QDir(r.dir.path()).mkdir("src");
        put(r.file(".gitignore"), "*.log\n");
        put(r.file("a"), "1\n");
        put(r.file("src/b"), "1\n");
        put(r.file("gone"), "1\n");
        r.git.run({"add", "."});
        r.git.run({"commit", "-qm", "x"});
        // Uncommitted state worth keeping: staged, unstaged, new, deleted, ignored.
        put(r.file("a"), "staged\n");
        r.git.run({"add", "a"});
        put(r.file("a"), "working\n");
        put(r.file("src/new"), "n\r\n");
        QFile::remove(r.file("gone"));
        put(r.file("x.log"), "ignored 1\n");
        const auto files = disk(r);
        const auto state = repoState(r);
        const auto c = checkpoint::create(r.dir.path(), "Before the change");
        QVERIFY2(c.ok, qPrintable(c.error));
        QCOMPARE(repoState(r), state);
        QCOMPARE(disk(r), files);
        QVERIFY(checkpoint::create(r.dir.path(), {}).unchanged);

        // Sweeping changes across many files, as a tool might make.
        put(r.file("a"), "wrecked\n");
        QFile::remove(r.file("src/b"));
        put(r.file("gone"), "back\n");
        QDir(r.dir.path()).mkpath("extra/deep");
        put(r.file("extra/deep/junk"), "j\n");
        put(r.file("x.log"), "ignored 2\n");
        const auto wrecked = disk(r);
        const auto undo = checkpoint::restore(r.dir.path(), c.commit, "x");
        QVERIFY2(undo.ok, qPrintable(undo.error));
        auto want = files;
        want["x.log"] = "ignored 2\n"; // ignored files are left alone
        QCOMPARE(disk(r), want);
        QVERIFY(!QDir(r.file("extra")).exists());
        QCOMPARE(repoState(r), state);

        // And the restore itself can be undone.
        QVERIFY(checkpoint::restore(r.dir.path(), undo.commit, "Undo").ok);
        QCOMPARE(disk(r), wrecked);
        // The start, the state before, and one mark for each way back.
        QCOMPARE(checkpoint::parseList(r.git.run(checkpoint::listArgs()).out).size(), 4);
        QVERIFY(QDir(r.file(".git")).entryList({"tern-index*"}).isEmpty());
    }
    void checkpointFile()
    {
        Repo r;
        put(r.file("a"), "1\n");
        put(r.file("[b]"), "1\n");
        const auto c = checkpoint::create(r.dir.path(), "one");
        QVERIFY2(c.ok, qPrintable(c.error)); // no commits yet
        put(r.file("a"), "2\n");
        put(r.file("[b]"), "2\n");
        put(r.file("late"), "2\n");
        QVERIFY(checkpoint::restoreFile(r.dir.path(), c.commit, "[b]").ok);
        QCOMPARE(disk(r), (QMap<QString, QByteArray>{{"a", "2\n"}, {"[b]", "1\n"}, {"late", "2\n"}}));
        QVERIFY(checkpoint::restoreFile(r.dir.path(), c.commit, "late").ok);
        QCOMPARE(disk(r), (QMap<QString, QByteArray>{{"a", "2\n"}, {"[b]", "1\n"}}));
    }
    void timeline()
    {
        Repo r;
        const QString dir = r.dir.path();
        auto titles = [&] {
            QStringList t;
            for (const auto &p : checkpoint::parseList(r.git.run(checkpoint::listArgs()).out)) t << p.title;
            return t;
        };
        put(r.file("a"), "1\n");
        r.git.run({"add", "."});
        r.git.run({"commit", "-qm", "Start"});
        using namespace checkpoint;
        QVERIFY(create(dir, {}, Automatic).ok);
        QCOMPARE(titles(), QStringList{"At commit: Start"});
        QVERIFY(create(dir, {}, Automatic).unchanged);
        put(r.file("a"), "2\n"); put(r.file("b"), "2\n"); put(r.file("c"), "2\n");
        QVERIFY(create(dir, {}, Automatic).ok);
        put(r.file("b"), "3\n");
        QVERIFY(create(dir, {}, Automatic).ok);
        QCOMPARE(titles(), (QStringList{"b", "a, b and 1 more", "At commit: Start"})); // each step, not the total
        // Committing changes no file but is still marked.
        r.git.run({"add", "."});
        r.git.run({"commit", "-qm", "Next"});
        QVERIFY(!create(dir, {}, Automatic).unchanged);
        QVERIFY(create(dir, {}, Automatic).unchanged);
        QCOMPARE(titles().first(), QString("At commit: Next"));
        // Naming keeps the place, the files and the time.
        auto all = parseList(r.git.run(listArgs()).out);
        const auto old = all[1];
        QVERIFY(rename(dir, old.ref, "Works").ok);
        all = parseList(r.git.run(listArgs()).out);
        QCOMPARE(all.size(), 4);
        QCOMPARE(all[1].title, QString("Works"));
        QCOMPARE(all[1].kind, Kept);
        QCOMPARE(all[1].time, old.time);
        QVERIFY(r.git.run({"diff", "--quiet", old.commit, all[1].commit}).ok());
        // Old automatic points are tidied away; kept ones and recent ones stay.
        const QMap<QString, QString> past{{"GIT_AUTHOR_DATE", "1500000000 +0000"}, {"GIT_COMMITTER_DATE", "1500000000 +0000"}};
        const QString ancient = QString::fromLatin1(r.git.run({"commit-tree", "HEAD^{tree}", "-m", "ancient"}, {}, past).out).trimmed();
        r.git.run({"update-ref", kRefs + "auto/1500000000000", ancient});
        r.git.run({"update-ref", kRefs + "checkpoints/1500000000001", ancient});
        put(r.file("a"), "4\n");
        QVERIFY(create(dir, {}, Automatic).ok);
        all = parseList(r.git.run(listArgs()).out);
        QCOMPARE(all.size(), 6);
        QCOMPARE(all.last().kind, Kept);
    }
    // Git trusts a file's size and time, except when it changed in the same
    // second as the index. Save points must not lose that exception.
    void sameSecond()
    {
        Repo r;
        for (int i = 0; i < 3; ++i) {
            QTest::qWait(int(1010 - QDateTime::currentMSecsSinceEpoch() % 1000)); // just after a second begins
            put(r.file("a"), "old " + QByteArray::number(i) + "\n");
            r.git.run({"add", "."});
            put(r.file("a"), "new " + QByteArray::number(i) + "\n"); // same length
            QTest::qWait(1100);
            const auto c = checkpoint::create(r.dir.path(), {}, checkpoint::Automatic);
            QVERIFY2(c.ok, qPrintable(c.error));
            QCOMPARE(r.git.run({"show", c.commit + ":a"}).out, "new " + QByteArray::number(i) + "\n");
        }
    }
    void checkpointFresh()
    {
        QTemporaryDir d; // not a repository
        const auto c = checkpoint::create(d.path(), "x");
        QVERIFY(!c.ok);
        QVERIFY(!c.error.isEmpty());
    }
    void merge3()
    {
        QTemporaryDir d;
        Git git(d.path());
        git.run({"init", "-q"});
        QRandomGenerator g(33);
        int clean = 0, conflicted = 0;
        for (int i = 0; i < 200; ++i) {
            // Mostly distinct lines, lightly edited, so many cases merge cleanly.
            QByteArray base;
            for (int k = 0, n = g.bounded(25); k < n; ++k) base += "row " + QByteArray::number(k % 9) + '\n';
            auto edit = [&](const QByteArray &src) {
                QByteArray r;
                for (const L &l : split(src)) {
                    const int k = g.bounded(18);
                    if (k == 0) continue;
                    if (k == 1) r += "new " + QByteArray::number(g.bounded(3)) + '\n';
                    r += (k == 2 ? "edit " + l.text : l.text) + '\n';
                }
                return r;
            };
            const QByteArray ours = edit(base), theirs = edit(base);
            put(d.filePath("b"), base); put(d.filePath("o"), ours); put(d.filePath("t"), theirs);
            auto edits = [&](const QString &side) {
                return editsFromDiff(parseDiff(git.run({"diff", "--no-index", "-U0", "--diff-algorithm=myers",
                    "--no-indent-heuristic", "b", side}).out).value(0));
            };
            const auto B = splitLines(base).lines, O = splitLines(ours).lines, T = splitLines(theirs).lines;
            const auto chunks = ::merge3(B, O, T, edits("o"), edits("t"));
            QStringList out;
            int at = 0, conflicts = 0;
            for (const auto &c : chunks) {
                // Unchanged stretches must line up on all three sides.
                const int gap = c.base - at;
                QCOMPARE(O.mid(c.ours - gap, gap), B.mid(at, gap));
                QCOMPARE(T.mid(c.theirs - gap, gap), B.mid(at, gap));
                out += B.mid(at, gap);
                conflicts += c.kind == MergeChunk::Conflict;
                out += c.kind == MergeChunk::Theirs ? T.mid(c.theirs, c.theirsLen) : O.mid(c.ours, c.oursLen);
                at = c.base + c.baseLen;
            }
            out += B.mid(at);
            const auto m = git.run({"-c", "diff.algorithm=myers", "merge-file", "-p", "o", "b", "t"});
            if (m.code == 0) {
                QCOMPARE(conflicts, 0);
                QCOMPARE(out, splitLines(QString::fromUtf8(m.out)).lines);
                ++clean;
            } else {
                QVERIFY(m.code > 0 && m.code < 128);
                conflicted += conflicts > 0;
            }
        }
        QVERIFY2(clean > 40 && conflicted > 40, qPrintable(QString("%1 clean, %2 conflicted").arg(clean).arg(conflicted)));
    }
    void syntax()
    {
        using namespace ::syntax;
        QCOMPARE(langFor("a/b.kt"), CLike);
        QCOMPARE(langFor("README"), Plain);
        int st = 0;
        auto s = lex("if (x) \"a\\\"b\" /* open", CLike, st);
        QCOMPARE(s.size(), 3);
        QCOMPARE(s[0].token, Keyword);
        QCOMPARE(s[1].len, 6);
        QCOMPARE(s[2].token, Comment);
        s = lex("still */ return 42;", CLike, st);
        QCOMPARE(s.size(), 3);
        QCOMPARE(s[0].len, 8);
        QCOMPARE(s[2].token, Number);
        QCOMPARE(st, 0);
        // Never out of range, whatever the input.
        QRandomGenerator g(5);
        const QString pool = "\"'`/*#<>-!a1_ \\$@.";
        for (int i = 0; i < 3000; ++i) {
            QString t;
            for (int k = g.bounded(14); k > 0; --k) t += pool[g.bounded(int(pool.size()))];
            for (const Span &x : lex(t, Lang(g.bounded(8)), st))
                QVERIFY2(x.start >= 0 && x.len >= 0 && x.start + x.len <= t.size(), qPrintable(t));
            if (g.bounded(4) == 0) st = 0;
        }
    }
};
QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
