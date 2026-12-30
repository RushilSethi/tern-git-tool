#include "diffview.h"
#include "theme.h"
#include <QClipboard>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <algorithm>

static constexpr int kLongLine = 20000;
static constexpr int kRuler = 10;

static QString shown(const QByteArray &raw, qsizetype limit = kLongLine)
{
    QString s = QString::fromUtf8(raw.left(limit));
    if (s.endsWith('\r'))
        s.chop(1);
    if (!s.contains('\t'))
        return s;
    QString out;
    for (QChar c : s) {
        if (c == '\t')
            out += QString(4 - out.size() % 4, ' ');
        else
            out += c;
    }
    return out;
}

DiffView::DiffView(QWidget *parent) : QAbstractScrollArea(parent)
{
    // Kept here because the application style sheet resets widget fonts.
    m_font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    m_font.setPointSizeF(font().pointSizeF());
    setFrameShape(NoFrame);
    setFocusPolicy(Qt::StrongFocus);
}

int DiffView::rowHeight() const { return QFontMetrics(m_font).height() + 4; }

int DiffView::gutter() const
{
    int last = 1;
    if (!m_file.hunks.isEmpty()) {
        const Hunk &h = m_file.hunks.last();
        last = std::max(h.oldStart + h.oldCount, h.newStart + h.newCount);
    }
    const int digits = std::max<int>(3, int(QString::number(last).size()));
    const int cw = QFontMetrics(m_font).horizontalAdvance('0');
    return m_layout == Split ? cw * (digits + 3) + 8 : cw * (digits * 2 + 5) + 8;
}

int DiffView::textWidth() const
{
    const int w = viewport()->width() - (m_layout == Hunks ? 0 : kRuler);
    return (m_layout == Split ? w / 2 : w) - gutter();
}

void DiffView::setMessage(const QString &text)
{
    m_file = {};
    m_rows.clear();
    m_groups.clear();
    m_partner.clear();
    m_state.clear();
    m_counts = {};
    m_mode = ReadOnly;
    m_message = text;
    m_anchor = m_current = -1;
    m_longest = 0;
    updateBars();
    viewport()->update();
}

// How alike two lines are, by shared start and end.
static bool similar(const QByteArray &x, const QByteArray &y)
{
    const QByteArray a = x.trimmed(), b = y.trimmed();
    const qsizetype n = std::min(a.size(), b.size()), m = std::max(a.size(), b.size());
    if (m == 0)
        return true;
    qsizetype p = 0, s = 0;
    while (p < n && a[p] == b[p]) ++p;
    while (s < n - p && a[a.size() - 1 - s] == b[b.size() - 1 - s]) ++s;
    return (p + s) * 5 >= m * 2;
}

