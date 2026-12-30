#include "app.h"
#include "mainwindow.h"
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

// Starting git takes far longer on some systems, notably Windows, so wait
// longer than the usual 5 seconds. A passing test is not slowed by this.
#undef QTRY_COMPARE
#undef QTRY_VERIFY
#undef QTRY_VERIFY2
#define QTRY_COMPARE(a, b) QTRY_COMPARE_WITH_TIMEOUT(a, b, 20000)
#define QTRY_VERIFY(a) QTRY_VERIFY_WITH_TIMEOUT(a, 20000)
#define QTRY_VERIFY2(a, b) QTRY_VERIFY2_WITH_TIMEOUT(a, b, 20000)

static void put(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

struct Bench {
    QTemporaryDir dir;
    Git git{dir.path()};
    MainWindow w;
    DiffView *diff() const { auto *p = w.currentPage(); return p ? p->diff() : nullptr; }
    int groups() const { return diff() ? diff()->groups() : -1; }
    QTreeWidget *files = w.findChild<QTreeWidget *>("files");
    QListView *history = w.findChild<QListView *>("history");
    template <class T> T *get(const char *name) const { return w.findChild<T *>(name); }
    QByteArray disk(const QString &n) const { QFile f(dir.filePath(n)); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>"); }
    void write(const QString &n, const QByteArray &d) { QDir(dir.path()).mkpath(QFileInfo(n).path()); put(dir.filePath(n), d); }
    void commitAll(const QString &m) { git.run({"add", "-A"}); QVERIFY(git.run({"commit", "-qm", m}).ok()); }
    // main and side both change f.txt.
    void diverge(const QByteArray &base, const QByteArray &ours, const QByteArray &theirs)
    {
        write("f.txt", base); commitAll("Base");
        git.run({"checkout", "-qb", "side"});
        write("f.txt", theirs); commitAll("Their change");
        git.run({"checkout", "-q", "main"});
        write("f.txt", ours); commitAll("Our change");
    }
    Bench()
    {
        w.setAutoSave(false); // tests that want it turn it on
        w.confirm = [](const QString &, const QString &) { return true; };
        git.run({"init", "-q", "-b", "main"});
        git.run({"config", "user.name", "Sam Example"});
        git.run({"config", "user.email", "sam@example.invalid"});
        git.run({"config", "commit.gpgsign", "false"});
        git.run({"config", "core.autocrlf", "false"});
        git.run({"config", "core.hooksPath", "no-hooks"});
    }
    QByteArray base() const
    {
        QByteArray b;
        for (int i = 1; i <= 30; ++i) b += "line " + QByteArray::number(i) + '\n';
        return b;
    }
    // One commit, then two separate edits in the working tree.
    QByteArray edited()
    {
        put(dir.filePath("f.txt"), base());
        git.run({"add", "."});
        git.run({"commit", "-qm", "First"});
        const QByteArray e = base().replace("line 2\n", "line two\n").replace("line 28\n", "line 28\nextra\n");
        put(dir.filePath("f.txt"), e);
        return e;
    }
    void open()
    {
        w.show();
        w.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&w));
        QVERIFY(w.openRepository(dir.path()));
    }
    QByteArray index() const { return git.run({"show", ":f.txt"}).out; }
    void click(int group, bool discard) { QTest::mouseClick(diff()->viewport(), Qt::LeftButton, {}, diff()->buttonRect(group, discard).center()); }
    void shot(const QString &name)
    {
        const QString d = qEnvironmentVariable("TERN_SHOTS");
        if (!d.isEmpty()) QVERIFY(w.grab().save(d + "/" + name));
    }
};

