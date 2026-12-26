#pragma once
#include "codeedit.h"
#include "git.h"
#include "merge3.h"
#include <QHash>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>

class MergeGutter;

// Yours on the left, the editable result in the middle, theirs on the right.
// The result starts as the common ancestor and changes are brought in from
// either side.
class MergePage : public QWidget {
    Q_OBJECT
public:
    enum Side { Ours = 0, Theirs = 1 };
    enum State : char { None, Pending, Applied, Ignored };
    struct Chunk {
        MergeChunk c;
        int start, count;  // where it is now in the result
        State state[2];
    };
    MergePage(Git *git, const QString &path, const QString &oursName, const QString &theirsName, QWidget *parent = nullptr);
    QString path() const { return m_path; }
    bool isTextMerge() const { return m_text; }
    int remaining() const;
    int conflicts() const;
    void autoMerge(); // every change that does not conflict
    void takeAll(Side side);
    void accept(int chunk, Side side);
    void ignore(int chunk, Side side);
    void step(int direction);
    QByteArray result() const;
    CodeEdit *editor() const { return m_result; }
    const QList<Chunk> &chunks() const { return m_chunks; }
    CodeEdit *pane(Side s) const { return m_side[s]; }
    std::function<bool(const QString &, const QString &)> confirm;
signals:
    void resolved(const QList<QStringList> &commands); // to run in order; the file is already written
    void failed(const QString &why);
protected:
    bool eventFilter(QObject *o, QEvent *e) override;
private:
    struct Snap { QList<Chunk> chunks; bool empty; };
    void load();
    void buildChoice();
    void replace(int start, int count, const QStringList &lines);
    void track(int pos, int removed, int added);
    void remember();
    void undoRedo(bool undo);
    void changed();
    void sync(CodeEdit *from);
    int mapLine(int line, int from, int to) const; // 0 ours, 1 theirs, 2 result
    int lineCount() const { return m_empty ? 0 : m_result->blockCount(); }
    void finish();

    Git *m_git;
    QString m_path;
    bool m_text = false, m_have[3] = {};
    bool m_crlf = false, m_finalNewline = true;
    TextLines m_base, m_lines[2];
    QList<Chunk> m_chunks;
    CodeEdit *m_side[2], *m_result;
    MergeGutter *m_gutter[2];
    QStackedWidget *m_stack;
    QWidget *m_choice;
    QLabel *m_count;
    QPushButton *m_auto;
    // By undo depth of the text. Ignoring a change alters no text, so one
    // depth can hold several states, undone one by one.
    QHash<int, QList<Snap>> m_snaps;
    int m_depth = -1;
    bool m_grouping = false;
    bool m_empty = false;     // the result has no lines at all
    bool m_own = false, m_syncing = false;
    int m_blocks = 1;
};

// Joins a side to the result and holds the accept and ignore buttons.
class MergeGutter : public QWidget {
public:
    MergeGutter(MergePage *page, MergePage::Side side);
    QRect button(int chunk, bool accept) const;
protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
private:
    MergePage *m_page;
    MergePage::Side m_which;
};