void DiffView::setDiff(const FileDiff &file, Mode mode, Layout layout, const QString &path, bool keepScroll)
{
    const int y = verticalScrollBar()->value(), x = horizontalScrollBar()->value();
    setMessage({});
    m_file = file;
    m_mode = mode;
    m_layout = layout;
    m_lang = syntax::langFor(path);
    qsizetype total = 0;
    for (const Hunk &h : file.hunks) {
        const auto &lines = h.lines;
        total += lines.size();
        QList<int> partner(lines.size(), -1);
        for (int i = 0; i < lines.size();) {
            m_longest = std::max<int>(m_longest, int(std::min<qsizetype>(lines[i].text.size(), kLongLine)));
            if (lines[i].kind == DiffLine::Context) { ++i; continue; }
            int a = i;
            while (a < lines.size() && lines[a].kind == DiffLine::Del) ++a;
            int b = a;
            while (b < lines.size() && lines[b].kind == DiffLine::Add) ++b;
            for (int k = i; k < b; ++k)
                m_longest = std::max<int>(m_longest, int(std::min<qsizetype>(lines[k].text.size(), kLongLine)));
            // A removed line and an added one like it count as one changed line.
            const bool even = a - i == b - a, small = (a - i) <= 300 && (b - a) <= 300;
            int next = a;
            for (int d = i; d < a && next < b; ++d) {
                int hit = -1;
                if (even)
                    hit = a + d - i;
                else if (small)
                    for (int k = next; k < b && hit < 0; ++k)
                        if (similar(lines[d].text, lines[k].text)) hit = k;
                if (hit < 0)
                    continue;
                partner[d] = hit;
                partner[hit] = d;
                next = hit + 1;
                ++m_counts.changed;
            }
            i = b;
        }
        for (int i = 0; i < lines.size(); ++i) {
            m_counts.added += lines[i].kind == DiffLine::Add && partner[i] < 0;
            m_counts.removed += lines[i].kind == DiffLine::Del && partner[i] < 0;
        }
        m_partner.append(partner);
    }
    if (m_lang != syntax::Plain && total <= 60000)
        for (const Hunk &h : file.hunks) {
            QList<char> before;
            int oldState = 0, newState = 0;
            for (const DiffLine &l : h.lines) {
                before.append(char(l.kind == DiffLine::Del ? oldState : newState));
                const QString text = shown(l.text);
                if (l.kind != DiffLine::Add) syntax::lex(text, m_lang, oldState);
                if (l.kind == DiffLine::Context) newState = oldState;
                else if (l.kind == DiffLine::Add) syntax::lex(text, m_lang, newState);
            }
            m_state.append(before);
        }
    build();
    if (m_rows.isEmpty())
        m_message = file.binary ? tr("Binary file: no text diff to show")
                                : tr("No text changes (file mode or empty file)");
    updateBars();
    verticalScrollBar()->setValue(keepScroll ? y : 0);
    horizontalScrollBar()->setValue(keepScroll ? x : 0);
    if (!keepScroll && layout != Hunks && !m_groups.isEmpty())
        verticalScrollBar()->setValue(m_groups[0].row - 4);
}

void DiffView::build()
{
    for (int h = 0; h < m_file.hunks.size(); ++h) {
        const auto &lines = m_file.hunks[h].lines;
        if (m_layout == Hunks) {
            m_groups.append({h, 0, int(lines.size()) - 1, int(m_rows.size()), 0});
            m_rows.append({h, -1, -1, int(m_groups.size()) - 1, true});
        }
        for (int i = 0; i < lines.size();) {
            if (lines[i].kind == DiffLine::Context) {
                m_rows.append({h, i, m_layout == Split ? i : -1, -1, false});
                ++i;
                continue;
            }
            int end = i;
            while (end < lines.size() && lines[end].kind != DiffLine::Context) ++end;
            if (m_layout != Hunks)
                m_groups.append({h, i, end - 1, int(m_rows.size()), 0});
            const int g = int(m_groups.size()) - 1;
            if (m_layout == Split) {
                int add = i;
                while (add < end && lines[add].kind == DiffLine::Del) ++add;
                int d = i;
                const int dels = add;
                while (d < dels || add < end) {
                    const int pd = d < dels ? m_partner[h][d] : -1, pa = add < end ? m_partner[h][add] : -1;
                    if (d < dels && pd < 0) {
                        // Unmatched lines still share a row when both sides have one.
                        const bool both = add < end && pa < 0;
                        m_rows.append({h, d++, both ? add++ : -1, g, false});
                    } else if (add < end && pa < 0) {
                        m_rows.append({h, -1, add++, g, false});
                    } else {
                        m_rows.append({h, d++, add++, g, false});
                    }
                }
            } else {
                for (int k = i; k < end; ++k)
                    m_rows.append({h, k, -1, g, false});
            }
            i = end;
        }
        if (m_layout == Hunks)
            m_groups.last().lastRow = int(m_rows.size()) - 1;
    }
    if (m_layout != Hunks)
        for (int r = 0; r < m_rows.size(); ++r)
            if (m_rows[r].group >= 0) m_groups[m_rows[r].group].lastRow = r;
}

void DiffView::updateBars()
{
    const int page = std::max(1, viewport()->height() / rowHeight());
    verticalScrollBar()->setPageStep(page);
    verticalScrollBar()->setRange(0, std::max(0, int(m_rows.size()) - page));
    const int cols = std::max(1, textWidth() / std::max(1, QFontMetrics(m_font).horizontalAdvance('0')));
    horizontalScrollBar()->setPageStep(cols);
    horizontalScrollBar()->setRange(0, std::max(0, m_longest + 4 - cols));
}

