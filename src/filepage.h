#pragma once
#include "blameview.h"
#include "codeedit.h"
#include "diffview.h"
#include "git.h"
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <optional>

struct FileSource {
    enum Kind { Working, Index, Commit, Range };
    Kind kind = Working;
    QString path;
    QString from, to; // Commit uses `from`; Range compares it with `to`, the files now
    QString key() const { return QString::number(kind) + '|' + path + '|' + from; }
};

// One file in the main area: editable, or one of the views of its changes.
class FilePage : public QWidget {
    Q_OBJECT
public:
    enum View { Edit, Full, Split, Hunks, Blame, ViewCount };
    using Lookup = std::function<std::optional<StatusEntry>(const QString &)>;
    FilePage(Git *git, const FileSource &source, View view, Lookup status, QWidget *parent = nullptr);
    const FileSource &source() const { return m_source; }
    void setNow(const QString &tree); // for a Range, when the files have changed
    View view() const { return m_view; }
    void setView(View v);
    void reload(); // keeps the scroll position and does nothing if unchanged
    DiffView *diff() const { return m_diff; }
    CodeEdit *editor() const { return m_edit; }
    BlameView *blame() const { return m_blame; }
    bool isDirty() const;
    bool save(QString *error);
    std::function<bool(const QString &, const QString &)> confirm;
signals:
    void linesRequested(const LineSet &lines, bool discard);
    void stageFileRequested(const QString &path, bool unstage);
    void discardFileRequested(const QString &path, bool untracked);
    void restoreRequested(const QString &commit, const QString &path);
    void commitRequested(const QString &hash);
    void historyRequested(const QString &path);
    void viewChosen(int view);
    void dirtyChanged();
    void saveRequested();
private:
    void loadEditor();
    void loadDiff();
    void loadBlame();
    void updateBar();
    QString fullPath() const;
    Git *m_git;
    FileSource m_source;
    View m_view;
    Lookup m_status;
    QStackedWidget *m_stack;
    CodeEdit *m_edit;
    DiffView *m_diff;
    BlameView *m_blame;
    QLabel *m_counts, *m_note;
    QPushButton *m_views[ViewCount], *m_prev, *m_next, *m_stage, *m_discard, *m_save, *m_history, *m_restore, *m_large;
    QByteArray m_disk;      // the file as last read or written
    bool m_loaded = false, m_crlf = false, m_bom = false, m_allowLarge = false;
    QByteArray m_lastRaw;
    QString m_lastKey;
    int m_ticket = 0;
};
