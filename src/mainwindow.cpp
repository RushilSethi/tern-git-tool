#include "mainwindow.h"
#include "icons.h"
#include "theme.h"
#include "timelinedelegate.h"
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QScrollBar>
#include <QSplitter>
#include <QTabBar>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

enum { PathRole = Qt::UserRole, GroupRole, HashRole, KindRole, NameRole };
enum Group { NoGroup, Conflicts, UnstagedFiles, StagedFiles, CommitFiles, RangeFiles };
enum RefKind { NoRef, Local, Remote, Tag, SavePoint, Stash };
static constexpr qint64 kBigFile = 20 * 1024 * 1024, kBigTotal = 100 * 1024 * 1024;

static QString text(const QByteArray &b) { return QString::fromUtf8(b).trimmed(); }

static QVBoxLayout *column(QWidget *w, int margin = 0, int spacing = 0)
{
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(margin, margin, margin, margin);
    v->setSpacing(spacing);
    return v;
}

static QTreeWidget *flatTree(const char *name)
{
    auto *t = new QTreeWidget;
    t->setObjectName(name);
    t->setHeaderHidden(true);
    t->setRootIsDecorated(false);
    t->setUniformRowHeights(true);
    t->setContextMenuPolicy(Qt::CustomContextMenu);
    return t;
}

static QTreeWidgetItem *heading(QTreeWidget *t, const QString &name)
{
    auto *g = new QTreeWidgetItem(t, {name});
    g->setFlags(Qt::ItemIsEnabled);
    g->setForeground(0, theme::muted);
    return g;
}

static QColor letterColor(char c)
{
    return c == 'D' || c == 'U' ? theme::delFg : c == 'A' || c == '?' ? theme::addFg : theme::amber;
}

static void fillNameStatus(QTreeWidget *t, const QByteArray &z, Group group)
{
    const auto f = z.split('\0');
    for (qsizetype i = 0; i + 1 < f.size(); i += 2) {
        const QString path = QString::fromUtf8(f[i + 1]);
        const QByteArray letter = f[i].trimmed();
        auto *item = new QTreeWidgetItem(t, {QString::fromLatin1(letter) + "   " + path});
        item->setData(0, PathRole, path);
        item->setData(0, GroupRole, group);
        item->setToolTip(0, path);
        item->setForeground(0, letterColor(letter.isEmpty() ? 'M' : letter[0]));
    }
}

MainWindow::MainWindow()
{
    resize(1320, 840);
    setWindowTitle("Tern");
    confirm = [this](const QString &q, const QString &button) {
        QMessageBox box(QMessageBox::Warning, "Tern", q, QMessageBox::Cancel, this);
        box.setTextFormat(Qt::PlainText);
        auto *yes = box.addButton(button, QMessageBox::DestructiveRole);
        box.setDefaultButton(QMessageBox::Cancel);
        box.exec();
        return box.clickedButton() == yes;
    };
    ask = [this](const QString &title, const QString &label) {
        bool ok = false;
        const QString s = QInputDialog::getText(this, title, label, QLineEdit::Normal, {}, &ok);
        return ok ? s.trimmed() : QString();
    };
    pickFolder = [this] {
        QFileDialog::Options how = QFileDialog::ShowDirsOnly;
#ifdef Q_OS_LINUX
        // The desktop's own dialog runs a second toolkit (GTK) inside Tern,
        // where a fault in it, or in its settings, takes Tern down too.
        how |= QFileDialog::DontUseNativeDialog;
#endif
        return QFileDialog::getExistingDirectory(this, tr("Open repository"), m_git ? QFileInfo(m_git->workDir()).path() : QDir::homePath(), how);
    };
    m_watch = new QTimer(this);
    m_watch->setObjectName("watch");
    m_watch->setSingleShot(true);
    connect(m_watch, &QTimer::timeout, this, &MainWindow::look);
    buildTop();
    buildPanels();
    setUpdater(new Updater);

    auto *middle = new QWidget;
    auto *v = column(middle);
    m_operationBar = new QWidget;
    m_operationBar->setObjectName("operation");
    auto *oh = new QHBoxLayout(m_operationBar);
    m_operationText = new QLabel;
    oh->addWidget(m_operationText, 1);
    m_continue = new QPushButton(tr("Continue"));
    m_continue->setObjectName("continue");
    m_skip = new QPushButton(tr("Skip this commit"));
    m_abort = new QPushButton(tr("Abort…"));
    m_abort->setObjectName("abort");
    for (auto *b : {m_continue, m_skip, m_abort}) oh->addWidget(b);
    connect(m_continue, &QPushButton::clicked, this, [this] { act({operation(), "--continue"}); });
    connect(m_skip, &QPushButton::clicked, this, [this] { act({operation(), "--skip"}); });
    connect(m_abort, &QPushButton::clicked, this, [this] {
        if (confirm(tr("Abort this %1? Your files go back to how they were before it started, and conflicts you have resolved are lost.").arg(operation()), tr("Abort")))
            act({operation(), "--abort"});
    });
    m_operationBar->hide();
    m_noticeBar = new QWidget;
    m_noticeBar->setObjectName("noticeBar");
    auto *nh = new QHBoxLayout(m_noticeBar);
    m_notice = new QLabel;
    m_notice->setObjectName("noticeText");
    m_notice->setTextFormat(Qt::PlainText);
    m_notice->setWordWrap(true);
    m_notice->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *hide = new QPushButton(tr("Dismiss"));
    connect(hide, &QPushButton::clicked, this, [this] { fail({}); });
    m_undo = new QPushButton(tr("Undo"));
    m_undo->setObjectName("undo");
    connect(m_undo, &QPushButton::clicked, this, &MainWindow::undo);
    nh->addWidget(m_notice, 1);
    m_offer = new QPushButton;
    m_offer->setObjectName("offer");
    connect(m_offer, &QPushButton::clicked, this, [this] {
        const Then run = m_offerRun;
        fail({});
        if (run) run();
    });
    nh->addWidget(m_undo, 0, Qt::AlignTop);
    nh->addWidget(m_offer, 0, Qt::AlignTop);
    nh->addWidget(hide, 0, Qt::AlignTop);
    m_noticeBar->hide();
    m_tabs = new QTabWidget;
    m_tabs->setDocumentMode(true);
    m_tabs->tabBar()->setDrawBase(false); // a white line in the Fusion style
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this] {
        if (auto *p = currentPage()) p->reload();
    });
    v->addWidget(m_operationBar);
    v->addWidget(m_noticeBar);
    v->addWidget(m_tabs, 1);

    auto *split = new QSplitter;
    split->addWidget(m_panels);
    split->addWidget(middle);
    split->setSizes({330, 940});
    split->setStretchFactor(1, 1);
    split->setCollapsible(1, false);

    auto *body = new QWidget;
    auto *h = new QHBoxLayout(body);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    auto *strip = new QWidget;
    strip->setObjectName("strip");
    auto *sv = column(strip, 4, 4);
    m_strip = new QButtonGroup(this);
    const QString names[] = {tr("Files"), tr("Changes"), tr("History"), tr("Timeline")};
    int wide = 62;
    for (int i = 0; i < 4; ++i) {
        auto *b = new QToolButton;
        b->setText(names[i]);
        b->setIcon(stripIcon(i));
        b->setIconSize({24, 24});
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setCheckable(true);
        // Fonts differ by system, and a fixed width cuts the names short on some.
        wide = std::max(wide, b->fontMetrics().horizontalAdvance(names[i]) + 14);
        m_strip->addButton(b, i);
        sv->addWidget(b);
        command(tr("Show %1").arg(names[i]), {QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_1 + i))}, [this, i] { showPanel(Panel(i)); });
    }
    for (auto *b : m_strip->buttons()) b->setFixedWidth(wide);
    sv->addStretch();
    connect(m_strip, &QButtonGroup::idClicked, this, [this](int i) { showPanel(Panel(i)); });
    h->addWidget(strip);
    h->addWidget(split, 1);
    setCentralWidget(body);
    showPanel(Files);
    updateButtons();
}

MainWindow::~MainWindow()
{
    if (m_thread)
        m_thread->wait();
}

QAction *MainWindow::command(const QString &name, const QList<QKeySequence> &keys, Then run)
{
    auto *a = new QAction(name, this);
    a->setShortcuts(keys);
    addAction(a);
    connect(a, &QAction::triggered, this, run);
    m_commands.append(a);
    return a;
}