class TestUi : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { applyLook(*qApp); }
    void stageHunkAndCommit()
    {
        Bench b;
        b.edited();
        b.open();
        QTRY_COMPARE(b.groups(), 2);
        QTRY_COMPARE(b.history->model()->rowCount(), 2);
        if (QGuiApplication::platformName() != "offscreen") { // no system fonts there
            const QFontMetrics fm(b.diff()->codeFont());
            QCOMPARE(fm.horizontalAdvance("iiii"), fm.horizontalAdvance("WWWW"));
        }
        b.shot("working.png");
        b.click(0, false);
        QTRY_COMPARE(b.index(), b.base().replace("line 2\n", "line two\n"));
        QTRY_COMPARE(b.groups(), 1);
        auto *button = b.w.findChild<QPushButton *>("commit");
        QVERIFY(!button->isEnabled()); // no message yet
        b.w.findChild<QPlainTextEdit *>("message")->setPlainText("Second");
        QTRY_VERIFY(button->isEnabled());
        QTest::mouseClick(button, Qt::LeftButton);
        QTRY_COMPARE(b.git.run({"log", "-1", "--format=%s"}).out, QByteArray("Second\n"));
        QTRY_COMPARE(b.history->model()->rowCount(), 3);
        QVERIFY(b.w.findChild<QPlainTextEdit *>("message")->toPlainText().isEmpty());
        QCOMPARE(b.git.run({"show", "HEAD:f.txt"}).out, b.base().replace("line 2\n", "line two\n"));
    }
    void stageSelectedLines()
    {
        Bench b;
        b.edited();
        b.open();
        QTRY_COMPARE(b.groups(), 2);
        // The whole file is shown: line 1, -line 2, +line two, ...
        QCOMPARE(b.diff()->file().hunks.size(), 1);
        QCOMPARE(b.diff()->counts().changed, 1);
        QCOMPARE(b.diff()->counts().added, 1);
        b.diff()->selectRows(2, 2);
        QTest::keyClick(b.diff(), Qt::Key_Return);
        QTRY_COMPARE(b.index(), b.base().replace("line 2\n", "line 2\nline two\n"));
        // Then unstage it again from the staged side.
        QTRY_COMPARE(b.files->topLevelItemCount(), 2);
        b.files->setCurrentItem(b.files->topLevelItem(1)->child(0));
        QTRY_COMPARE(b.w.currentPage()->source().kind, FileSource::Index);
        QTRY_COMPARE(b.groups(), 1);
        b.click(0, false);
        QTRY_COMPARE(b.index(), b.base());
    }
    void discardAsksFirst()
    {
        Bench b;
        const QByteArray before = b.edited();
        auto disk = [&] { QFile f(b.dir.filePath("f.txt")); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        int asked = 0;
        bool answer = false;
        b.w.confirm = [&](const QString &, const QString &) { ++asked; return answer; };
        b.open();
        QTRY_COMPARE(b.groups(), 2);
        b.click(1, true);
        QTest::qWait(150);
        QCOMPARE(asked, 1);
        QCOMPARE(disk(), before);
        answer = true;
        b.click(1, true);
        QTRY_COMPARE(disk(), b.base().replace("line 2\n", "line two\n"));
        auto *undo = b.get<QPushButton>("undo");
        QTRY_VERIFY(undo->isVisible() && !b.w.isBusy());
        QTest::mouseClick(undo, Qt::LeftButton);
        QTRY_COMPARE(disk(), before);
    }
    void history()
    {
        Bench b;
        b.edited();
        b.git.run({"commit", "-qam", "Name the second line"});
        b.git.run({"checkout", "-qb", "feature/notes", "HEAD~1"});
        put(b.dir.filePath("notes.md"), "# Notes\n");
        b.git.run({"add", "."});
        b.git.run({"commit", "-qm", "Start the notes"});
        b.git.run({"checkout", "-q", "main"});
        b.git.run({"merge", "-q", "--no-ff", "-m", "Merge the notes", "feature/notes"});
        b.git.run({"tag", "v0.1"});
        b.open();
        QTRY_COMPARE(b.history->model()->rowCount(), 5);
        b.w.showPanel(MainWindow::History);
        auto *list = b.get<QTreeWidget>("commitFiles");
        b.history->setCurrentIndex(b.history->model()->index(1, 0));
        // A merge is compared with its first parent.
        QTRY_COMPARE(list->topLevelItemCount(), 1);
        QTRY_COMPARE(b.groups(), 1);
        QCOMPARE(b.diff()->mode(), DiffView::ReadOnly);
        QCOMPARE(list->topLevelItem(0)->text(0), QString("A   notes.md"));
        b.shot("history.png");
        b.history->setCurrentIndex(b.history->model()->index(4, 0)); // root commit
        QTRY_COMPARE(list->topLevelItem(0)->text(0), QString("A   f.txt"));
    }
    void longHistory()
    {
        Bench b;
        QByteArray in;
        const int n = 30000;
        for (int i = 1; i <= n; ++i) {
            const QByteArray t = QByteArray::number(1700000000 + i);
            in += "commit refs/heads/main\nmark :" + QByteArray::number(i) + "\ncommitter Sam Example <sam@example.invalid> "
                + t + " +0000\ndata 8\nChange.\n" + (i > 1 ? "from :" + QByteArray::number(i - 1) + "\n" : QByteArray()) + "\n";
        }
        QVERIFY(b.git.run({"fast-import", "--quiet"}, in).ok());
        const QByteArray root = QByteArray::fromHex(b.git.run({"rev-list", "--max-parents=0", "main"}).out.trimmed());
        b.open();
        auto *m = static_cast<CommitModel *>(b.history->model());
        QTRY_VERIFY(m->rowCount() > 900);
        QTest::qWait(300);
        QVERIFY2(m->rowCount() < 5000, "history should load in chunks");
        m->seek(root); // drains the paused pipe to the very end
        QTRY_COMPARE_WITH_TIMEOUT(m->rowCount(), n + 1, 20000);
        QTRY_COMPARE(b.history->currentIndex().row(), n);
    }
    void views()
    {
        Bench b;
        QByteArray src = "#include <vector>\n\n// Adds up the prices.\nint total(const std::vector<int> &prices)\n{\n    int sum = 0;\n"
                         "    for (int p : prices)\n        sum += p;\n    return sum;\n}\n\nint main()\n{\n    return total({1, 2, 3});\n}\n";
        b.write("src/total.cpp", src); b.commitAll("Add total");
        src.replace("    int sum = 0;\n", "    long sum = 0;\n    int count = 0;\n").replace("// Adds up the prices.\n", "").replace("{1, 2, 3}", "{1, 2, 3, 4}");
        b.write("src/total.cpp", src);
        b.open();
        QTRY_COMPARE(b.groups(), 3);
        const auto c = b.diff()->counts();
        QCOMPARE(c.added, 1); QCOMPARE(c.removed, 1); QCOMPARE(c.changed, 2);
        b.w.showPanel(MainWindow::Changes);
        b.shot("whole-file.png");
        b.w.currentPage()->setView(FilePage::Split);
        QTRY_COMPARE(b.diff()->shownAs(), DiffView::Split);
        QTRY_COMPARE(b.groups(), 3);
        b.shot("side-by-side.png");
        b.click(0, false); // stage only the removed comment, from this view
        QTRY_COMPARE(b.git.run({"diff", "--cached", "--numstat"}).out, QByteArray("0\t1\tsrc/total.cpp\n"));
        b.w.currentPage()->setView(FilePage::Hunks);
        QTRY_VERIFY(b.groups() >= 1);
        b.w.currentPage()->setView(FilePage::Blame);
        QTRY_COMPARE(b.w.currentPage()->blame()->lineCount(), int(src.count('\n')));
        QCOMPARE(b.w.currentPage()->blame()->commitAt(0).toLatin1(), b.git.run({"rev-parse", "HEAD"}).out.trimmed());
        QVERIFY(b.w.currentPage()->blame()->commitAt(4).startsWith("0000"));
    }
    void editAndSave()
    {
        Bench b;
        b.write("w.txt", "a\r\nnbsp\xc2\xa0here\r\nlast"); // no final newline
        b.write("mixed.txt", "a\r\nb\n");
        b.commitAll("x");
        b.open();
        auto *p = b.w.openFile({FileSource::Working, "w.txt", {}, {}}, FilePage::Edit, true);
        QVERIFY(!p->editor()->isReadOnly());
        QTest::keyClicks(p->editor(), "Z");
        QVERIFY(p->isDirty());
        QTest::keyClick(&b.w, Qt::Key_S, Qt::ControlModifier);
        QTRY_COMPARE(b.disk("w.txt"), QByteArray("Za\r\nnbsp\xc2\xa0here\r\nlast"));
        QVERIFY(!p->isDirty());
        // Changed elsewhere while being edited: ask, and keep it if refused.
        QTest::keyClicks(p->editor(), "Q");
        b.write("w.txt", "other\r\n");
        b.w.confirm = [](const QString &, const QString &) { return false; };
        QString error;
        QVERIFY(!p->save(&error));
        QCOMPARE(b.disk("w.txt"), QByteArray("other\r\n"));
        b.w.confirm = [](const QString &, const QString &) { return true; };
        QVERIFY(b.w.openFile({FileSource::Working, "mixed.txt", {}, {}}, FilePage::Edit, true)->editor()->isReadOnly());
    }
    // Titles in the timeline, newest first.
    static QStringList moments(const Bench &b)
    {
        QStringList t;
        for (const auto &p : checkpoint::parseList(b.git.run(checkpoint::listArgs()).out)) t << p.title;
        return t;
    }
    static QTreeWidgetItem *moment(const Bench &b, const QString &title)
    {
        for (QTreeWidgetItemIterator it(b.get<QTreeWidget>("saved")); *it; ++it)
            if ((*it)->text(0) == title) return *it;
        return nullptr;
    }
    void timeline()
    {
        Bench b;
        b.write("app/login.kt", "fun login() = true\n");
        b.write("app/cart.kt", "val items = 3\n");
        b.commitAll("Start");
        b.w.setAutoSave(true);
        b.w.setWatchInterval(120);
        b.open();
        QTRY_COMPARE(moments(b), QStringList{"At commit: Start"});
        // My own unfinished work, never saved by hand.
        b.write("app/cart.kt", "val items = 4\n");
        b.write("app/notes.txt", "mine\n");
        QTRY_COMPARE(moments(b).value(0), QString("cart.kt, notes.txt"));
        const auto head = b.git.run({"rev-parse", "HEAD"}).out;
        // Something else edits, deletes and adds files.
        b.write("app/login.kt", "broken\n");
        QFile::remove(b.dir.filePath("app/notes.txt"));
        b.write("app/generated/extra.kt", "junk\n");
        QTRY_COMPARE(moments(b).size(), 3);
        b.w.showPanel(MainWindow::Timeline);
        QTRY_VERIFY(moment(b, "cart.kt, notes.txt"));
        b.get<QTreeWidget>("saved")->setCurrentItem(moment(b, "cart.kt, notes.txt"));
        auto *changed = b.get<QTreeWidget>("savedFiles");
        QTRY_COMPARE(changed->topLevelItemCount(), 3);
        for (int i = 0; i < 3; ++i)
            if (changed->topLevelItem(i)->text(0).contains("login")) emit changed->itemClicked(changed->topLevelItem(i), 0);
        QTRY_COMPARE(b.groups(), 1);
        auto *back = b.get<QPushButton>("restoreAll");
        QTRY_VERIFY(back->isVisible() && back->isEnabled());
        QTest::qWait(400);
        b.shot("timeline.png");
        QTest::mouseClick(back, Qt::LeftButton);
        QTRY_COMPARE(b.disk("app/login.kt"), QByteArray("fun login() = true\n"));
        QTRY_COMPARE(b.disk("app/notes.txt"), QByteArray("mine\n"));
        QCOMPARE(b.disk("app/cart.kt"), QByteArray("val items = 4\n"));
        QVERIFY(!QFile::exists(b.dir.filePath("app/generated/extra.kt")));
        auto *undo = b.get<QPushButton>("undo");
        QTRY_VERIFY(undo->isVisible() && !b.w.isBusy());
        // The panel catches up: nothing differs from the chosen moment any more.
        QTRY_COMPARE_WITH_TIMEOUT(changed->topLevelItemCount(), 0, 20000);
        QTRY_VERIFY(!back->isVisible());
        QTRY_COMPARE(b.groups(), 0); // and neither does the open tab
        QTRY_VERIFY(moment(b, "Went back to: cart.kt, notes.txt"));
        QVERIFY(undo->isVisible());
        QTest::qWait(300);
        b.shot("timeline-undo.png");
        QTest::mouseClick(undo, Qt::LeftButton);
        QTRY_COMPARE(b.disk("app/login.kt"), QByteArray("broken\n"));
        QTRY_COMPARE(b.disk("app/generated/extra.kt"), QByteArray("junk\n"));
        QTRY_COMPARE(b.groups(), 1);
        QVERIFY(!QFile::exists(b.dir.filePath("app/notes.txt")));
        QCOMPARE(b.git.run({"rev-parse", "HEAD"}).out, head);
        QTRY_COMPARE(b.history->model()->rowCount(), 2); // the history stays clean
        // Quiet while nothing changes.
        QTest::qWait(500);
        const auto still = moments(b);
        QTest::qWait(700);
        QCOMPARE(moments(b), still);
    }
    // Clicks that land while something else is running must still happen.
    void timelineClicksAreKept()
    {
        Bench b;
        b.write("a", "1\n"); b.commitAll("Start");
        b.open();
        QTRY_VERIFY(!b.w.isBusy() && b.groups() < 1);
        for (int i = 0; i < 10; ++i) {
            const QByteArray now = QByteArray::number(i) + '\n';
            b.write("a", now);
            b.w.savePoint("step " + QString::number(i));
            QTest::qWait(i % 5 * 7); // land at different moments
            b.w.savePoint("again " + QString::number(i));
            QTRY_COMPARE_WITH_TIMEOUT(moments(b).size(), (i + 1) * 2, 10000);
        }
        const auto all = checkpoint::parseList(b.git.run(checkpoint::listArgs()).out);
        QCOMPARE(all.last().title, QString("step 0"));
        b.w.savePoint("busy");
        b.w.goBack(all.last().commit, "step 0"); // asked for while the first is running
        QTRY_COMPARE_WITH_TIMEOUT(b.disk("a"), QByteArray("0\n"), 10000);
    }
    void timelineLimits()
    {
        Bench b;
        b.write("a", "1\n"); b.commitAll("Start");
        b.write("movie.mov", QByteArray(21 * 1024 * 1024, 'x'));
        b.w.setAutoSave(true);
        b.w.setWatchInterval(100);
        b.open();
        auto *list = b.get<QTreeWidget>("saved");
        auto now = [&] { return list->topLevelItemCount() ? list->topLevelItem(0)->toolTip(0) : QString(); };
        QTRY_VERIFY2(now().contains("movie.mov is over 20 MB"), qPrintable(now()));
        QTest::qWait(400);
        QVERIFY(moments(b).isEmpty());
        QFile::remove(b.dir.filePath("movie.mov"));
        QTRY_COMPARE(moments(b).size(), 1);
        QTRY_COMPARE(now(), QString("Everything is saved"));
        // Turned off: nothing is saved until asked, and then it is kept.
        QTest::mouseClick(b.get<QCheckBox>("autoSave"), Qt::LeftButton);
        if (b.w.autoSave()) b.get<QCheckBox>("autoSave")->click(); // the box is on a hidden panel
        QVERIFY(!b.w.autoSave());
        b.write("a", "2\n");
        QTest::qWait(500);
        QCOMPARE(moments(b).size(), 1);
        b.get<QLineEdit>("savedName")->setText("Trying a new parser");
        b.get<QPushButton>("quickHere")->click();
        QTRY_COMPARE(moments(b).value(0), QString("Trying a new parser"));
    }
    void mergeFlow()
    {
        Bench b;
        const QByteArray base = b.base();
        b.diverge(base, QByteArray(base).replace("line 3\n", "ours 3\n").replace("line 15\n", "ours 15\n"),
                  QByteArray(base).replace("line 9\n", "").replace("line 15\n", "theirs 15\n").replace("line 25\n", "line 25\ntheirs new\n"));
        b.open();
        QTRY_COMPARE(b.get<QPushButton>("branch")->text(), QString("main"));
        b.w.mergeBranch("side");
        QTRY_COMPARE(b.files->topLevelItemCount(), 1);
        QTRY_VERIFY(b.files->topLevelItem(0)->text(0).startsWith("Conflicts"));
        auto *m = b.w.openMerge("f.txt");
        QVERIFY(m->isTextMerge());
        QCOMPARE(m->remaining(), 4);
        QCOMPARE(m->conflicts(), 1);
        QTest::qWait(50);
        b.shot("merge-start.png");
        QTest::mouseClick(m->findChild<QPushButton *>("autoMerge"), Qt::LeftButton);
        QCOMPARE(m->remaining(), 1);
        QTest::qWait(50);
        b.shot("merge-auto.png");
        QTest::keyClick(m->editor(), Qt::Key_Z, Qt::ControlModifier); // one step back
        QCOMPARE(m->remaining(), 4);
        QCOMPARE(m->result(), base);
        m->autoMerge();
        int conflict = 0;
        while (m->chunks()[conflict].c.kind != MergeChunk::Conflict) ++conflict;
        // Type above the conflict; it must still be replaced in the right place.
        m->editor()->moveCursor(QTextCursor::Start);
        QTest::keyClicks(m->editor(), "top");
        QTest::keyClick(m->editor(), Qt::Key_Return);
        QTest::qWait(20);
        m->ignore(conflict, MergePage::Ours);
        m->ignore(conflict, MergePage::Theirs);
        QCOMPARE(m->remaining(), 0);
        QTest::keyClick(m->editor(), Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(m->editor(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(m->remaining(), 1);
        m->accept(conflict, MergePage::Ours);
        m->accept(conflict, MergePage::Theirs); // both, in order
        const QByteArray want = "top\n" + QByteArray(base).replace("line 3\n", "ours 3\n").replace("line 9\n", "")
            .replace("line 15\n", "ours 15\ntheirs 15\n").replace("line 25\n", "line 25\ntheirs new\n");
        QCOMPARE(m->result(), want);
        QTest::mouseClick(m->findChild<QPushButton *>("finishMerge"), Qt::LeftButton);
        QTRY_COMPARE(b.index(), want);
        auto *go = b.get<QPushButton>("continue");
        QTRY_VERIFY(go->isVisible() && go->isEnabled());
        QTest::mouseClick(go, Qt::LeftButton);
        QTRY_COMPARE(b.git.run({"rev-list", "--parents", "-1", "HEAD"}).out.count(' '), 2);
        QTRY_VERIFY(!go->isVisible());
        QCOMPARE(b.disk("f.txt"), want);
    }
    void mergeRandom()
    {
        QRandomGenerator g(44);
        int merged = 0;
        for (int i = 0; i < 25; ++i) {
            Bench b;
            QByteArray base;
            for (int k = 0, n = g.bounded(14); k < n; ++k) base += "row " + QByteArray::number(k) + '\n';
            auto edit = [&](const QByteArray &tag) {
                QByteArray r;
                for (const QByteArray &l : base.split('\n')) {
                    const int k = g.bounded(5);
                    if (k == 1) r += "new " + tag + '\n';
                    if (k != 0 && !l.isEmpty()) r += (k == 2 ? tag + ' ' + l : l) + '\n';
                }
                if (!r.isEmpty() && g.bounded(3) == 0) r.chop(1);
                return r;
            };
            const QByteArray ours = edit("o") , theirs = edit("t");
            if (ours == base || theirs == base || ours == theirs) continue;
            b.diverge(base, ours, theirs);
            if (b.git.run({"merge", "side"}).ok()) continue;
            b.open();
            auto text = [](const QByteArray &d) { return QString::fromUtf8(d.endsWith('\n') ? d.chopped(1) : d); };
            auto *m = b.w.openMerge("f.txt");
            QVERIFY(m->isTextMerge());
            const QByteArray start = m->result();
            m->takeAll(MergePage::Ours);
            QCOMPARE(text(m->result()), text(ours));
            QTest::keyClick(m->editor(), Qt::Key_Z, Qt::ControlModifier);
            QCOMPARE(m->result(), start);
            m->takeAll(MergePage::Theirs);
            QCOMPARE(text(m->result()), text(theirs));
            ++merged;
        }
        QVERIFY2(merged >= 8, qPrintable(QString::number(merged)));
    }
    void mergeDeleted()
    {
        Bench b;
        b.write("keep", "1\n"); b.write("f.txt", "1\n"); b.commitAll("Base");
        b.git.run({"checkout", "-qb", "side"});
        b.git.run({"rm", "-q", "f.txt"}); b.commitAll("Delete");
        b.git.run({"checkout", "-q", "main"});
        b.write("f.txt", "2\n"); b.commitAll("Edit");
        b.git.run({"merge", "side"});
        b.open();
        auto *m = b.w.openMerge("f.txt");
        QVERIFY(!m->isTextMerge());
        QTRY_VERIFY(!b.w.isBusy());
        QTest::mouseClick(m->findChild<QPushButton *>("keepTheirs"), Qt::LeftButton);
        QTRY_VERIFY(!QFile::exists(b.dir.filePath("f.txt")));
        QTRY_VERIFY(b.get<QPushButton>("continue")->isEnabled());
    }
    void plainFolder()
    {
        Bench b;
        QTemporaryDir plain;
        put(plain.filePath("a.txt"), "hello\n");
        auto *notice = b.get<QLabel>("noticeText");
        auto *offer = b.get<QPushButton>("offer");
        b.w.pickFolder = [] { return QString(); }; // cancelled, with nothing open
        b.w.chooseRepository();
        QVERIFY(notice->text().isEmpty() && !b.w.hasRepository());
        b.w.pickFolder = [&] { return plain.path(); };
        b.w.chooseRepository();
        QVERIFY(notice->text().contains("not a Git repository yet") && !offer->isHidden() && !b.w.hasRepository());
        QVERIFY(!QFile::exists(plain.filePath(".git"))); // nothing happens without the click
        b.open();
        QTRY_COMPARE(b.get<QPushButton>("branch")->text(), QString("No commits yet"));
        b.w.chooseRepository();
        QVERIFY(b.w.windowTitle().startsWith(QDir(b.dir.path()).dirName())); // the open one stays
        b.w.pickFolder = [] { return QString(); };
        b.w.chooseRepository(); // cancelled, with one open
        QVERIFY(b.w.hasRepository());
        b.w.openOrOffer(plain.path());
        offer->click();
        QVERIFY(QFile::exists(plain.filePath(".git")) && b.w.windowTitle().startsWith(QDir(plain.path()).dirName()));
        QVERIFY(offer->isHidden());
        b.w.openOrOffer(plain.filePath("missing"));
        QVERIFY(notice->text().startsWith("There is no folder") && offer->isHidden());
    }
    void switchingKeepsSaving()
    {
        // Changing repository in the middle of a look must not end the looking.
        Bench b;
        b.write("a", "1\n"); b.commitAll("One");
        QTemporaryDir second;
        Git g(second.path());
        g.run({"init", "-q", "-b", "main"});
        put(second.filePath("x"), "1\n");
        b.open();
        b.w.setAutoSave(true);
        QSignalSpy busy(b.w.findChild<QTimer *>("watch"), &QTimer::timeout);
        b.w.setWatchInterval(30);
        QVERIFY(busy.wait());
        QVERIFY(b.w.openRepository(second.path())); // a look has just started
        b.w.setWatchInterval(30);
        QTRY_VERIFY(QFile::exists(second.filePath(".git/refs/worktree/tern")));
    }
    void closeMergeWhileFinishing()
    {
        Bench b;
        b.diverge("a\nb\nc\n", "a\nOURS\nc\n", "a\nTHEIRS\nc\n");
        b.git.run({"merge", "side"});
        b.open();
        QTRY_COMPARE(b.w.isBusy(), false);
        QPointer<MergePage> m = b.w.openMerge("f.txt");
        m->takeAll(MergePage::Ours);
        b.get<QPushButton>("finishMerge")->click();
        QVERIFY(b.w.isBusy());
        auto *tabs = b.w.findChild<QTabWidget *>();
        emit tabs->tabCloseRequested(tabs->indexOf(m));
        QCoreApplication::sendPostedEvents(m, QEvent::DeferredDelete);
        QVERIFY(!m);
        QTRY_VERIFY(!b.w.isBusy());
        QVERIFY(b.git.run({"ls-files", "-u"}).out.isEmpty());
    }
    void updateParts()
    {
        QVERIFY(Updater::isNewer("0.10.0", "0.9.9") && Updater::isNewer("1.0", "0.9"));
        QVERIFY(!Updater::isNewer("0.2.0", "0.2") && !Updater::isNewer("0.1.9", "0.2.0") && !Updater::isNewer("", "0.1"));
        const QByteArray hash(64, 'A');
        const QByteArray sums = QByteArray(64, 'b') + "  other.zip\n" + hash + "  x.deb\r\nshort  y\n";
        QCOMPARE(Updater::checksumFor(sums, "x.deb"), hash.toLower());
        QVERIFY(Updater::checksumFor(sums, "y").isEmpty() && Updater::checksumFor(sums, "z").isEmpty());
        QVERIFY(Updater::parseRelease("<html>", "x").version.isEmpty());
    }
    void updateFiles()
    {
        QTemporaryDir from, to;
        auto read = [](const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>"); };
        QVERIFY(!Updater::replaceFiles(from.path(), to.path()).isEmpty()); // not a copy of Tern
        for (const auto *d : {&from, &to}) QDir(d->path()).mkpath("platforms");
        put(from.filePath("Tern.exe"), "new"); put(from.filePath("same.dll"), "same"); put(from.filePath("platforms/added.dll"), "added");
        put(to.filePath("Tern.exe"), "old"); put(to.filePath("same.dll"), "same"); put(to.filePath("mine.txt"), "keep");
        QCOMPARE(Updater::replaceFiles(from.path(), to.path()), QString());
        QCOMPARE(read(to.filePath("Tern.exe")), QByteArray("new"));
        QCOMPARE(read(to.filePath("platforms/added.dll")), QByteArray("added"));
        QCOMPARE(read(to.filePath("mine.txt")), QByteArray("keep"));
        QVERIFY(QFile::exists(to.filePath("Tern.exe.tern-old")) && !QFile::exists(to.filePath("same.dll.tern-old")));
        Updater::removeLeftovers(to.path());
        QVERIFY(!QFile::exists(to.filePath("Tern.exe.tern-old")));
        // A folder where a file should go makes it fail halfway: all goes back.
        put(from.filePath("Tern.exe"), "newer"); put(from.filePath("zz.dll"), "z");
        QDir(to.path()).mkpath("zz.dll/inside");
        put(to.filePath("zz.dll/inside/f"), "x");
        QDir(to.path()).mkpath("zz.dll.tern-old/x");
        put(to.filePath("zz.dll.tern-old/x/f"), "x");
        QVERIFY(Updater::replaceFiles(from.path(), to.path()).contains("still in place"));
        QCOMPARE(read(to.filePath("Tern.exe")), QByteArray("new"));
    }
    void updateFlow()
    {
        Bench b;
        QTemporaryDir site;
        auto *notice = b.get<QLabel>("noticeText");
        auto *offer = b.get<QPushButton>("offer");
        auto publish = [&](const QByteArray &version, const QByteArray &sum) {
            const QByteArray url = QUrl::fromLocalFile(site.path()).toEncoded(), name = Updater::assetName().toUtf8();
            put(site.filePath(name), "package");
            put(site.filePath("SHA256SUMS.txt"), sum + "  " + name + '\n');
            put(site.filePath("latest"), "{\"tag_name\":\"v" + version + "\",\"assets\":[{\"name\":\"" + name + "\",\"browser_download_url\":\"" + url + '/' + name
                + "\"},{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"" + url + "/SHA256SUMS.txt\"}]}");
        };
        QCoreApplication::setApplicationVersion("0.2.0");
        auto *u = new Updater(nullptr, QUrl::fromLocalFile(site.filePath("latest")));
        b.w.setUpdater(u);
        b.w.checkForUpdates();
        QTRY_VERIFY(notice->text().startsWith("Could not reach"));
        publish("0.2.0", "x");
        b.w.checkForUpdates();
        QTRY_VERIFY(notice->text().startsWith("You have the newest"));
        publish("0.3.0", QByteArray(64, '0'));
        b.w.checkForUpdates();
        QTRY_VERIFY(notice->text().startsWith("Tern 0.3.0 is available") && !offer->isHidden());
        QCOMPARE(offer->text(), QString("Open the download page")); // a build folder never replaces itself
        u->install(); // a download that does not match its checksum is never installed
        QTRY_VERIFY(notice->text().contains("damaged"));
        QVERIFY(!u->isBusy());
    }
    void branchesAndRemote()
    {
        Bench b;
        QTemporaryDir remote, other;
        Git(remote.path()).run({"init", "-q", "--bare", "-b", "main"});
        b.write("a", "1\n"); b.commitAll("One");
        b.git.run({"remote", "add", "origin", remote.path()});
        b.open();
        auto *branch = b.get<QPushButton>("branch");
        QTRY_COMPARE(branch->text(), QString("main"));
        b.w.push();
        QTRY_VERIFY(!Git(remote.path()).run({"rev-parse", "main"}).out.isEmpty() && !b.w.isBusy());
        QCOMPARE(b.git.run({"rev-parse", "--abbrev-ref", "@{u}"}).out, QByteArray("origin/main\n"));
        // Someone else pushes.
        Git o(other.path());
        QVERIFY(o.run({"clone", "-q", remote.path(), "."}).ok());
        put(other.filePath("b"), "2\n");
        o.run({"add", "."});
        QVERIFY(o.run({"-c", "user.name=O", "-c", "user.email=o@example.invalid", "commit", "-qm", "Two"}).ok());
        QVERIFY(o.run({"push", "-q"}).ok());
        b.w.fetch();
        QTRY_COMPARE(branch->text(), QString("main   behind 1"));
        b.w.pull();
        QTRY_COMPARE(b.disk("b"), QByteArray("2\n"));
        QTRY_VERIFY(!b.w.isBusy());
        b.git.run({"branch", "topic", "HEAD~1"});
        b.w.checkout("topic", false);
        QTRY_COMPARE(branch->text(), QString("topic"));
        QVERIFY(!QFile::exists(b.dir.filePath("b")));
        // Unsaved edits are written before a branch action, then rebase.
        b.write("c", "3\n"); b.commitAll("Three");
        QTRY_VERIFY(!b.w.isBusy());
        b.w.rebaseOnto("main");
        QTRY_COMPARE(b.git.run({"rev-list", "--count", "HEAD"}).out, QByteArray("3\n"));
        // Stash, including new files.
        QTRY_VERIFY(!b.w.isBusy());
        b.write("d", "4\n");
        b.w.ask = [](const QString &, const QString &) { return QString("later"); };
        b.w.stashAll();
        QTRY_VERIFY2(!QFile::exists(b.dir.filePath("d")), qPrintable("Tern said: " + b.get<QLabel>("noticeText")->text()));
        auto *saved = b.get<QTreeWidget>("saved");
        QTRY_VERIFY(saved->topLevelItemCount() == 2 && saved->topLevelItem(1)->text(0) == "Stashes" && saved->topLevelItem(1)->childCount() == 1);
    }
    void searchHistory()
    {
        Bench b;
        b.write("a", "1\n"); b.commitAll("Add login");
        b.write("b", "needle\n"); b.commitAll("Add cart");
        b.write("a", "2\n"); b.commitAll("Fix login");
        b.open();
        QTRY_COMPARE(b.history->model()->rowCount(), 4);
        auto *box = b.get<QLineEdit>("search");
        auto find = [&](const QString &q) { box->setText(q); emit box->returnPressed(); };
        find("LOGIN");
        QTRY_COMPARE(b.history->model()->rowCount(), 3);
        find("code:needle");
        QTRY_COMPARE(b.history->model()->rowCount(), 2);
        find("file:a");
        QTRY_COMPARE(b.history->model()->rowCount(), 3);
        find("author:nobody");
        QTRY_COMPARE(b.history->model()->rowCount(), 1);
        box->clear();
        QTRY_COMPARE(b.history->model()->rowCount(), 4);
        QVERIFY(QuickOpen::score("src/main.cpp", "main") < QuickOpen::score("domain/x.cpp", "main"));
        QCOMPARE(QuickOpen::score("abc", "z"), -1);
    }
    void help()
    {
        Bench b;
        b.edited();
        b.open();
        QTRY_COMPARE(b.groups(), 2);
        for (const QWidget *top : QApplication::topLevelWidgets())
            QVERIFY2(top == &b.w || !top->testAttribute(Qt::WA_WState_Created) || top->windowType() == Qt::Popup, top->metaObject()->className());
        QCOMPARE(QApplication::activeWindow(), &b.w); // opening a file kept the focus here
        QTest::keyClick(&b.w, Qt::Key_F1);
        auto *h = b.w.findChild<HelpPage *>();
        QVERIFY(h);
        QCOMPARE(b.w.showHelp(), h); // reused, not opened twice
        auto *list = b.get<QListWidget>("helpTopics");
        auto *text = b.get<QTextBrowser>("helpText");
        for (int i = 0; i < h->topics().size(); ++i) {
            h->showTopic(i);
            QVERIFY(text->toPlainText().size() > 200);
            QVERIFY2(!text->toPlainText().contains(QRegularExpression("%\\d")), qPrintable(h->topics()[i].title));
        }
        QVERIFY(text->toPlainText().contains("save point")); // the shortcut list
        auto *box = b.get<QLineEdit>("helpSearch");
        box->setText("conflict arrow");
        QCOMPARE(list->currentItem()->text(), QString("Merging and conflicts"));
        b.shot("help-merge.png");
        box->setText("zzzz");
        QVERIFY(text->toPlainText().contains("Nothing found"));
        box->clear();
        h->showTopic(1);
        b.shot("help.png");
        QTest::keyClick(&b.w, Qt::Key_W, Qt::ControlModifier);
        QTRY_COMPARE(b.groups(), 2); // back to the file
    }
};
QTEST_MAIN(TestUi)
#include "test_ui.moc"