void DiffView::resizeEvent(QResizeEvent *) { updateBars(); }

int DiffView::rowAt(int y) const
{
    const int r = verticalScrollBar()->value() + y / rowHeight();
    return y >= 0 && r < m_rows.size() ? r : -1;
}

LineSet DiffView::selection() const
{
    LineSet s;
    if (m_anchor < 0)
        return s;
    for (int i = std::min(m_anchor, m_current); i <= std::max(m_anchor, m_current); ++i) {
        const Row &r = m_rows[i];
        for (int line : {r.a, r.b})
            if (line >= 0 && m_file.hunks[r.hunk].lines[line].kind != DiffLine::Context)
                s.insert({r.hunk, line});
    }
    return s;
}

void DiffView::selectRows(int from, int to)
{
    const int last = int(m_rows.size()) - 1;
    m_anchor = std::clamp(from, -1, last);
    m_current = std::clamp(to, -1, last);
    viewport()->update();
}

void DiffView::step(int direction)
{
    if (m_groups.isEmpty())
        return;
    const int here = verticalScrollBar()->value() + 4;
    int to = -1;
    if (direction > 0) {
        for (const Group &g : m_groups)
            if (g.row > here) { to = g.row; break; }
    } else {
        for (const Group &g : m_groups)
            if (g.row < here) to = g.row;
    }
    if (to >= 0)
        verticalScrollBar()->setValue(to - 4);
}

// A group's buttons act on the selection when it touches that group.
LineSet DiffView::target(int group) const
{
    const Group &g = m_groups[group];
    const LineSet s = selection();
    for (const LineRef &r : s)
        if (r.first == g.hunk && r.second >= g.first && r.second <= g.last)
            return s;
    LineSet all;
    for (int i = g.first; i <= g.last; ++i)
        if (m_file.hunks[g.hunk].lines[i].kind != DiffLine::Context)
            all.insert({g.hunk, i});
    return all;
}

QString DiffView::buttonText(int group, bool discard) const
{
    if (m_mode == ReadOnly || (discard && m_mode != Unstaged))
        return {};
    const QString verb = discard ? tr("Discard") : m_mode == Staged ? tr("Unstage") : tr("Stage");
    const Group &g = m_groups[group];
    const LineSet s = selection();
    const bool lines = std::any_of(s.begin(), s.end(), [&](const LineRef &r) {
        return r.first == g.hunk && r.second >= g.first && r.second <= g.last;
    });
    if (lines)
        return verb + (s.size() == 1 ? tr(" 1 line") : tr(" %1 lines").arg(s.size()));
    return m_layout == Hunks ? tr("%1 hunk").arg(verb) : verb;
}

QRect DiffView::buttonRect(int group, bool discard) const
{
    const QString text = buttonText(group, discard);
    if (text.isEmpty())
        return {};
    int right = viewport()->width() - 8 - (m_layout == Hunks ? 0 : kRuler);
    if (discard)
        right = buttonRect(group, false).left() - 6;
    const int w = QFontMetrics(m_font).horizontalAdvance(text) + 16;
    return {right - w, (m_groups[group].row - verticalScrollBar()->value()) * rowHeight() + 1, w, rowHeight() - 2};
}