void MainWindow::buildTop()
{
    auto *bar = addToolBar(tr("Main"));
    bar->setMovable(false);
    bar->setContextMenuPolicy(Qt::PreventContextMenu);
    auto button = [&](const QString &name, const char *id, auto fn) {
        auto *b = new QPushButton(name);
        b->setObjectName(id);
        connect(b, &QPushButton::clicked, this, fn);
        m_stopAction = bar->addWidget(b); // the last one added; see below
        return b;
    };
    auto *open = command(tr("Open repository…"), {QKeySequence::Open}, [this] {
        chooseRepository();
    });
    button(tr("Open…"), "open", [open] { open->trigger(); });
    m_repo = new QLabel;
    m_repo->setObjectName("title");
    bar->addWidget(m_repo);
    m_branchButton = button(tr("No branch"), "branch", [this] {
        m_refsFilter->clear();
        m_refsPopup->move(m_branchButton->mapToGlobal(QPoint(0, m_branchButton->height() + 4)));
        m_refsPopup->show();
        m_refsFilter->setFocus();
    });
    auto *space = new QWidget;
    space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(space);
    m_stop = button(tr("Stop"), "stop", [this] { if (m_process) m_process->terminate(); });
    QAction *stop = m_stopAction;
    button(tr("Fetch"), "fetch", [this] { fetch(); });
    m_pull = button(tr("Pull"), "pull", [this] { pull(); });
    m_push = button(tr("Push"), "push", [this] { push(); });
    m_quick = button(tr("Save point"), "quick", [this] { savePoint(); });
    button(tr("Help"), "help", [this] { showHelp(); });
    m_stopAction = stop;
    m_quick->setToolTip(tr("Keep a copy of every file as it is now, without touching your branch"));

    m_refsPopup = new QWidget(this, Qt::Popup);
    m_refsPopup->resize(380, 460);
    auto *v = column(m_refsPopup, 8, 6);
    m_refsFilter = new QLineEdit;
    m_refsFilter->setPlaceholderText(tr("Find a branch or tag"));
    v->addWidget(m_refsFilter);
    m_refs = new QTreeWidget;
    m_refs->setObjectName("refs");
    m_refs->setHeaderHidden(true);
    v->addWidget(m_refs, 1);
    auto *create = new QPushButton(tr("New branch…"));
    v->addWidget(create);
    connect(create, &QPushButton::clicked, this, [this] { m_refsPopup->hide(); newBranch({}); });
    connect(m_refsFilter, &QLineEdit::textChanged, this, [this](const QString &q) {
        for (int g = 0; g < m_refs->topLevelItemCount(); ++g) {
            auto *group = m_refs->topLevelItem(g);
            bool any = false;
            for (int i = 0; i < group->childCount(); ++i) {
                const bool hit = group->child(i)->data(0, NameRole).toString().contains(q, Qt::CaseInsensitive);
                group->child(i)->setHidden(!hit);
                any |= hit;
            }
            group->setHidden(!any);
            if (!q.isEmpty()) group->setExpanded(true);
        }
    });
    connect(m_refs, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i) {
        if (i->parent()) branchMenu(i, QCursor::pos());
    });

    command(tr("Help"), {QKeySequence(Qt::Key_F1)}, [this] { showHelp(); });
    command(tr("Check for updates…"), {}, [this] { checkForUpdates(); });
    command(tr("Refresh"), {QKeySequence(Qt::Key_F5), QKeySequence(Qt::CTRL | Qt::Key_R)}, [this] { refresh(); });
    command(tr("Go to file…"), {QKeySequence(Qt::CTRL | Qt::Key_P)}, [this] { quickOpenFile(); });
    command(tr("All commands…"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P)}, [this] { commandPalette(); });
    command(tr("Make a save point"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S)}, [this] { savePoint(); });
    command(tr("Undo the last Tern action"), {}, [this] { undo(); });
    command(tr("Save file"), {QKeySequence::Save}, [this] { saveAll(); refresh(); });
    command(tr("Close tab"), {QKeySequence(Qt::CTRL | Qt::Key_W)}, // the standard key differs by platform
            [this] { if (m_tabs->count()) closeTab(m_tabs->currentIndex()); });
    command(tr("Commit staged changes"), {QKeySequence(Qt::CTRL | Qt::Key_Return)}, [this] { commit(); });
    command(tr("Next change"), {QKeySequence(Qt::Key_F7)}, [this] {
        if (auto *p = currentPage()) p->diff()->step(1);
        else if (auto *m = qobject_cast<MergePage *>(m_tabs->currentWidget())) m->step(1);
    });
    command(tr("Previous change"), {QKeySequence(Qt::SHIFT | Qt::Key_F7)}, [this] {
        if (auto *p = currentPage()) p->diff()->step(-1);
        else if (auto *m = qobject_cast<MergePage *>(m_tabs->currentWidget())) m->step(-1);
    });
    command(tr("Search history"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F)}, [this] { showPanel(History); m_search->setFocus(); });
    command(tr("Fetch"), {}, [this] { fetch(); });
    command(tr("Pull"), {}, [this] { pull(); });
    command(tr("Push"), {}, [this] { push(); });
    command(tr("Push tags"), {}, [this] { act({"push", "--tags"}, {}, [this] { say(tr("Tags pushed")); }, tr("Pushing tags")); });
    command(tr("New branch…"), {}, [this] { newBranch({}); });
    command(tr("Stash all changes…"), {}, [this] { stashAll(); });
    command(tr("Stage everything"), {}, [this] { act({"add", "-A"}); });
    command(tr("Unstage everything"), {}, [this] { act({"reset", "-q"}); });
}

void MainWindow::buildPanels()
{
    m_panels = new QStackedWidget;
    m_panels->setMinimumWidth(220);

    m_tree = new FileTree;
    m_tree->setObjectName("tree");
    m_panels->addWidget(m_tree);
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i) { openItem(i, false); });
    connect(m_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *i) { openItem(i, true); });

    // Changes
    auto *changes = new QWidget;
    auto *cv = column(changes);
    m_changes = flatTree("files");
    cv->addWidget(m_changes, 1);
    auto *box = new QWidget;
    auto *bv = column(box, 8, 6);
    m_message = new QPlainTextEdit;
    m_message->setObjectName("message");
    m_message->setPlaceholderText(tr("Commit message"));
    m_message->setMaximumHeight(90);
    m_message->setTabChangesFocus(true);
    bv->addWidget(m_message);
    m_amend = new QCheckBox(tr("Amend last commit"));
    bv->addWidget(m_amend);
    auto *row = new QHBoxLayout;
    m_stageAll = new QPushButton(tr("Stage all"));
    m_stageAll->setObjectName("stageAll");
    m_commit = new QPushButton(tr("Commit"));
    m_commit->setObjectName("commit");
    row->addWidget(m_stageAll);
    row->addStretch();
    row->addWidget(m_commit);
    bv->addLayout(row);
    cv->addWidget(box);
    m_panels->addWidget(changes);
    connect(m_changes, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *i) { openItem(i, false); });
    connect(m_changes, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i) { openItem(i, false); });
    connect(m_changes, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *i) {
        const QString path = i->data(0, PathRole).toString();
        if (i->data(0, GroupRole).toInt() == UnstagedFiles) act({"add", "-A", "--", path});
        else if (i->data(0, GroupRole).toInt() == StagedFiles) act({"reset", "-q", "--", path});
    });
    connect(m_changes, &QWidget::customContextMenuRequested, this, &MainWindow::changesMenu);
    connect(m_stageAll, &QPushButton::clicked, this, [this] { act({"add", "-A"}); });
    connect(m_message, &QPlainTextEdit::textChanged, this, &MainWindow::updateButtons);
    connect(m_commit, &QPushButton::clicked, this, &MainWindow::commit);
    connect(m_amend, &QCheckBox::toggled, this, [this](bool on) {
        updateButtons();
        if (on && m_git && m_message->toPlainText().trimmed().isEmpty())
            m_git->start({"log", "-1", "--format=%B"}, [this](const GitResult &r) {
                if (r.ok() && m_amend->isChecked() && m_message->toPlainText().trimmed().isEmpty())
                    m_message->setPlainText(text(r.out));
            });
    });

    // History
    auto *history = new QWidget;
    auto *hv = column(history);
    m_search = new QLineEdit;
    m_search->setObjectName("search");
    m_search->setClearButtonEnabled(true);
    m_search->setPlaceholderText(tr("Search: words, author:name, code:text, file:path"));
    m_search->setToolTip(tr("Press Enter to search. Clear the box to see everything again."));
    hv->addWidget(m_search);
    auto *hs = new QSplitter(Qt::Vertical);
    m_history = new CommitModel(this);
    m_historyView = new QListView;
    m_historyView->setObjectName("history");
    m_historyView->setModel(m_history);
    m_historyView->setItemDelegate(new CommitDelegate(m_historyView));
    m_historyView->setUniformItemSizes(true);
    m_historyView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_historyView->setContextMenuPolicy(Qt::CustomContextMenu);
    hs->addWidget(m_historyView);
    auto *details = new QWidget;
    auto *dv = column(details);
    m_commitInfo = new QLabel;
    m_commitInfo->setTextFormat(Qt::PlainText);
    m_commitInfo->setWordWrap(true);
    m_commitInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_commitInfo->setContentsMargins(10, 8, 10, 8);
    dv->addWidget(m_commitInfo);
    m_commitFiles = flatTree("commitFiles");
    dv->addWidget(m_commitFiles, 1);
    hs->addWidget(details);
    hs->setSizes({480, 260});
    hv->addWidget(hs, 1);
    m_panels->addWidget(history);
    auto search = [this] {
        const QString q = m_search->text().trimmed();
        QStringList f;
        if (q.startsWith("author:")) f = {"-i", "--fixed-strings", "--author=" + q.mid(7).trimmed()};
        else if (q.startsWith("code:")) f = {"-S" + q.mid(5).trimmed()};
        else if (q.startsWith("file:")) f = {"--follow", "--", q.mid(5).trimmed()};
        else if (!q.isEmpty()) f = {"-i", "--fixed-strings", "--grep=" + q};
        if (f == m_historyFilter)
            return;
        m_historyFilter = f;
        loadHistory();
    };
    connect(m_search, &QLineEdit::returnPressed, this, search);
    connect(m_search, &QLineEdit::textChanged, this, [search](const QString &s) { if (s.isEmpty()) search(); });
    connect(m_historyView->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex &i) {
        const Commit *c = m_history->commit(i.row());
        if (c)
            showCommit(QString::fromLatin1(c->hash.toHex()));
    });
    connect(m_historyView, &QListView::clicked, this, [this](const QModelIndex &i) { if (i.row() == 0) showPanel(Changes); });
    connect(m_historyView, &QWidget::customContextMenuRequested, this, &MainWindow::commitMenu);
    connect(m_history, &CommitModel::found, this, [this](int r) {
        m_historyView->setCurrentIndex(m_history->index(r));
        m_historyView->scrollTo(m_history->index(r), QAbstractItemView::PositionAtCenter);
    });
    connect(m_commitFiles, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i) { openItem(i, false); });

    // Timeline: save points and stashes
    auto *saved = new QWidget;
    auto *sv = column(saved);
    auto *top = new QWidget;
    auto *tv = column(top, 8, 6);
    m_savedName = new QLineEdit;
    m_savedName->setObjectName("savedName");
    m_savedName->setPlaceholderText(tr("What are you about to try? (optional)"));
    auto *make = new QPushButton(tr("Make a save point"));
    make->setObjectName("quickHere");
    tv->addWidget(m_savedName);
    tv->addWidget(make);
    sv->addWidget(top);
    m_autoBox = new QCheckBox(tr("Also save by itself when files change"));
    m_autoBox->setObjectName("autoSave");
    m_autoBox->setChecked(true);
    tv->addWidget(m_autoBox);
    connect(m_autoBox, &QCheckBox::toggled, this, &MainWindow::setAutoSave);
    auto go = [this] { savePoint(m_savedName->text().trimmed()); m_savedName->clear(); };
    connect(make, &QPushButton::clicked, this, go);
    connect(m_savedName, &QLineEdit::returnPressed, this, go);
    auto *ss = new QSplitter(Qt::Vertical);
    m_saved = flatTree("saved");
    m_saved->setUniformRowHeights(false);
    m_saved->setIndentation(0);
    m_saved->setItemsExpandable(false);
    m_saved->setItemDelegate(new TimelineDelegate(m_saved));
    ss->addWidget(m_saved);
    auto *since = new QWidget;
    auto *siv = column(since);
    m_savedInfo = new QLabel(tr("Pick a moment above to see what changed since then."));
    m_savedInfo->setTextFormat(Qt::PlainText);
    m_savedInfo->setWordWrap(true);
    m_savedInfo->setContentsMargins(10, 8, 10, 8);
    siv->addWidget(m_savedInfo);
    m_restoreAll = new QPushButton(tr("Go back to here"));
    m_restoreAll->setObjectName("restoreAll");
    m_restoreAll->setToolTip(tr("Put every file back to how it was then. You can undo this."));
    m_restoreAll->hide();
    auto *rh = new QHBoxLayout;
    rh->setContentsMargins(8, 0, 8, 8);
    rh->addWidget(m_restoreAll);
    siv->addLayout(rh);
    connect(m_restoreAll, &QPushButton::clicked, this, [this] {
        if (auto *i = m_saved->currentItem())
            goBack(i->data(0, HashRole).toString(), i->data(0, NameRole).toString());
    });
    m_savedFiles = flatTree("savedFiles");
    siv->addWidget(m_savedFiles, 1);
    ss->addWidget(since);
    sv->addWidget(ss, 1);
    m_panels->addWidget(saved);
    connect(m_saved, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *i) {
        m_compare = i ? i->data(0, HashRole).toString() : QString();
        m_compareListed = !m_compare.isEmpty();
        loadComparison();
    });
    connect(m_saved, &QWidget::customContextMenuRequested, this, &MainWindow::savedMenu);
    connect(m_savedFiles, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i) { openItem(i, false); });
}

