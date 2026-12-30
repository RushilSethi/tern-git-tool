#pragma once
#include "checkpoint.h"
#include "commitmodel.h"
#include "filepage.h"
#include "filetree.h"
#include "git.h"
#include "helppage.h"
#include "mergepage.h"
#include "quickopen.h"
#include "updater.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>

class QThread;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    enum Panel { Files, Changes, History, Timeline };
    MainWindow();
    ~MainWindow() override;
    bool openRepository(const QString &path, QString *error = nullptr);
    // Asks for a folder and opens it; a folder without Git can be made a repository.
    void chooseRepository();
    void openOrOffer(const QString &path); // says what is wrong if it cannot be opened
    void refresh();
    void fail(const QString &what); // shown above the editor; empty hides it
    void showPanel(Panel p);
    FilePage *openFile(const FileSource &source, FilePage::View view, bool keepTab);
    FilePage *currentPage() const;
    MergePage *openMerge(const QString &path);

    HelpPage *showHelp();

    void savePoint(const QString &title = {});
    void goBack(const QString &commit, const QString &name);
    void checkForUpdates(bool quiet = false); // quiet: only speaks up when there is one
    void setUpdater(Updater *u); // takes ownership
    void setCheckOnStart(bool on);
    void showCrash(const QString &log);
    void undo(); // the last thing that offered it
    // Saves on its own once files have changed and then settled.
    void setAutoSave(bool on);
    bool autoSave() const { return m_autoSave; }
    void setWatchInterval(int ms) { m_watchEvery = ms; m_watch->start(ms); }
    void checkout(const QString &ref, bool remote);
    void mergeBranch(const QString &ref);
    void rebaseOnto(const QString &ref);
    void fetch();
    void pull();
    void push();
    void stashAll();
    bool isBusy() const { return m_busy; }
    bool hasRepository() const { return m_git; }

    // Asks before anything that cannot be undone; tests replace these.
    std::function<bool(const QString &question, const QString &button)> confirm;
    std::function<QString(const QString &title, const QString &label)> ask; // empty when cancelled
    std::function<QString()> pickFolder;
signals:
    void repositoryOpened(const QString &path);
    void autoSaveChanged(bool on);
    void checkOnStartChanged(bool on);
    void restartRequested(); // after closing
protected:
    void changeEvent(QEvent *) override;
    void closeEvent(QCloseEvent *) override;
private:
    using Then = std::function<void()>;
    void buildTop();
    void buildPanels();
    void loadRefs();
    void loadHistory();
    void loadStatus();
    void loadFiles();
    void loadSaved();
    void loadComparison();
    void fillChanges();
    void updateOperation();
    void updateButtons();
    void showCommit(const QString &hash);
    void openItem(QTreeWidgetItem *item, bool keepTab);
    bool saveAll();
    bool closeTab(int index);
    void act(const QStringList &args, const QByteArray &input = {}, Then then = {}, const QString &label = {});
    void actAll(QList<QStringList> commands, Then then = {});
    void runCheckpoint(const QString &label, std::function<checkpoint::Result()> work,
                       std::function<void(const checkpoint::Result &)> then);
    void setBusy(bool busy, const QString &label = {});
    void say(const QString &what, Then undo = {}); // a short confirmation
    void offer(const QString &what, const QString &button, Then run); // a message with something to do about it
    void offerCreate(const QString &path);
    void whenIdle(Then run); // now, or once whatever is running has finished
    void runWaiting();
    void afterSaving(Then run); // makes a save point first, so `run` can be undone
    void look(); // one round of watching for changes
    QString tooBig() const; // why saving by itself is not a good idea right now
    void updateNow();
    Then offerUndo(const QString &path);
    void applyLines(FilePage *page, const LineSet &lines, bool discard);
    void discardFile(const QString &path, bool untracked);
    void commit();
    void branchMenu(QTreeWidgetItem *item, const QPoint &at);
    void commitMenu(const QPoint &at);
    void savedMenu(const QPoint &at);
    void changesMenu(const QPoint &at);
    void newBranch(const QString &from);
    void compareWithNow(const QString &commit);
    void showFileHistory(const QString &path);
    void quickOpenFile();
    void commandPalette();
    QAction *command(const QString &text, const QList<QKeySequence> &keys, Then run);
    std::optional<StatusEntry> statusOf(const QString &path) const;
    QString operation() const; // merge, rebase, cherry-pick, revert or empty

    Updater *m_updater = nullptr;
    bool m_quietCheck = false, m_checkOnStart = false;
    Git *m_git = nullptr;
    QString m_gitDir, m_branch;
    QList<StatusEntry> m_status;

    QPushButton *m_branchButton, *m_pull, *m_push, *m_quick, *m_stop;
    QAction *m_stopAction; // a toolbar shows and hides its widgets through these
    QLabel *m_repo, *m_notice, *m_operationText;
    QWidget *m_noticeBar, *m_operationBar;
    QPushButton *m_continue, *m_skip, *m_abort;
    QButtonGroup *m_strip;
    QStackedWidget *m_panels;
    QTabWidget *m_tabs;

    FileTree *m_tree;
    QTreeWidget *m_changes;
    QPlainTextEdit *m_message;
    QCheckBox *m_amend;
    QPushButton *m_commit, *m_stageAll;
    CommitModel *m_history;
    QListView *m_historyView;
    QLineEdit *m_search;
    QLabel *m_commitInfo;
    QTreeWidget *m_commitFiles;
    QTreeWidget *m_saved, *m_savedFiles;
    QTreeWidgetItem *m_now = nullptr;
    QCheckBox *m_autoBox;
    QLineEdit *m_savedName;
    QLabel *m_savedInfo;
    QPushButton *m_restoreAll;
    QPushButton *m_undo;
    Then m_undoRun, m_offerRun;
    QPushButton *m_offer;
    QString m_undoPoint;
    QTimer *m_watch;
    int m_watchEvery = 4000;
    bool m_autoSave = true, m_looking = false;
    QByteArray m_seen, m_kept; // the state of the files when last looked at, and when last saved
    QString m_autoError;
    QWidget *m_refsPopup;
    QTreeWidget *m_refs;
    QLineEdit *m_refsFilter;

    QList<QAction *> m_commands;
    QPointer<FilePage> m_preview; // replaced by the next file looked at
    FilePage::View m_diffView = FilePage::Full;
    QStringList m_historyFilter;
    QString m_shown;     // commit selected in the history
    QString m_compare;   // save point, stash or commit being compared with the files now
    bool m_compareListed = false; // chosen from the timeline
    QProcess *m_process = nullptr;
    QThread *m_thread = nullptr;
    QList<Then> m_waiting;
    bool m_busy = false, m_fresh = false;
    int m_filesTicket = 0, m_statusTicket = 0, m_compareTicket = 0;
    QByteArray m_refState, m_savedState;
};
