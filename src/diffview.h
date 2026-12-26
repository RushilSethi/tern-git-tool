#pragma once
#include "diff.h"
#include "syntax.h"
#include <QAbstractScrollArea>
#include <QFont>

// Draws only the visible rows straight from the parsed diff.
class DiffView : public QAbstractScrollArea {
    Q_OBJECT
public:
    enum Mode { ReadOnly, Unstaged, Untracked, Staged };
    enum Layout { Hunks, Full, Split }; // Full and Split expect whole-file context
    struct Counts { int added = 0, removed = 0, changed = 0; };
    explicit DiffView(QWidget *parent = nullptr);
    void setDiff(const FileDiff &file, Mode mode, Layout layout = Hunks, const QString &path = {}, bool keepScroll = false);
    void setMessage(const QString &text);
    QString message() const { return m_message; }
    const FileDiff &file() const { return m_file; }
    Mode mode() const { return m_mode; }
    Layout shownAs() const { return m_layout; }
    Counts counts() const { return m_counts; }
    LineSet selection() const;
    void selectRows(int from, int to);
    void step(int direction); // to the next or previous change
    QFont codeFont() const { return m_font; }
    // Buttons act on a group: a hunk in Hunks, one run of changes otherwise.
    int groups() const { return int(m_groups.size()); }
    QRect buttonRect(int group, bool discard) const; // in viewport coordinates
signals:
    void applyRequested(const LineSet &lines);
    void discardRequested(const LineSet &lines);
protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
private:
    struct Row { int hunk, a, b, group; bool header; }; // a: line (left in Split), b: right line in Split
    struct Group { int hunk, first, last, row, lastRow; }; // changed lines first..last
    void build();
    void updateBars();
    int rowAt(int y) const;
    int rowHeight() const;
    int gutter() const;
    int textWidth() const;
    LineSet target(int group) const;
    QString buttonText(int group, bool discard) const;
    void drawLine(QPainter &p, const QRect &r, const Row &row, int line, bool left) const;
    QFont m_font;
    FileDiff m_file;
    Mode m_mode = ReadOnly;
    Layout m_layout = Hunks;
    syntax::Lang m_lang = syntax::Plain;
    QString m_message;
    QList<Row> m_rows;
    QList<Group> m_groups;
    QList<QList<int>> m_partner; // per hunk and line: its counterpart, or -1
    QList<QList<char>> m_state;  // lexer state before each line; empty when too long
    Counts m_counts;
    int m_anchor = -1, m_current = -1;
    int m_longest = 0;
};