void MainWindow::showPanel(Panel p)
{
    m_panels->setCurrentIndex(p);
    m_strip->button(p)->setChecked(true);
    if (p == Timeline)
        loadComparison();
}

void MainWindow::fail(const QString &what)
{
    m_notice->setText(what.trimmed());
    m_noticeBar->setVisible(!what.trimmed().isEmpty());
    m_undo->hide();
    m_undoRun = {};
    m_offer->hide();
    m_offerRun = {};
}

void MainWindow::offer(const QString &what, const QString &button, Then run)
{
    fail(what);
    m_offerRun = run;
    m_offer->setText(button);
    m_offer->show();
}

// ---- updates ---------------------------------------------------------------

void MainWindow::setUpdater(Updater *u)
{
    delete m_updater;
    m_updater = u;
    u->setParent(this);
    connect(u, &Updater::found, this, [this](const QString &version) {
        if (m_quietCheck && !m_noticeBar->isHidden())
            return; // something else is being said
        if (Updater::kind() == Updater::NoInstall)
            offer(tr("Tern %1 is available. This copy was not installed from a download, so it cannot update itself.").arg(version),
                  tr("Open the download page"), [] { QDesktopServices::openUrl(QUrl(Updater::kPage)); });
        else
            offer(tr("Tern %1 is available; you have %2. Updating keeps your settings and save points.").arg(version, QApplication::applicationVersion()),
                  tr("Update now"), [this] { fail(tr("Downloading the update…")); m_updater->install(); });
    });
    connect(u, &Updater::upToDate, this, [this] { if (!m_quietCheck) say(tr("You have the newest version, %1").arg(QApplication::applicationVersion())); });
    connect(u, &Updater::progress, this, [this](int percent) { fail(tr("Downloading the update… %1%").arg(percent)); });
    connect(u, &Updater::installing, this, [this] { fail(tr("Installing the update… Your system may ask for your password.")); });
    connect(u, &Updater::installed, this, [this](const QString &version) {
        offer(tr("Tern %1 is installed. It starts the next time you open Tern.").arg(version), tr("Restart now"), [this] {
            if (close()) emit restartRequested();
        });
    });
    connect(u, &Updater::failed, this, [this](const QString &why) { if (!m_quietCheck) fail(why); });
}

void MainWindow::checkForUpdates(bool quiet)
{
    if (m_updater->isBusy())
        return;
    m_quietCheck = quiet;
    if (!quiet) fail(tr("Checking for updates…"));
    m_updater->check();
}

void MainWindow::setCheckOnStart(bool on)
{
    if (on == m_checkOnStart)
        return;
    m_checkOnStart = on;
    emit checkOnStartChanged(on);
}

void MainWindow::showCrash(const QString &log)
{
    offer(tr("Tern stopped unexpectedly last time. The details are only on this computer. To get it fixed, copy them into a report on GitHub."),
          tr("Copy details"), [log] { QApplication::clipboard()->setText(log); });
}

void MainWindow::chooseRepository()
{
    if (const QString d = pickFolder(); !d.isEmpty())
        openOrOffer(d);
}

void MainWindow::openOrOffer(const QString &path)
{
    QString error;
    if (openRepository(path, &error))
        return;
    const QString shown = QDir::toNativeSeparators(QDir(path).absolutePath());
    if (!QFileInfo(path).isDir())
        fail(tr("There is no folder at “%1”.").arg(shown));
    else if (error.contains("not a git repository"))
        offerCreate(path);
    else
        fail(tr("Could not open “%1”.\n%2").arg(shown, error));
}

void MainWindow::offerCreate(const QString &path)
{
    const QString dir = QDir(path).absolutePath();
    offer(tr("“%1” is not a Git repository yet. You can make it one: your files stay as they are.").arg(QDir::toNativeSeparators(dir)),
          tr("Create repository here"), [this, dir] {
        if (const auto r = Git(dir).run({"init"}); !r.ok())
            fail(text(r.err));
        else
            openOrOffer(dir);
    });
}

void MainWindow::say(const QString &what, Then undo)
{
    fail(what);
    m_undoRun = undo;
    m_undo->setVisible(bool(undo));
    QTimer::singleShot(undo ? 30000 : 4000, this, [this, what] { if (m_notice->text() == what.trimmed()) fail({}); });
}

void MainWindow::undo()
{
    if (const Then run = m_undoRun; run && !m_busy) {
        fail({});
        run();
    }
}

bool MainWindow::openRepository(const QString &path, QString *error)
{
    if (m_busy) {
        if (error) *error = tr("Wait for the current task to finish first.");
        return false;
    }
    const GitResult r = Git(path).run({"rev-parse", "--show-toplevel", "--absolute-git-dir"});
    const auto lines = QString::fromUtf8(r.out).split('\n');
    if (!r.ok() || lines.size() < 2) {
        if (error) *error = r.err.isEmpty() ? tr("This is not a Git working folder.") : text(r.err);
        return false;
    }
    while (m_tabs->count())
        if (!closeTab(0)) {
            if (error) *error = tr("Some files still have unsaved changes.");
            return false;
        }
    delete m_git;
    m_git = new Git(lines[0].trimmed(), this);
    m_gitDir = lines[1].trimmed();
    ++m_filesTicket; ++m_statusTicket; ++m_compareTicket;
    m_status.clear();
    m_refState.clear();
    m_savedState = "?";
    m_waiting.clear();
    m_seen.clear();
    m_kept.clear();
    m_autoError.clear();
    m_compareListed = false;
    m_looking = false; // a look still running ended with the old repository
    m_shown.clear();
    m_compare.clear();
    m_commitInfo->clear();
    m_commitFiles->clear();
    m_message->clear();
    m_amend->setChecked(false);
    m_historyFilter.clear();
    m_search->clear();
    m_fresh = true;
    fail({});
    const QString name = QDir(m_git->workDir()).dirName();
    setWindowTitle(name + " — Tern");
    m_repo->setText(name);
    refresh();
    m_watch->start(std::min(m_watchEvery, 1500));
    emit repositoryOpened(m_git->workDir());
    return true;
}

