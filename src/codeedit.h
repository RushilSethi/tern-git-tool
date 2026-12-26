#pragma once
#include "syntax.h"
#include <QPlainTextEdit>
#include <QSyntaxHighlighter>

// A plain text editor with line numbers, syntax colours and coloured bands.
class CodeEdit : public QPlainTextEdit {
    Q_OBJECT
public:
    struct Band { int line, count; QColor color; }; // count 0 draws a thin rule
    explicit CodeEdit(QWidget *parent = nullptr);
    void setLanguage(const QString &path);
    void setBands(const QList<Band> &bands) { m_bands = bands; viewport()->update(); }
    int lineTop(int line) const; // y in the viewport, also for lines out of view
    int firstLine() const { return firstVisibleBlock().blockNumber(); }
    // The exact text. toPlainText() would turn non-breaking spaces into spaces.
    static QString rawText(const QTextDocument *doc);
protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;
private:
    void place();
    QWidget *m_numbers;
    QSyntaxHighlighter *m_colors;
    QList<Band> m_bands;
};