void DiffView::drawLine(QPainter &p, const QRect &r, const Row &row, int line, bool left) const
{
    const auto fm = p.fontMetrics();
    const int cw = std::max(1, fm.horizontalAdvance('0')), gut = gutter(), hx = horizontalScrollBar()->value();
    if (line < 0) { // nothing on this side
        p.fillRect(r, QBrush(theme::raised.darker(125), Qt::BDiagPattern));
        return;
    }
    const DiffLine &l = m_file.hunks[row.hunk].lines[line];
    const int other = m_partner[row.hunk][line];
    const bool add = l.kind == DiffLine::Add, del = l.kind == DiffLine::Del;
    if (add || del)
        p.fillRect(r, add ? theme::addBg : theme::delBg);
    const int base = r.top() + 2 + fm.ascent(), x0 = r.left() + gut + 4 - hx * cw;
    p.save();
    p.setClipRect(QRect(r.left() + gut, r.top(), r.width() - gut, r.height()), Qt::IntersectClip);
    if (other >= 0) {
        const QByteArray &o = m_file.hunks[row.hunk].lines[other].text;
        const WordSpan s = del ? wordSpan(l.text, o) : wordSpan(o, l.text);
        const int at = del ? s.aStart : s.bStart, len = del ? s.aLen : s.bLen;
        if (len > 0 && len < l.text.size() && at + len < kLongLine) {
            const int a = fm.horizontalAdvance(shown(l.text.left(at)));
            const int b = fm.horizontalAdvance(shown(l.text.left(at + len)));
            p.fillRect(x0 + a, r.top(), b - a, r.height(), add ? theme::addWord : theme::delWord);
        }
    }
    const QString s = shown(l.text);
    const int cols = (r.width() - gut) / cw + 2;
    p.setPen(theme::text);
    p.drawText(r.left() + gut + 4, base, s.mid(hx, cols));
    if (!m_state.isEmpty()) {
        int state = m_state[row.hunk][line];
        for (const auto &span : syntax::lex(s, m_lang, state)) {
            const int from = std::max(span.start, hx), to = std::min(span.start + span.len, hx + cols);
            if (from >= to)
                continue;
            // Painted over the plain text; same glyphs, so only the colour changes.
            p.setPen(theme::syntax[span.token]);
            p.drawText(x0 + fm.horizontalAdvance(s.left(from)), base, s.mid(from, to - from));
        }
    }
    if (l.noEol) {
        p.setPen(theme::muted);
        p.drawText(x0 + fm.horizontalAdvance(s) + cw, base, tr("(no newline at end)"));
    }
    p.restore();
    const QColor mark = other >= 0 ? theme::amber : add ? theme::addFg : del ? theme::delFg : theme::muted;
    p.setPen(mark);
    const bool split = m_layout == Split;
    const int numW = split ? gut - 8 - cw * 2 : (gut - 8 - cw * 2) / 2;
    auto number = [&](int n, int x) {
        if (n) p.drawText(QRect(r.left() + x, r.top(), numW, r.height()), Qt::AlignRight | Qt::AlignVCenter, QString::number(n));
    };
    if (split) {
        number(left ? l.oldNo : l.newNo, 0);
    } else {
        number(l.oldNo, 0);
        number(l.newNo, numW);
    }
    if (add || del)
        p.drawText(r.left() + gut - cw - 4, base, other >= 0 ? "~" : add ? "+" : "-");
}