void MainWindow::refresh()
{
    if (!m_git || m_busy)
        return;
    loadRefs();
    loadStatus();
    loadFiles();
    loadSaved();
}

void MainWindow::changeEvent(QEvent *e)
{
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::ActivationChange && isActiveWindow())
        refresh();
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    if (m_updater->isInstalling()) {
        fail(tr("The update is being installed. Tern can close as soon as that is done."));
        e->ignore();
        return;
    }
    // Killing git halfway can leave the repository locked or a rebase unfinished.
    if (m_process && !confirm(tr("Git is still working. Closing Tern now stops it halfway."), tr("Stop and close"))) {
        e->ignore();
        return;
    }
    while (m_tabs->count())
        if (!closeTab(m_tabs->count() - 1)) {
            e->ignore();
            return;
        }
    e->accept();
}

// ---- loading -------------------------------------------------------------

void MainWindow::loadRefs()
{
    const QStringList args{"for-each-ref", "--format=%(refname)%00%(objectname)%00%(*objectname)%00%(HEAD)%00%(upstream:track,nobracket)",
                           "refs/heads", "refs/remotes", "refs/tags"};
    m_git->start(args, [this](const GitResult &refs) {
        m_git->start({"log", "-1", "--format=%h%x00%H"}, [this, refs](const GitResult &head) {
            const QByteArray state = refs.out + head.out;
            if (state == m_refState && m_history->rowCount() > 1)
                return; // nothing moved: keep the scroll position
            m_refState = state;
            m_refs->clear();
            auto *branches = heading(m_refs, tr("Branches")), *remotes = heading(m_refs, tr("Remotes")), *tags = heading(m_refs, tr("Tags"));
            QHash<QByteArray, QStringList> labels;
            QString track;
            m_branch.clear();
            for (const QByteArray &l : refs.out.split('\n')) {
                const auto f = l.split('\0');
                if (f.size() < 5)
                    continue;
                const QString full = QString::fromUtf8(f[0]);
                if (full.startsWith("refs/remotes/") && full.endsWith("/HEAD"))
                    continue;
                const RefKind kind = full.startsWith("refs/heads/") ? Local : full.startsWith("refs/remotes/") ? Remote : Tag;
                const QString name = full.section('/', 2);
                const QByteArray hash = f[2].isEmpty() ? f[1] : f[2];
                const QString sync = QString::fromUtf8(f[4]);
                auto *i = new QTreeWidgetItem(kind == Local ? branches : kind == Remote ? remotes : tags,
                                              {sync.isEmpty() ? name : name + "   " + sync});
                i->setData(0, NameRole, name);
                i->setData(0, KindRole, kind);
                i->setData(0, HashRole, QString::fromLatin1(hash));
                i->setToolTip(0, name);
                auto &chips = labels[QByteArray::fromHex(hash)];
                if (f[3] == "*") {
                    m_branch = name;
                    track = sync;
                    i->setForeground(0, theme::coral);
                    chips.prepend(name);
                } else {
                    chips.append(name);
                }
            }
            for (auto *g : {branches, remotes, tags}) g->setHidden(g->childCount() == 0);
            branches->setExpanded(true);
            const QString at = QString::fromUtf8(head.out.split('\0').value(0));
            m_branchButton->setText((m_branch.isEmpty() ? (at.isEmpty() ? tr("No commits yet") : tr("Detached at %1").arg(at)) : m_branch)
                                    + (track.isEmpty() ? QString() : "   " + track));
            m_history->setLabels(labels);
            loadHistory();
            updateOperation();
        });
    });
}

void MainWindow::loadHistory()
{
    if (!m_git)
        return;
    const QByteArray keep = QByteArray::fromHex(m_shown.toLatin1());
    m_history->load(m_git->workDir(), m_historyFilter);
    if (!keep.isEmpty() && m_historyFilter.isEmpty())
        m_history->seek(keep);
}

void MainWindow::loadFiles()
{
    m_git->start({"ls-files", "-z", "--cached", "--others", "--exclude-standard"}, [this](const GitResult &r) {
        if (!r.ok())
            return;
        QStringList paths;
        for (const QByteArray &p : r.out.split('\0'))
            if (!p.isEmpty()) paths << QString::fromUtf8(p);
        m_tree->setPaths(paths);
    });
}

void MainWindow::loadStatus()
{
    const int ticket = ++m_statusTicket;
    m_git->start(Git::statusArgs(), [this, ticket](const GitResult &r) {
        if (ticket != m_statusTicket)
            return;
        if (!r.ok()) {
            fail(text(r.err));
            return;
        }
        m_status = parseStatus(r.out);
        QHash<QString, char> marks;
        for (const StatusEntry &e : m_status)
            marks[e.path] = e.conflict ? 'U' : e.unstaged != '.' ? e.unstaged : e.staged;
        m_tree->setStatus(marks);
        m_history->setChangeCount(int(m_status.size()));
        fillChanges();
        updateOperation();
        updateButtons();
        if (auto *p = currentPage())
            p->reload();
        if (m_panels->currentIndex() == Timeline)
            loadComparison();
    });
}

void MainWindow::fillChanges()
{
    QString path;
    int group = NoGroup;
    if (auto *i = m_changes->currentItem()) {
        path = i->data(0, PathRole).toString();
        group = i->data(0, GroupRole).toInt();
    }
    const int scroll = m_changes->verticalScrollBar()->value();
    m_changes->blockSignals(true);
    m_changes->clear();
    QTreeWidgetItem *same = nullptr, *samePath = nullptr, *first = nullptr;
    auto section = [&](Group g, const QString &title, auto &&state) {
        QTreeWidgetItem *head = nullptr;
        for (const StatusEntry &e : m_status) {
            const char c = state(e);
            if (c == '.')
                continue;
            if (!head)
                head = heading(m_changes, {});
            auto *i = new QTreeWidgetItem(head, {QString(QChar(c == '?' ? 'N' : c)) + "   " + e.path});
            i->setData(0, PathRole, e.path);
            i->setData(0, GroupRole, g);
            i->setToolTip(0, e.path);
            i->setForeground(0, letterColor(c));
            if (!first) first = i;
            if (e.path == path) {
                samePath = i;
                if (g == group) same = i;
            }
        }
        if (head) {
            head->setText(0, QString("%1 (%2)").arg(title).arg(head->childCount()));
            head->setExpanded(true);
        }
    };
    section(Conflicts, tr("Conflicts"), [](const StatusEntry &e) { return e.conflict ? 'U' : '.'; });
    section(UnstagedFiles, tr("Not staged"), [](const StatusEntry &e) { return e.conflict ? '.' : e.unstaged; });
    section(StagedFiles, tr("Staged"), [](const StatusEntry &e) { return e.conflict ? '.' : e.staged; });
    auto *next = same ? same : samePath ? samePath : first;
    m_changes->setCurrentItem(next);
    m_changes->blockSignals(false);
    m_changes->verticalScrollBar()->setValue(scroll);

    // When the change being looked at is gone, move on to the next one.
    const auto *p = m_preview.data();
    const bool looking = p && !same && !p->isDirty() && m_tabs->currentWidget() == p && p->view() != FilePage::Edit
        && p->view() != FilePage::Blame && p->source().path == path
        && ((group == UnstagedFiles && p->source().kind == FileSource::Working) || (group == StagedFiles && p->source().kind == FileSource::Index));
    if (next && next->data(0, GroupRole).toInt() != Conflicts && (looking || (m_fresh && !m_tabs->count())))
        openItem(next, false);
    m_fresh = false;
}

