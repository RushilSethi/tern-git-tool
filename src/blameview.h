#pragma once
#include <QAbstractScrollArea>
#include <QFont>
#include <QHash>

// Who last changed each line, from `git blame --porcelain`.
class BlameView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit BlameView(QWidget *parent = nullptr);
    void setBlame(const QByteArray &porcelain);
    int lineCount() const { return int(m_lines.size()); }
    QString commitAt(int line) const { return QString::fromLatin1(m_lines.value(line).hash); }
signals:
    void commitClicked(const QString &hash);
protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
private:
    struct Line { QByteArray hash, text; };
    struct Info { QString author, date, subject; };
    void updateBars();
    QFont m_font;
    QList<Line> m_lines;
    QHash<QByteArray, Info> m_info;
    int m_longest = 0;
};