void DiffView::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), theme::base);
    if (m_rows.isEmpty()) {
        p.setPen(theme::muted);
        p.drawText(viewport()->rect(), Qt::AlignCenter | Qt::TextWordWrap, m_message);
        return;
    }
    p.setFont(m_font);
    const auto fm = p.fontMetrics();
    const int rh = rowHeight();
    const int w = viewport()->width() - (m_layout == Hunks ? 0 : kRuler);
    const int lo = std::min(m_anchor, m_current), hi = std::max(m_anchor, m_current);
    const int first = verticalScrollBar()->value();
    const int last = std::min<int>(int(m_rows.size()), first + viewport()->height() / rh + 2);
    for (int i = first; i < last; ++i) {
        const Row &row = m_rows[i];
        const QRect r(0, (i - first) * rh, w, rh);
        if (row.header) {
            const Hunk &h = m_file.hunks[row.hunk];
            p.fillRect(r, theme::panel);
            p.setPen(theme::muted);
            p.drawText(8, r.top() + 2 + fm.ascent(), tr("Line %1").arg(h.newStart) + "   " + QString::fromUtf8(h.section));
        } else if (m_layout == Split) {
            const int half = w / 2;
            drawLine(p, QRect(0, r.top(), half - 1, rh), row, row.a, true);
            drawLine(p, QRect(half + 1, r.top(), w - half - 1, rh), row, row.b, false);
            p.fillRect(half - 1, r.top(), 2, rh, theme::line);
        } else {
            drawLine(p, r, row, row.a, false);
        }
        if (!row.header && m_anchor >= 0 && i >= lo && i <= hi) {
            QColor c = theme::coral;
            c.setAlpha(38);
            p.fillRect(r, c);
            p.fillRect(0, r.top(), 3, rh, theme::coral);
        }
        if (row.group >= 0 && m_groups[row.group].row == i)
            for (bool discard : {false, true}) {
                const QRect b = buttonRect(row.group, discard);
                if (b.isEmpty())
                    continue;
                p.setPen(Qt::NoPen);
                p.setBrush(discard ? theme::raised : theme::coral);
                p.drawRoundedRect(b, 4, 4);
                p.setPen(discard ? theme::text : theme::base);
                p.drawText(b, Qt::AlignCenter, buttonText(row.group, discard));
            }
    }
    if (m_layout == Hunks)
        return;
    // Where the changes are in the whole file.
    const QRect ruler(w, 0, kRuler, viewport()->height());
    p.fillRect(ruler, theme::panel);
    const double scale = double(ruler.height()) / double(std::max<qsizetype>(m_rows.size(), viewport()->height() / rh));
    for (const Group &g : m_groups) {
        bool added = false, removed = false;
        for (int l = g.first; l <= g.last; ++l) {
            added |= m_file.hunks[g.hunk].lines[l].kind == DiffLine::Add;
            removed |= m_file.hunks[g.hunk].lines[l].kind == DiffLine::Del;
        }
        p.fillRect(QRectF(w + 2, g.row * scale, kRuler - 4, std::max(3.0, (g.lastRow - g.row + 1) * scale)),
                   added && removed ? theme::amber : added ? theme::addFg : theme::delFg);
    }
}

void DiffView::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const QPoint at = e->position().toPoint();
    if (m_layout != Hunks && at.x() >= viewport()->width() - kRuler && !m_rows.isEmpty()) {
        const double rows = std::max<double>(double(m_rows.size()), double(viewport()->height()) / rowHeight());
        verticalScrollBar()->setValue(int(at.y() * rows / viewport()->height()) - verticalScrollBar()->pageStep() / 2);
        return;
    }
    const int row = rowAt(at.y());
    if (row < 0) {
        selectRows(-1, -1);
        return;
    }
    if (const int g = m_rows[row].group; g >= 0 && m_groups[g].row == row) {
        if (buttonRect(g, false).contains(at)) {
            emit applyRequested(target(g));
            return;
        }
        if (buttonRect(g, true).contains(at)) {
            emit discardRequested(target(g));
            return;
        }
    }
    if (!m_rows[row].header)
        selectRows(e->modifiers() & Qt::ShiftModifier && m_anchor >= 0 ? m_anchor : row, row);
}

void DiffView::mouseMoveEvent(QMouseEvent *e)
{
    if (!(e->buttons() & Qt::LeftButton) || m_anchor < 0)
        return;
    const int row = rowAt(std::clamp(int(e->position().y()), 0, viewport()->height() - 1));
    if (row >= 0)
        selectRows(m_anchor, row);
}

void DiffView::keyPressEvent(QKeyEvent *e)
{
    const bool enter = e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter;
    if (enter && m_mode != ReadOnly && !selection().isEmpty()) {
        emit applyRequested(selection());
    } else if (e->matches(QKeySequence::Copy) && m_anchor >= 0) {
        QByteArray text;
        for (int i = std::min(m_anchor, m_current); i <= std::max(m_anchor, m_current); ++i) {
            const int line = m_rows[i].b >= 0 ? m_rows[i].b : m_rows[i].a;
            if (line >= 0)
                text += m_file.hunks[m_rows[i].hunk].lines[line].text + '\n';
        }
        QGuiApplication::clipboard()->setText(QString::fromUtf8(text));
    } else if (e->key() == Qt::Key_Escape) {
        selectRows(-1, -1);
    } else {
        QAbstractScrollArea::keyPressEvent(e);
    }
}