void MainWindow::loadSaved()
{
    m_git->start(checkpoint::listArgs(), [this](const GitResult &points) {
        m_git->start({"stash", "list", "--format=%gd%x00%H%x00%ct%x00%gs"}, [this, points](const GitResult &stashes) {
            const QDate today = QDate::currentDate();
            const QByteArray state = points.out + '|' + stashes.out + today.toString(Qt::ISODate).toLatin1();
            if (state == m_savedState)
                return;
            m_savedState = state;
            const QString keep = m_compareListed ? m_compare : QString();
            const int scroll = m_saved->verticalScrollBar()->value();
            m_saved->blockSignals(true);
            m_saved->clear();
            QTreeWidgetItem *current = nullptr;
            auto group = [this](const QString &name) {
                auto *g = heading(m_saved, name);
                g->setData(0, TimelineDelegate::LookRole, TimelineDelegate::Heading);
                g->setExpanded(true);
                return g;
            };
            auto add = [&](QTreeWidgetItem *parent, const QString &title, const QString &detail, TimelineDelegate::Look look) {
                auto *i = new QTreeWidgetItem(parent, {title});
                i->setData(0, TimelineDelegate::LookRole, look);
                i->setData(0, TimelineDelegate::DetailRole, detail);
                i->setData(0, NameRole, title);
                i->setToolTip(0, title);
                return i;
            };
            m_now = new QTreeWidgetItem(m_saved, {tr("Now")});
            m_now->setData(0, TimelineDelegate::LookRole, TimelineDelegate::Now);
            updateNow();
            QDate day;
            QTreeWidgetItem *under = nullptr;
            for (const auto &p : checkpoint::parseList(points.out)) {
                const QDateTime when = QDateTime::fromSecsSinceEpoch(p.time);
                if (!under || when.date() != day) {
                    day = when.date();
                    under = group(day == today ? tr("Today") : day == today.addDays(-1) ? tr("Yesterday") : day.toString("d MMMM yyyy"));
                }
                const bool commit = p.title.startsWith(checkpoint::kAtCommit), kept = p.kind == checkpoint::Kept;
                auto *i = add(under, commit ? p.title.mid(checkpoint::kAtCommit.size()) : p.title,
                              when.toString("HH:mm") + (commit ? tr("  ·  you committed") : kept ? tr("  ·  kept") : QString()),
                              commit ? TimelineDelegate::AtCommit : kept ? TimelineDelegate::Kept : TimelineDelegate::Auto);
                i->setData(0, PathRole, p.ref);
                i->setData(0, HashRole, p.commit);
                i->setData(0, KindRole, SavePoint);
                if (p.commit == keep) current = i;
            }
            QTreeWidgetItem *shelf = nullptr;
            for (const QByteArray &l : stashes.out.split('\n')) {
                const auto f = l.split('\0');
                if (f.size() < 4)
                    continue;
                if (!shelf) shelf = group(tr("Stashes"));
                auto *i = add(shelf, QString::fromUtf8(f[3]), QDateTime::fromSecsSinceEpoch(f[2].toLongLong()).toString("d MMM, HH:mm"), TimelineDelegate::Plain);
                i->setData(0, PathRole, QString::fromUtf8(f[0]));
                i->setData(0, HashRole, QString::fromLatin1(f[1]));
                i->setData(0, KindRole, Stash);
                if (i->data(0, HashRole).toString() == keep) current = i;
            }
            m_saved->setCurrentItem(current);
            m_saved->blockSignals(false);
            m_saved->verticalScrollBar()->setValue(scroll);
            if (!current && m_compareListed) {
                m_compare.clear();
                m_compareListed = false;
                loadComparison();
            }
        });
    });
}

// ---- watching --------------------------------------------------------------

// Save points copy whole files into the repository, so a large video or
// archive that is not ignored should not be copied again and again.
QString MainWindow::tooBig() const
{
    qint64 total = 0;
    for (const StatusEntry &e : m_status) {
        const qint64 size = QFileInfo(QDir(m_git->workDir()).filePath(e.path)).size();
        if (size > kBigFile)
            return tr("%1 is over 20 MB").arg(e.path.section('/', -1));
        total += size;
    }
    return total > kBigTotal ? tr("the changed files add up to over 100 MB") : QString();
}

void MainWindow::updateNow()
{
    if (!m_now || !m_git)
        return;
    const QString big = m_autoSave ? tooBig() : QString();
    m_now->setData(0, TimelineDelegate::DetailRole,
        !m_autoSave ? tr("Saving by itself is off") : !big.isEmpty() ? tr("Not saving by itself: %1").arg(big)
        : !m_autoError.isEmpty() ? tr("Could not save: %1").arg(m_autoError) : !operation().isEmpty() ? tr("Waiting for the %1 to finish").arg(operation())
        : !m_kept.isEmpty() && m_kept == m_seen ? tr("Everything is saved") : tr("Saving once your files settle…"));
    m_now->setToolTip(0, m_now->data(0, TimelineDelegate::DetailRole).toString());
}

void MainWindow::setAutoSave(bool on)
{
    if (on == m_autoSave)
        return;
    m_autoSave = on;
    m_autoBox->setChecked(on);
    updateNow();
    if (on) m_watch->start(m_watchEvery);
    emit autoSaveChanged(on);
}

// Compares names, sizes and times only, which costs one quick `git status`.
// A change is saved after two looks in a row see the same thing, so an edit
// that touches many files ends up as one step.
void MainWindow::look()
{
    if (!m_git || m_looking)
        return;
    if (m_busy || m_thread) {
        m_watch->start(m_watchEvery);
        return;
    }
    m_looking = true;
    QElapsedTimer clock;
    clock.start();
    m_git->start(Git::statusArgs() + QStringList{"--branch"}, [this, clock, git = m_git](const GitResult &r) {
        m_looking = false;
        // On a slow machine or a huge project, look less often.
        m_watch->start(std::max<int>(m_watchEvery, int(std::min<qint64>(clock.elapsed() * 40, 60000))));
        if (!r.ok() || git != m_git || m_busy || m_thread)
            return;
        QByteArray seen = r.out;
        const auto entries = parseStatus(r.out);
        for (const StatusEntry &e : entries) {
            const QFileInfo f(QDir(m_git->workDir()).filePath(e.path));
            seen += QByteArray::number(f.size()) + ':' + QByteArray::number(f.lastModified().toMSecsSinceEpoch()) + ' ';
        }
        const bool settled = seen == m_seen, first = m_seen.isEmpty();
        m_seen = seen;
        m_status = entries;
        if (!settled && !first)
            refresh(); // show what is happening as it happens
        updateNow();
        if ((!settled && !first) || seen == m_kept || !m_autoSave || !operation().isEmpty() || !tooBig().isEmpty())
            return;
        runCheckpoint({}, [dir = m_git->workDir()] { return checkpoint::create(dir, {}, checkpoint::Automatic); }, [this, seen](const checkpoint::Result &p) {
            m_autoError = p.ok ? QString() : p.error;
            m_kept = seen; // on failure too: try again when something changes
            updateNow();
            if (p.ok && !p.unchanged) loadSaved();
        });
    });
}

// Lists what differs between the chosen moment and the files now.
void MainWindow::loadComparison()
{
    const int ticket = ++m_compareTicket;
    if (m_compare.isEmpty() || !m_git) {
        m_restoreAll->hide();
        m_savedFiles->clear();
        m_savedInfo->setText(tr("Pick a moment above to see what changed since then."));
        return;
    }
    if (m_panels->currentIndex() != Timeline)
        return;
    if (m_thread || m_busy) { // saving in the background: compare straight after
        whenIdle([this, ticket] { if (ticket == m_compareTicket) loadComparison(); });
        return;
    }
    const QString commit = m_compare;
    runCheckpoint({}, [dir = m_git->workDir()] { return checkpoint::currentTree(dir); }, [this, commit, ticket](const checkpoint::Result &now) {
        if (!now.ok) {
            fail(now.error);
            return;
        }
        if (ticket != m_compareTicket)
            return;
        for (int i = 0; i < m_tabs->count(); ++i)
            if (auto *p = qobject_cast<FilePage *>(m_tabs->widget(i)))
                p->setNow(now.commit);
        m_git->start({"diff", "--name-status", "-z", "--no-renames", commit, now.commit}, [this, commit, now, ticket](const GitResult &r) {
            if (ticket != m_compareTicket)
                return;
            m_savedFiles->clear();
            fillNameStatus(m_savedFiles, r.out, RangeFiles);
            for (int i = 0; i < m_savedFiles->topLevelItemCount(); ++i) {
                m_savedFiles->topLevelItem(i)->setData(0, HashRole, commit);
                m_savedFiles->topLevelItem(i)->setData(0, NameRole, now.commit);
            }
            const int n = m_savedFiles->topLevelItemCount();
            auto *chosen = m_saved->currentItem();
            const bool point = m_compareListed && chosen && chosen->data(0, KindRole).toInt() == SavePoint;
            m_savedInfo->setText(n == 0 ? tr("Your files are the same as they were then.") : n == 1 ? tr("1 file has changed since then:") : tr("%1 files have changed since then:").arg(n));
            m_restoreAll->setVisible(n && point);
        });
    });
}

void MainWindow::showCommit(const QString &hash)
{
    m_shown = hash;
    const int ticket = ++m_filesTicket;
    m_git->start({"show", "-s", "--no-show-signature", "--format=%B%x00%an <%ae>%x00%ad", "--date=format:%d %b %Y, %H:%M", hash},
                 [this, ticket, hash](const GitResult &r) {
        const auto f = r.out.split('\0');
        if (ticket == m_filesTicket && f.size() >= 3)
            m_commitInfo->setText(text(f[0]).left(1200) + "\n\n" + text(f[1]) + "\n" + text(f[2]) + "   " + hash.left(10));
    });
    m_git->start(Git::commitFilesArgs(hash), [this, ticket, hash](const GitResult &r) {
        if (ticket != m_filesTicket)
            return;
        m_commitFiles->clear();
        fillNameStatus(m_commitFiles, r.out, CommitFiles);
        for (int i = 0; i < m_commitFiles->topLevelItemCount(); ++i)
            m_commitFiles->topLevelItem(i)->setData(0, HashRole, hash);
        if (auto *first = m_commitFiles->topLevelItem(0); first && m_panels->currentIndex() == History) {
            m_commitFiles->setCurrentItem(first);
            openItem(first, false);
        }
    });
}

// ---- tabs ----------------------------------------------------------------

std::optional<StatusEntry> MainWindow::statusOf(const QString &path) const
{
    for (const StatusEntry &e : m_status)
        if (e.path == path) return e;
    return std::nullopt;
}

FilePage *MainWindow::currentPage() const { return qobject_cast<FilePage *>(m_tabs->currentWidget()); }

