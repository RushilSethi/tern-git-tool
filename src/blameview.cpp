#include "blameview.h"
#include "theme.h"
#include <QDateTime>
#include <QFontDatabase>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <algorithm>

BlameView::BlameView(QWidget *parent) : QAbstractScrollArea(parent)
{
    m_font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    m_font.setPointSizeF(font().pointSizeF());
    setFrameShape(NoFrame);
}

void BlameView::setBlame(const QByteArray &raw)
{
    const int keep = verticalScrollBar()->value();
    m_lines.clear();
    m_info.clear();
    m_longest = 0;
    QByteArray hash;
    qsizetype pos = 0;
    while (pos < raw.size()) {
        qsizetype nl = raw.indexOf('\n', pos);
        if (nl < 0) nl = raw.size();
        const QByteArray l = raw.mid(pos, nl - pos);
        pos = nl + 1;
        if (l.startsWith('\t')) {
            m_lines.append({hash, l.mid(1)});
            m_longest = std::max<int>(m_longest, int(std::min<qsizetype>(l.size(), 5000)));
            hash.clear();
        } else if (hash.isEmpty()) {
            hash = l.left(l.indexOf(' '));
        } else if (l.startsWith("author ")) {
            m_info[hash].author = QString::fromUtf8(l.mid(7));
        } else if (l.startsWith("author-time ")) {
            m_info[hash].date = QDateTime::fromSecsSinceEpoch(l.mid(12).toLongLong()).toString("d MMM yyyy");
        } else if (l.startsWith("summary ")) {
            m_info[hash].subject = QString::fromUtf8(l.mid(8));
        }
    }
    updateBars();
    verticalScrollBar()->setValue(keep);
    viewport()->update();
}

void BlameView::updateBars()
{
    const QFontMetrics fm(m_font);
    const int page = std::max(1, viewport()->height() / (fm.height() + 4));
    verticalScrollBar()->setPageStep(page);
    verticalScrollBar()->setRange(0, std::max(0, lineCount() - page));
    horizontalScrollBar()->setRange(0, std::max(0, m_longest + 42 - viewport()->width() / std::max(1, fm.horizontalAdvance('0'))));
}

void BlameView::resizeEvent(QResizeEvent *) { updateBars(); }

void BlameView::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), theme::base);
    p.setFont(m_font);
    const auto fm = p.fontMetrics();
    const int rh = fm.height() + 4, cw = fm.horizontalAdvance('0'), side = cw * 34;
    const int first = verticalScrollBar()->value();
    p.fillRect(0, 0, side, viewport()->height(), theme::panel);
    for (int i = first; i < lineCount() && (i - first) * rh < viewport()->height(); ++i) {
        const int y = (i - first) * rh, base = y + 2 + fm.ascent();
        const Line &l = m_lines[i];
        if (i == first || m_lines[i - 1].hash != l.hash) {
            const Info info = m_info.value(l.hash);
            const bool local = l.hash.count('0') == l.hash.size();
            p.fillRect(0, y, viewport()->width(), 1, theme::line);
            p.setPen(local ? theme::coral : theme::text);
            p.drawText(8, base, fm.elidedText(local ? tr("Not committed") : info.author, Qt::ElideRight, cw * 19));
            p.setPen(theme::muted);
            if (!local) p.drawText(QRect(0, y, side - cw, rh), Qt::AlignRight | Qt::AlignVCenter, info.date);
        }
        p.setPen(theme::muted);
        p.drawText(QRect(side, y, cw * 6, rh), Qt::AlignRight | Qt::AlignVCenter, QString::number(i + 1));
        p.setPen(theme::text);
        p.drawText(side + cw * 8, base, QString::fromUtf8(l.text.left(5000)).replace('\t', "    ").mid(horizontalScrollBar()->value()));
    }
}

void BlameView::mousePressEvent(QMouseEvent *e)
{
    const QFontMetrics fm(m_font);
    const int line = verticalScrollBar()->value() + int(e->position().y()) / (fm.height() + 4);
    const QByteArray hash = m_lines.value(line).hash;
    if (e->position().x() < fm.horizontalAdvance('0') * 34 && !hash.isEmpty() && hash.count('0') != hash.size())
        emit commitClicked(QString::fromLatin1(hash));
}