void MainWindow::openItem(QTreeWidgetItem *item, bool keepTab)
{
    if (!item || !m_git)
        return;
    if (item->treeWidget() == m_tree) {
        const QString path = FileTree::pathOf(item);
        if (path.isEmpty())
            return;
        if (const auto s = statusOf(path); s && s->conflict)
            openMerge(path);
        else
            openFile({FileSource::Working, path, {}, {}}, FilePage::Edit, keepTab);
        return;
    }
    const QString path = item->data(0, PathRole).toString();
    const QString hash = item->data(0, HashRole).toString();
    switch (item->data(0, GroupRole).toInt()) {
    case Conflicts: openMerge(path); break;
    case UnstagedFiles: openFile({FileSource::Working, path, {}, {}}, m_diffView, keepTab); break;
    case StagedFiles: openFile({FileSource::Index, path, {}, {}}, m_diffView, keepTab); break;
    case CommitFiles: openFile({FileSource::Commit, path, hash, {}}, m_diffView, keepTab); break;
    case RangeFiles: openFile({FileSource::Range, path, hash, item->data(0, NameRole).toString()}, m_diffView, keepTab); break;
    default: break;
    }
}

FilePage *MainWindow::openFile(const FileSource &source, FilePage::View view, bool keepTab)
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto *p = qobject_cast<FilePage *>(m_tabs->widget(i));
        if (!p || p->source().key() != source.key())
            continue;
        if (p->view() != view)
            p->setView(view);
        m_tabs->setCurrentIndex(i);
        if (keepTab && p == m_preview)
            m_preview = nullptr;
        return p;
    }
    auto *p = new FilePage(m_git, source, view, [this](const QString &path) { return statusOf(path); });
    p->confirm = [this](const QString &q, const QString &b) { return confirm(q, b); };
    connect(p, &FilePage::linesRequested, this, [this, p](const LineSet &l, bool discard) { applyLines(p, l, discard); });
    connect(p, &FilePage::stageFileRequested, this, [this](const QString &path, bool unstage) {
        act(unstage ? QStringList{"reset", "-q", "--", path} : QStringList{"add", "-A", "--", path});
    });
    connect(p, &FilePage::discardFileRequested, this, &MainWindow::discardFile);
    connect(p, &FilePage::restoreRequested, this, [this](const QString &commit, const QString &path) {
        whenIdle([this, commit, path] {
            runCheckpoint(tr("Bringing back"), [dir = m_git->workDir(), commit, path] { return checkpoint::restoreFile(dir, commit, path); },
                          [this, path](const checkpoint::Result &r) {
                if (!r.ok) fail(r.error);
                else say(tr("Brought back %1").arg(path), [this, before = r.commit, path] {
                    runCheckpoint(tr("Undoing"), [dir = m_git->workDir(), before, path] { return checkpoint::restoreFile(dir, before, path); },
                                  [this](const checkpoint::Result &u) { if (u.ok) say(tr("Undone")); else fail(u.error); });
                });
            });
        });
    });
    connect(p, &FilePage::commitRequested, this, [this](const QString &hash) {
        m_search->clear();
        showPanel(History);
        m_history->seek(QByteArray::fromHex(hash.toLatin1()));
    });
    connect(p, &FilePage::historyRequested, this, &MainWindow::showFileHistory);
    connect(p, &FilePage::viewChosen, this, [this](int v) {
        if (v != FilePage::Edit && v != FilePage::Blame) m_diffView = FilePage::View(v);
    });
    connect(p, &FilePage::saveRequested, this, [this, p] {
        QString e;
        if (!p->save(&e)) fail(e);
        refresh();
    });
    const QString name = source.path.section('/', -1)
        + (source.kind == FileSource::Index ? tr(" (staged)") : source.kind == FileSource::Commit ? " @ " + source.from.left(7)
           : source.kind == FileSource::Range ? tr(" (since then)") : QString());
    connect(p, &FilePage::dirtyChanged, this, [this, p, name] {
        if (p->isDirty() && m_preview == p) m_preview = nullptr; // never replace a file with edits
        if (const int i = m_tabs->indexOf(p); i >= 0) m_tabs->setTabText(i, p->isDirty() ? name + " •" : name);
    });
    int at = m_tabs->currentIndex() + 1;
    if (m_preview && !m_preview->isDirty()) {
        at = m_tabs->indexOf(m_preview);
        QSignalBlocker quiet(m_tabs);
        m_tabs->removeTab(at);
        m_preview->deleteLater();
    }
    m_preview = keepTab ? nullptr : p;
    m_tabs->insertTab(at, p, name);
    m_tabs->setTabToolTip(at, source.path);
    m_tabs->setCurrentIndex(at);
    if (source.kind == FileSource::Working)
        m_tree->reveal(source.path);
    return p;
}

HelpPage *MainWindow::showHelp()
{
    for (int i = 0; i < m_tabs->count(); ++i)
        if (auto *h = qobject_cast<HelpPage *>(m_tabs->widget(i))) {
            m_tabs->setCurrentIndex(i);
            return h;
        }
    QList<std::pair<QString, QString>> keys;
    for (const QAction *a : m_commands)
        if (!a->shortcut().isEmpty())
            keys.append({a->text(), QKeySequence::listToString(a->shortcuts(), QKeySequence::NativeText)});
    keys.append({tr("Stage or unstage the selected lines"), tr("Enter")});
    keys.append({tr("Clear the line selection"), tr("Esc")});
    auto *h = new HelpPage(keys);
    h->setCheckOnStart(m_checkOnStart);
    connect(h, &HelpPage::updateRequested, this, [this] { checkForUpdates(); });
    connect(h, &HelpPage::checkOnStartChanged, this, &MainWindow::setCheckOnStart);
    m_tabs->setCurrentIndex(m_tabs->addTab(h, tr("Help")));
    return h;
}

MergePage *MainWindow::openMerge(const QString &path)
{
    for (int i = 0; i < m_tabs->count(); ++i)
        if (auto *m = qobject_cast<MergePage *>(m_tabs->widget(i)); m && m->path() == path) {
            m_tabs->setCurrentIndex(i);
            return m;
        }
    // While rebasing, git's "ours" is the branch being rebased onto.
    const QString op = operation();
    const QString left = op == "rebase" ? tr("Branch you are rebasing onto") : tr("Yours: %1").arg(m_branch.isEmpty() ? tr("current files") : m_branch);
    const QString right = op == "rebase" ? tr("Your commit being replayed") : op == "cherry-pick" ? tr("Picked commit")
                        : op == "revert" ? tr("Before the reverted commit") : tr("Theirs: incoming changes");
    auto *m = new MergePage(m_git, path, left, right);
    m->confirm = [this](const QString &q, const QString &b) { return confirm(q, b); };
    connect(m, &MergePage::failed, this, &MainWindow::fail);
    connect(m, &MergePage::resolved, this, [this, m](const QList<QStringList> &commands) {
        // The tab may be closed while git is still at work.
        actAll(commands, [this, m = QPointer<MergePage>(m)] {
            if (const int at = m ? m_tabs->indexOf(m) : -1; at >= 0) {
                m_tabs->removeTab(at);
                m->deleteLater();
            }
            showPanel(Changes);
        });
    });
    const int at = m_tabs->addTab(m, tr("Merge: %1").arg(path.section('/', -1)));
    m_tabs->setTabToolTip(at, path);
    m_tabs->setCurrentIndex(at);
    return m;
}

bool MainWindow::closeTab(int index)
{
    QWidget *w = m_tabs->widget(index);
    if (auto *p = qobject_cast<FilePage *>(w); p && p->isDirty()
        && !confirm(tr("Close “%1” and lose your unsaved changes?").arg(p->source().path), tr("Close without saving")))
        return false;
    if (auto *m = qobject_cast<MergePage *>(w); m && m->editor()->document()->isUndoAvailable()
        && !confirm(tr("Close the merge of “%1”? What you have merged so far in it is lost.").arg(m->path()), tr("Close")))
        return false;
    if (w == m_preview)
        m_preview = nullptr;
    m_tabs->removeTab(index);
    w->deleteLater();
    return true;
}

// Git only sees what is on disk, so edits are written before every action.
bool MainWindow::saveAll()
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto *p = qobject_cast<FilePage *>(m_tabs->widget(i));
        QString error;
        if (p && !p->save(&error)) {
            fail(error);
            return false;
        }
    }
    return true;
}

// ---- running things --------------------------------------------------------

void MainWindow::setBusy(bool busy, const QString &label)
{
    m_busy = busy;
    m_stopAction->setVisible(busy && !label.isEmpty());
    m_stop->setText(tr("Stop: %1").arg(label));
    updateButtons();
}

// Every change to the repository goes through here, one at a time.
void MainWindow::act(const QStringList &args, const QByteArray &input, Then then, const QString &label)
{
    if (!m_git || m_busy || !saveAll())
        return;
    fail({});
    setBusy(true, label);
    m_process = m_git->start(args, [this, then](const GitResult &r) {
        m_process = nullptr;
        setBusy(false);
        if (r.ok()) {
            if (then) then();
        } else if (r.out.contains("CONFLICT") || r.err.contains("CONFLICT")) {
            showPanel(Changes); // the bar above the editor says what to do
        } else {
            const QString e = text(r.err + r.out);
            fail(e.isEmpty() ? tr("git stopped (exit code %1)").arg(r.code) : e);
        }
        refresh();
        runWaiting();
    }, input);
}

void MainWindow::actAll(QList<QStringList> commands, Then then)
{
    const QStringList first = commands.takeFirst();
    act(first, {}, commands.isEmpty() ? then : Then([this, commands, then] { actAll(commands, then); }));
}

void MainWindow::runCheckpoint(const QString &label, std::function<checkpoint::Result()> work,
                               std::function<void(const checkpoint::Result &)> then)
{
    if (!m_git || m_busy || m_thread)
        return;
    const bool quiet = label.isEmpty(); // only looking: nothing changes
    if (!quiet) {
        if (!saveAll())
            return;
        fail({});
        setBusy(true);
    }
    auto result = std::make_shared<checkpoint::Result>();
    m_thread = QThread::create([work, result] { *result = work(); });
    connect(m_thread, &QThread::finished, this, [this, result, then, quiet, git = QPointer<Git>(m_git)] {
        m_thread->deleteLater();
        m_thread = nullptr;
        if (!quiet)
            setBusy(false);
        if (git && git == m_git)
            then(*result);
        if (!quiet)
            refresh();
        runWaiting();
    });
    m_thread->start();
}

void MainWindow::whenIdle(Then run)
{
    if (!m_git)
        return;
    m_waiting.append(run);
    runWaiting();
}

// Called again whenever a task ends, so nothing asked for is ever dropped.
void MainWindow::runWaiting()
{
    while (!m_thread && !m_busy && !m_waiting.isEmpty())
        m_waiting.takeFirst()();
}

void MainWindow::savePoint(const QString &title)
{
    whenIdle([this, title] {
        runCheckpoint(tr("Saving"), [dir = m_git->workDir(), title] { return checkpoint::create(dir, title); }, [this](const checkpoint::Result &r) {
            if (!r.ok) fail(tr("The save point was not made.\n%1").arg(r.error));
            else say(r.unchanged ? tr("Already saved: nothing has changed since your last save point") : tr("Saved. You can come back to this moment from the Timeline."));
        });
    });
}

void MainWindow::goBack(const QString &commit, const QString &name)
{
    whenIdle([this, commit, name] {
        runCheckpoint(tr("Going back"), [dir = m_git->workDir(), commit, name] { return checkpoint::restore(dir, commit, name); }, [this, name](const checkpoint::Result &r) {
            if (!r.ok) fail(tr("Your files were not changed.\n%1").arg(r.error));
            else if (r.unchanged) say(tr("Your files already look like this"));
            else say(tr("Every file is back to “%1”").arg(name), [this, before = r.commit] { goBack(before, tr("before going back")); });
        });
    });
}

void MainWindow::afterSaving(Then run)
{
    whenIdle([this, run] {
        runCheckpoint(tr("Saving"), [dir = m_git->workDir()] { return checkpoint::create(dir, "Before discarding", checkpoint::Automatic); },
                      [this, run](const checkpoint::Result &r) {
            if (!r.ok) {
                fail(tr("Nothing was discarded, because your files could not be saved first.\n%1").arg(r.error));
                return;
            }
            m_compareTicket++;
            m_undoPoint = r.commit;
            run();
        });
    });
}

MainWindow::Then MainWindow::offerUndo(const QString &path)
{
    return [this, path, before = m_undoPoint] {
        say(tr("Discarded changes in %1").arg(path), [this, before, path] {
            runCheckpoint(tr("Undoing"), [dir = m_git->workDir(), before, path] { return checkpoint::restoreFile(dir, before, path); },
                          [this](const checkpoint::Result &u) { if (u.ok) say(tr("Undone")); else fail(u.error); });
        });
    };
}

void MainWindow::applyLines(FilePage *page, const LineSet &lines, bool discard)
{
    const bool reverse = discard || page->diff()->mode() == DiffView::Staged;
    const QByteArray patch = buildPatch(page->diff()->file(), lines, reverse ? PatchDirection::Reverse : PatchDirection::Forward);
    if (patch.isEmpty() || m_busy)
        return;
    if (!discard) {
        act(Git::applyArgs(true, reverse), patch);
        return;
    }
    const QString path = page->source().path; // the page can go away while the question is open
    const bool big = !tooBig().isEmpty();
    if (!confirm(big ? tr("Discard %1 changed lines? This cannot be undone.").arg(lines.size())
                     : tr("Discard %1 changed lines? You can undo this from the Timeline.").arg(lines.size()), tr("Discard")))
        return;
    if (big) act(Git::applyArgs(false, true), patch);
    else afterSaving([=, this] { act(Git::applyArgs(false, true), patch, offerUndo(path)); });
}

void MainWindow::discardFile(const QString &path, bool untracked)
{
    if (m_busy)
        return;
    if (untracked) {
        if (!confirm(tr("Move the new file “%1” to the Trash?").arg(path), tr("Move to Trash")))
            return;
        if (!QFile::moveToTrash(QDir(m_git->workDir()).filePath(path)))
            fail(tr("Could not move “%1” to the Trash.").arg(path));
        refresh();
        return;
    }
    const bool big = !tooBig().isEmpty();
    if (!confirm(big ? tr("Discard all unstaged changes in “%1”? This cannot be undone.").arg(path)
                     : tr("Discard all unstaged changes in “%1”? You can undo this from the Timeline.").arg(path), tr("Discard")))
        return;
    const QStringList args{"restore", "--worktree", "--", path};
    if (big) act(args);
    else afterSaving([=, this] { act(args, {}, offerUndo(path)); });
}

void MainWindow::commit()
{
    if (!m_commit->isEnabled())
        return;
    QStringList args{"commit", "-F", "-"};
    if (m_amend->isChecked())
        args << "--amend";
    act(args, m_message->toPlainText().toUtf8() + '\n', [this] {
        m_message->clear();
        m_amend->setChecked(false);
    });
}

void MainWindow::updateButtons()
{
    int staged = 0;
    bool conflict = false;
    for (const StatusEntry &e : m_status) {
        staged += e.staged != '.' && !e.conflict && e.unstaged != '?';
        conflict |= e.conflict;
    }
    m_commit->setText(m_amend->isChecked() ? tr("Amend") : staged == 1 ? tr("Commit 1 file") : staged ? tr("Commit %1 files").arg(staged) : tr("Commit"));
    m_commit->setEnabled(m_git && !m_busy && !conflict && (staged || m_amend->isChecked()) && !m_message->toPlainText().trimmed().isEmpty());
    m_stageAll->setEnabled(m_git && !m_busy && !conflict && !m_status.isEmpty());
    for (auto *b : {m_pull, m_push, m_quick}) b->setEnabled(m_git && !m_busy);
    m_continue->setEnabled(!m_busy && !conflict);
    if (!m_busy) m_stopAction->setVisible(false);
    m_restoreAll->setEnabled(!m_busy);
}

QString MainWindow::operation() const
{
    auto has = [this](const char *n) { return QFile::exists(m_gitDir + '/' + n); };
    if (m_gitDir.isEmpty()) return {};
    if (has("rebase-merge") || has("rebase-apply")) return "rebase";
    if (has("MERGE_HEAD")) return "merge";
    if (has("CHERRY_PICK_HEAD")) return "cherry-pick";
    if (has("REVERT_HEAD")) return "revert";
    return {};
}

void MainWindow::updateOperation()
{
    const QString op = operation();
    m_operationBar->setVisible(!op.isEmpty());
    m_skip->setVisible(op == "rebase" || op == "cherry-pick" || op == "revert");
    int n = 0;
    for (const StatusEntry &e : m_status) n += e.conflict;
    m_operationText->setText(n ? tr("A %1 is in progress, with %2 left to resolve under Changes.").arg(op, n == 1 ? tr("1 conflicted file") : tr("%1 conflicted files").arg(n))
                               : tr("A %1 is in progress and every conflict is resolved. Continue to finish it.").arg(op));
}

// ---- branches and remotes --------------------------------------------------

void MainWindow::checkout(const QString &ref, bool remote)
{
    if (!remote) {
        act({"switch", ref});
        return;
    }
    const QString local = ref.section('/', 1);
    const bool exists = m_git && m_git->run({"show-ref", "--verify", "--quiet", "refs/heads/" + local}).ok();
    act(exists ? QStringList{"switch", local} : QStringList{"switch", "--track", ref});
}

void MainWindow::mergeBranch(const QString &ref) { act({"merge", "--no-edit", ref}); }
void MainWindow::rebaseOnto(const QString &ref) { act({"rebase", ref}); }

void MainWindow::newBranch(const QString &from)
{
    if (!m_git)
        return;
    const QString name = ask(tr("New branch"), from.isEmpty() ? tr("Name of the new branch:") : tr("Name of the new branch, starting at %1:").arg(from.left(10)));
    if (name.isEmpty())
        return;
    QStringList args{"switch", "-c", name};
    if (!from.isEmpty()) args << "--no-track" << from;
    act(args);
}

void MainWindow::fetch() { act({"fetch", "--all", "--prune"}, {}, [this] { say(tr("Fetched")); }, tr("Fetching")); }

void MainWindow::pull()
{
    if (!m_git)
        return;
    QStringList args{"pull", "--no-edit"};
    if (!m_git->run({"config", "--get", "pull.rebase"}).ok() && !m_git->run({"config", "--get", "pull.ff"}).ok())
        args << "--no-rebase"; // git refuses to choose when histories differ
    act(args, {}, [this] { say(tr("Pulled")); }, tr("Pulling"));
}

void MainWindow::push()
{
    if (!m_git || m_busy)
        return;
    if (m_branch.isEmpty()) {
        fail(tr("Switch to a branch before pushing."));
        return;
    }
    QStringList args{"push"};
    if (!m_git->run({"rev-parse", "--abbrev-ref", "--symbolic-full-name", "@{upstream}"}).ok()) {
        const QStringList remotes = text(m_git->run({"remote"}).out).split('\n', Qt::SkipEmptyParts);
        if (remotes.isEmpty()) {
            fail(tr("This repository has no remote to push to."));
            return;
        }
        args << "--set-upstream" << (remotes.contains("origin") ? QString("origin") : remotes.first()) << m_branch;
    }
    act(args, {}, [this] { say(tr("Pushed")); }, tr("Pushing"));
}

void MainWindow::stashAll()
{
    if (!m_git)
        return;
    const QString name = ask(tr("Stash all changes"), tr("Name for this stash:"));
    if (!name.isEmpty())
        act({"stash", "push", "--include-untracked", "-m", name}, {}, [this] { showPanel(Timeline); });
}

void MainWindow::branchMenu(QTreeWidgetItem *item, const QPoint &at)
{
    const QString name = item->data(0, NameRole).toString(), hash = item->data(0, HashRole).toString();
    const auto kind = RefKind(item->data(0, KindRole).toInt());
    const bool current = kind == Local && name == m_branch;
    QMenu menu(this);
    auto add = [&](const QString &label, Then run) { menu.addAction(label, this, [this, run] { m_refsPopup->hide(); run(); }); };
    if (!current && kind == Tag) add(tr("Check out this tag"), [=, this] { act({"switch", "--detach", name}); });
    else if (!current) add(tr("Switch to %1").arg(name), [=, this] { checkout(name, kind == Remote); });
    if (!current && !m_branch.isEmpty()) {
        add(tr("Merge into %1").arg(m_branch), [=, this] { mergeBranch(name); });
        add(tr("Rebase %1 onto this").arg(m_branch), [=, this] { rebaseOnto(name); });
    }
    add(tr("New branch from here…"), [=, this] { newBranch(name); });
    add(tr("Show in history"), [=, this] { m_search->clear(); showPanel(History); m_history->seek(QByteArray::fromHex(hash.toLatin1())); });
    add(tr("Compare with my files"), [=, this] { compareWithNow(hash); });
    if (kind == Tag) {
        menu.addSeparator();
        add(tr("Delete tag…"), [=, this] { if (confirm(tr("Delete the tag “%1” from this computer?").arg(name), tr("Delete"))) act({"tag", "-d", name}); });
    } else if (kind == Local && !current) {
        menu.addSeparator();
        add(tr("Delete branch…"), [=, this] {
            const bool merged = m_git->run({"merge-base", "--is-ancestor", name, "HEAD"}).ok();
            if (confirm(merged ? tr("Delete the branch “%1”?").arg(name)
                               : tr("“%1” has commits that are not in your current branch. Delete it anyway?").arg(name), tr("Delete")))
                act({"branch", "-D", name});
        });
    }
    menu.exec(at);
}

void MainWindow::commitMenu(const QPoint &at)
{
    const QModelIndex i = m_historyView->indexAt(at);
    const Commit *c = i.isValid() ? m_history->commit(i.row()) : nullptr;
    if (!c)
        return;
    const QString hash = QString::fromLatin1(c->hash.toHex());
    QMenu menu(this);
    auto add = [&](const QString &label, Then run) { menu.addAction(label, this, run); };
    add(tr("New branch from here…"), [=, this] { newBranch(hash); });
    add(tr("Tag this commit…"), [=, this] {
        const QString name = ask(tr("New tag"), tr("Tag name:"));
        if (!name.isEmpty()) act({"tag", "--no-sign", name, hash});
    });
    add(tr("Check out this commit"), [=, this] { act({"switch", "--detach", hash}); });
    menu.addSeparator();
    add(tr("Cherry-pick onto current branch"), [=, this] { act({"cherry-pick", hash}); });
    add(tr("Revert this commit"), [=, this] { act({"revert", "--no-edit", hash}); });
    if (!m_branch.isEmpty())
        add(tr("Move %1 back to here, keeping files…").arg(m_branch), [=, this] {
            if (confirm(tr("Move “%1” to this commit? Later commits leave the branch, and their changes stay in your files as unstaged changes.").arg(m_branch), tr("Move branch")))
                act({"reset", "-q", "--mixed", hash});
        });
    menu.addSeparator();
    add(tr("Compare with my files"), [=, this] { compareWithNow(hash); });
    add(tr("Copy commit ID"), [=] { QApplication::clipboard()->setText(hash); });
    menu.exec(m_historyView->viewport()->mapToGlobal(at));
}

void MainWindow::changesMenu(const QPoint &at)
{
    auto *item = m_changes->itemAt(at);
    const int group = item ? item->data(0, GroupRole).toInt() : NoGroup;
    if (group == NoGroup)
        return;
    const QString path = item->data(0, PathRole).toString();
    QMenu menu(this);
    if (group == Conflicts) {
        menu.addAction(tr("Open merge editor"), this, [=, this] { openMerge(path); });
    } else {
        if (group == UnstagedFiles) {
            menu.addAction(tr("Stage"), this, [=, this] { act({"add", "-A", "--", path}); });
            const auto s = statusOf(path);
            menu.addAction(tr("Discard…"), this, [=, this] { discardFile(path, s && s->unstaged == '?'); });
        } else {
            menu.addAction(tr("Unstage"), this, [=, this] { act({"reset", "-q", "--", path}); });
        }
        menu.addAction(tr("Edit file"), this, [=, this] { openFile({FileSource::Working, path, {}, {}}, FilePage::Edit, true); });
    }
    menu.addAction(tr("File history"), this, [=, this] { showFileHistory(path); });
    menu.exec(m_changes->viewport()->mapToGlobal(at));
}

void MainWindow::savedMenu(const QPoint &at)
{
    auto *item = m_saved->itemAt(at);
    const auto kind = item ? RefKind(item->data(0, KindRole).toInt()) : NoRef;
    if (kind == NoRef)
        return;
    const QString ref = item->data(0, PathRole).toString(), hash = item->data(0, HashRole).toString(), name = item->data(0, NameRole).toString();
    // A stash's number shifts as others come and go, so check it first.
    auto onStash = [=, this](const QStringList &args) {
        if (text(m_git->run({"rev-parse", "--verify", "--quiet", ref}).out) == hash) act(args);
        else { fail(tr("The stash list changed. Please try again.")); refresh(); }
    };
    QMenu menu(this);
    if (kind == SavePoint) {
        menu.addAction(tr("Go back to here"), this, [=, this] { goBack(hash, name); });
        menu.addAction(tr("Name and keep…"), this, [=, this] {
            const QString title = ask(tr("Name and keep"), tr("Name for this moment:"));
            if (title.isEmpty()) return;
            whenIdle([=, this] {
                runCheckpoint(tr("Saving"), [dir = m_git->workDir(), ref, title] { return checkpoint::rename(dir, ref, title); },
                              [this](const checkpoint::Result &r) { if (!r.ok) fail(r.error); });
            });
        });
        menu.addAction(tr("New branch from here…"), this, [=, this] {
            const QString b = ask(tr("New branch"), tr("Name of the new branch:"));
            if (!b.isEmpty()) act({"branch", "--no-track", b, hash}, {}, [this, b] { say(tr("Created %1").arg(b)); });
        });
        menu.addSeparator();
        menu.addAction(tr("Delete…"), this, [=, this] {
            if (confirm(tr("Delete “%1” from the timeline? This cannot be undone.").arg(name), tr("Delete"))) act({"update-ref", "-d", ref, hash});
        });
    } else {
        menu.addAction(tr("Apply and keep"), this, [=] { onStash({"stash", "apply", ref}); });
        menu.addAction(tr("Apply and remove"), this, [=] { onStash({"stash", "pop", ref}); });
        menu.addSeparator();
        menu.addAction(tr("Delete stash…"), this, [=, this] {
            if (confirm(tr("Delete the stash “%1”? This cannot be undone.").arg(name), tr("Delete"))) onStash({"stash", "drop", ref});
        });
    }
    menu.exec(m_saved->viewport()->mapToGlobal(at));
}

void MainWindow::compareWithNow(const QString &commit)
{
    m_saved->setCurrentItem(nullptr);
    m_compare = commit;
    m_compareListed = false;
    showPanel(Timeline);
}

void MainWindow::showFileHistory(const QString &path)
{
    showPanel(History);
    m_search->setText("file:" + path);
    emit m_search->returnPressed();
}

void MainWindow::quickOpenFile()
{
    QList<QuickOpen::Item> items;
    for (const QString &p : m_tree->paths())
        items.append({p, {}, [this, p] { openFile({FileSource::Working, p, {}, {}}, FilePage::Edit, true); }});
    (new QuickOpen(tr("Go to file"), items, this))->show();
}

void MainWindow::commandPalette()
{
    QList<QuickOpen::Item> items;
    for (QAction *a : m_commands)
        items.append({a->text(), a->shortcut().toString(QKeySequence::NativeText), [a] { a->trigger(); }});
    for (int g = 0; g < m_refs->topLevelItemCount(); ++g)
        for (int i = 0; i < m_refs->topLevelItem(g)->childCount(); ++i) {
            auto *r = m_refs->topLevelItem(g)->child(i);
            const QString name = r->data(0, NameRole).toString();
            const int kind = r->data(0, KindRole).toInt();
            if (kind != Tag && name != m_branch)
                items.append({tr("Switch to %1").arg(name), {}, [=, this] { checkout(name, kind == Remote); }});
        }
    (new QuickOpen(tr("Type a command or branch"), items, this))->show();
}
