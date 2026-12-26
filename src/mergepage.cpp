#include "mergepage.h"
#include "theme.h"
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QTextBlock>
#include <QVBoxLayout>

static QColor chunkColor(const MergeChunk &c)
{
    return c.kind == MergeChunk::Conflict ? theme::delWord : c.baseLen == 0 ? theme::addBg.lighter(125) : theme::changeBg.lighter(125);
}

MergePage::MergePage(Git *git, const QString &path, const QString &oursName, const QString &theirsName, QWidget *parent)
    : QWidget(parent), m_git(git), m_path(path)
{
    confirm = [](const QString &, const QString &) { return true; };
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    m_stack = new QStackedWidget;
    v->addWidget(m_stack);

    auto *merge = new QWidget;
    auto *mv = new QVBoxLayout(merge);
    mv->setContentsMargins(0, 0, 0, 0);
    mv->setSpacing(0);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(8, 6, 8, 6);
    bar->setSpacing(6);
    auto button = [&](const QString &text, const char *name, auto fn) {
        auto *b = new QPushButton(text);
        b->setObjectName(name);
        connect(b, &QPushButton::clicked, this, fn);
        bar->addWidget(b);
        return b;
    };
    m_auto = button(tr("Auto merge"), "autoMerge", [this] { autoMerge(); });
    m_auto->setToolTip(tr("Bring in every change from both sides that does not conflict"));
    button(tr("Previous"), "prev", [this] { step(-1); });
    button(tr("Next"), "next", [this] { step(1); });
    m_count = new QLabel;
    m_count->setContentsMargins(6, 0, 0, 0);
    bar->addWidget(m_count);
    bar->addStretch();
    button(tr("Take all left"), "takeOurs", [this] { takeAll(Ours); });
    button(tr("Take all right"), "takeTheirs", [this] { takeAll(Theirs); });
    button(tr("Finish merge"), "finishMerge", [this] { finish(); });
    mv->addLayout(bar);

    auto *names = new QHBoxLayout;
    names->setContentsMargins(8, 0, 8, 4);
    for (const QString &n : {oursName, tr("Result (editable)"), theirsName}) {
        auto *l = new QLabel(n);
        l->setTextFormat(Qt::PlainText);
        l->setAlignment(Qt::AlignCenter);
        l->setMinimumWidth(1);
        names->addWidget(l, 1);
    }
    mv->addLayout(names);

    auto *panes = new QHBoxLayout;
    panes->setSpacing(0);
    m_result = new CodeEdit;
    m_result->setObjectName("mergeResult");
    for (int s : {0, 1}) {
        m_side[s] = new CodeEdit;
        m_side[s]->setReadOnly(true);
        m_side[s]->setVerticalScrollBarPolicy(s ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    }
    m_result->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_gutter[0] = new MergeGutter(this, Ours);
    m_gutter[1] = new MergeGutter(this, Theirs);
    panes->addWidget(m_side[0], 1);
    panes->addWidget(m_gutter[0]);
    panes->addWidget(m_result, 1);
    panes->addWidget(m_gutter[1]);
    panes->addWidget(m_side[1], 1);
    mv->addLayout(panes, 1);
    m_stack->addWidget(merge);

    m_result->installEventFilter(this);
    m_result->setContextMenuPolicy(Qt::NoContextMenu); // its Undo would bypass undoRedo()
    connect(m_result->document(), &QTextDocument::contentsChange, this, &MergePage::track);
    for (CodeEdit *e : {m_side[0], m_side[1], m_result}) {
        e->setLanguage(path);
        connect(e->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, e] { sync(e); });
    }
    m_choice = new QWidget;
    m_stack->addWidget(m_choice);
    load();
}

void MergePage::load()
{
    // Stages: 1 common ancestor, 2 ours, 3 theirs.
    QByteArray id[3], data[3];
    bool plain = true;
    for (const QByteArray &r : m_git->run({"ls-files", "-u", "-z", "--", m_path}).out.split('\0')) {
        const auto f = r.left(r.indexOf('\t')).split(' ');
        const int stage = f.size() == 3 ? f[2].toInt() : 0;
        if (stage < 1 || stage > 3)
            continue;
        m_have[stage - 1] = true;
        id[stage - 1] = f[1];
        plain &= f[0].startsWith("100"); // not a link or submodule
    }
    QString text[3];
    bool crlf[3] = {};
    for (int i = 0; i < 3 && plain; ++i) {
        if (!m_have[i])
            continue;
        const auto r = m_git->run({"cat-file", "blob", QString::fromLatin1(id[i])});
        data[i] = r.out;
        text[i] = QString::fromUtf8(data[i]);
        plain &= r.ok() && !data[i].contains('\0') && text[i].toUtf8() == data[i];
        crlf[i] = data[i].contains("\r\n");
        text[i].replace("\r\n", "\n");
        plain &= !text[i].contains('\r') && !text[i].contains(QChar(0x2028)) && !text[i].contains(QChar(0x2029));
    }
    m_text = plain && m_have[1] && m_have[2];
    if (!m_text) {
        buildChoice();
        m_stack->setCurrentWidget(m_choice);
        return;
    }
    auto pick = [](bool base, bool a, bool b) { return a != base ? a : b; };
    m_base = splitLines(text[0]);
    m_lines[0] = splitLines(text[1]);
    m_lines[1] = splitLines(text[2]);
    m_finalNewline = pick(m_have[0] ? m_base.finalNewline : true, m_lines[0].finalNewline, m_lines[1].finalNewline);
    m_crlf = pick(m_have[0] ? crlf[0] : crlf[1], crlf[1], crlf[2]);
    QFile disk(QDir(m_git->workDir()).filePath(m_path));
    if (disk.open(QIODevice::ReadOnly))
        m_crlf |= disk.readAll().contains("\r\n"); // checked out with Windows line endings

    QList<Edit> edits[2];
    for (int s : {0, 1}) {
        if (!m_have[0]) {
            if (!m_lines[s].lines.isEmpty())
                edits[s].append({0, 0, 0, int(m_lines[s].lines.size())});
            continue;
        }
        const auto r = m_git->run({"diff", "--no-color", "--no-ext-diff", "--no-textconv", "--text", "--ignore-cr-at-eol",
                                   "--inter-hunk-context=0", "-U0", QString::fromLatin1(id[0]), QString::fromLatin1(id[s + 1])});
        edits[s] = editsFromDiff(parseDiff(r.out).value(0));
    }
    for (const MergeChunk &c : merge3(m_base.lines, m_lines[0].lines, m_lines[1].lines, edits[0], edits[1]))
        m_chunks.append({c, c.base, c.baseLen,
                         {c.kind == MergeChunk::Theirs ? None : Pending, c.kind == MergeChunk::Ours ? None : Pending}});
    m_own = true;
    for (int s : {0, 1})
        m_side[s]->setPlainText(m_lines[s].lines.join('\n'));
    m_result->setPlainText(m_base.lines.join('\n'));
    m_own = false;
    m_empty = m_base.lines.isEmpty();
    m_blocks = m_result->blockCount();
    remember();
    changed();
}

void MergePage::buildChoice()
{
    auto *v = new QVBoxLayout(m_choice);
    v->addStretch();
    auto *l = new QLabel(m_have[1] && m_have[2]
        ? tr("%1\n\nThis file cannot be merged as text. Choose which version to keep.").arg(m_path)
        : tr("%1\n\nOne side deleted this file and the other changed it. Choose what to keep.").arg(m_path));
    l->setTextFormat(Qt::PlainText);
    l->setAlignment(Qt::AlignCenter);
    l->setWordWrap(true);
    v->addWidget(l);
    auto *h = new QHBoxLayout;
    h->addStretch();
    for (int s : {0, 1}) {
        const bool have = m_have[s + 1];
        auto *b = new QPushButton(have ? (s ? tr("Keep the right side's version") : tr("Keep the left side's version")) : tr("Delete the file"));
        b->setObjectName(s ? "keepTheirs" : "keepOurs");
        connect(b, &QPushButton::clicked, this, [this, s, have] {
            if (have)
                emit resolved({{"checkout", s ? "--theirs" : "--ours", "--", m_path}, {"add", "--", m_path}});
            else
                emit resolved({{"rm", "-q", "-f", "--", m_path}});
        });
        h->addWidget(b);
    }
    h->addStretch();
    v->addLayout(h);
    v->addStretch();
}

int MergePage::remaining() const
{
    int n = 0;
    for (const Chunk &k : m_chunks) n += k.state[0] == Pending || k.state[1] == Pending;
    return n;
}

int MergePage::conflicts() const
{
    int n = 0;
    for (const Chunk &k : m_chunks)
        n += k.c.kind == MergeChunk::Conflict && (k.state[0] == Pending || k.state[1] == Pending);
    return n;
}

// Replaces whole lines, keeping "no lines" and "one empty line" apart.
void MergePage::replace(int start, int count, const QStringList &lines)
{
    const QScopedValueRollback own(m_own, true);
    QTextDocument *doc = m_result->document();
    QTextCursor cur(doc);
    const QString text = lines.join('\n');
    const int before = lineCount();
    if (m_empty) {
        cur.insertText(text);
    } else if (before - count + lines.size() == 0) {
        cur.select(QTextCursor::Document);
        cur.removeSelectedText();
    } else if (count == 0) {
        if (!lines.isEmpty()) {
            if (start < before) {
                cur.setPosition(doc->findBlockByNumber(start).position());
                cur.insertText(text + '\n');
            } else {
                cur.movePosition(QTextCursor::End);
                cur.insertText('\n' + text);
            }
        }
    } else {
        const QTextBlock first = doc->findBlockByNumber(start), last = doc->findBlockByNumber(start + count - 1);
        int from = first.position(), to = last.position() + last.length() - 1;
        if (lines.isEmpty()) {
            if (last.next().isValid()) to = last.next().position();
            else --from; // the last lines: take the newline before them instead
        }
        cur.setPosition(from);
        cur.setPosition(to, QTextCursor::KeepAnchor);
        cur.insertText(text);
    }
    m_empty = before - count + lines.size() == 0;
    m_blocks = m_result->blockCount();
}

void MergePage::accept(int i, Side s)
{
    Chunk &k = m_chunks[i];
    if (k.state[s] != Pending)
        return;
    const Side other = s == Ours ? Theirs : Ours;
    const QStringList lines = s == Ours ? m_lines[0].lines.mid(k.c.ours, k.c.oursLen) : m_lines[1].lines.mid(k.c.theirs, k.c.theirsLen);
    int delta;
    if (k.c.kind == MergeChunk::Conflict && k.state[other] == Applied) {
        replace(k.start + k.count, 0, lines); // both wanted: one after the other
        delta = int(lines.size());
    } else {
        replace(k.start, k.count, lines);
        delta = int(lines.size()) - k.count;
    }
    k.count += delta;
    for (int j = i + 1; j < m_chunks.size(); ++j)
        m_chunks[j].start += delta;
    k.state[s] = Applied;
    if (k.c.kind == MergeChunk::Same)
        k.state[other] = Applied;
    remember();
    changed();
}

void MergePage::ignore(int i, Side s)
{
    Chunk &k = m_chunks[i];
    if (k.state[s] != Pending)
        return;
    k.state[s] = Ignored;
    if (k.c.kind == MergeChunk::Same)
        k.state[s == Ours ? Theirs : Ours] = Ignored;
    remember();
    changed();
}

void MergePage::autoMerge()
{
    // Held until the group ends, which is when Qt reports its changes.
    const QScopedValueRollback own(m_own, true);
    m_grouping = true;
    QTextCursor group(m_result->document());
    group.beginEditBlock(); // one step to undo
    for (int i = 0; i < m_chunks.size(); ++i)
        if (m_chunks[i].c.kind != MergeChunk::Conflict)
            accept(i, m_chunks[i].state[Ours] == Pending ? Ours : Theirs);
    group.endEditBlock();
    m_grouping = false;
    remember();
    changed();
    step(0);
}

void MergePage::takeAll(Side s)
{
    // Held until the group ends, which is when Qt reports its changes.
    const QScopedValueRollback own(m_own, true);
    m_grouping = true;
    QTextCursor group(m_result->document());
    group.beginEditBlock();
    for (int i = 0; i < m_chunks.size(); ++i) {
        accept(i, s);
        ignore(i, s == Ours ? Theirs : Ours);
    }
    group.endEditBlock();
    m_grouping = false;
    remember();
    changed();
}

// Follows typing in the result so that chunks keep pointing at their lines.
void MergePage::track(int pos, int, int added)
{
    if (m_own)
        return;
    const QTextDocument *doc = m_result->document();
    const int delta = m_result->blockCount() - m_blocks;
    m_blocks = m_result->blockCount();
    if (m_empty)
        m_empty = false;
    const QTextBlock last = doc->findBlock(std::min(pos + added, doc->characterCount() - 1));
    const int from = doc->findBlock(pos).blockNumber();
    const int oldTo = std::max(from, last.blockNumber() - delta); // last old line touched
    for (Chunk &k : m_chunks) {
        const int end = k.start + k.count;
        if (k.start > oldTo) {
            k.start += delta;
        } else if (end > from && k.count > 0) {
            const int a = std::min(k.start, from), b = std::max(end, oldTo + 1) + delta;
            k.start = a;
            k.count = std::max(0, b - a);
        }
        k.start = std::clamp(k.start, 0, m_blocks);
        k.count = std::clamp(k.count, 0, m_blocks - k.start);
    }
    // The undo depth is only final once this edit has ended.
    QMetaObject::invokeMethod(this, [this] { remember(); changed(); }, Qt::QueuedConnection);
}

void MergePage::remember()
{
    if (m_grouping)
        return;
    const int depth = m_result->document()->availableUndoSteps();
    auto &list = m_snaps[depth];
    if (depth != m_depth)
        list.clear(); // a new edit; whatever was here had been undone
    const auto sameStates = [this](const Snap &s) {
        for (qsizetype i = 0; i < m_chunks.size(); ++i)
            if (s.chunks[i].state[0] != m_chunks[i].state[0] || s.chunks[i].state[1] != m_chunks[i].state[1]) return false;
        return true;
    };
    if (!list.isEmpty() && sameStates(list.last()))
        list.removeLast(); // more typing in the same step
    list.append({m_chunks, m_empty});
    m_depth = depth;
}

void MergePage::undoRedo(bool undo)
{
    if (undo && m_snaps.value(m_depth).size() > 1) {
        m_snaps[m_depth].removeLast();
    } else {
        const QScopedValueRollback own(m_own, true);
        if (undo) m_result->undo();
        else m_result->redo();
    }
    m_blocks = m_result->blockCount();
    m_depth = m_result->document()->availableUndoSteps();
    if (const auto list = m_snaps.value(m_depth); !list.isEmpty()) {
        m_chunks = list.last().chunks;
        m_empty = list.last().empty;
    }
    changed();
}

bool MergePage::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_result && (e->type() == QEvent::KeyPress || e->type() == QEvent::ShortcutOverride)) {
        auto *k = static_cast<QKeyEvent *>(e);
        const bool undo = k->matches(QKeySequence::Undo), redo = k->matches(QKeySequence::Redo);
        if (undo || redo) {
            if (e->type() == QEvent::KeyPress) undoRedo(undo);
            e->accept();
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}

void MergePage::changed()
{
    QList<CodeEdit::Band> bands[2], middle;
    for (const Chunk &k : m_chunks) {
        const QColor color = chunkColor(k.c);
        if (k.state[0] == Pending) bands[0].append({k.c.ours, k.c.oursLen, color});
        if (k.state[1] == Pending) bands[1].append({k.c.theirs, k.c.theirsLen, color});
        if (k.state[0] == Pending || k.state[1] == Pending) middle.append({k.start, k.count, color});
    }
    for (int s : {0, 1}) {
        m_side[s]->setBands(bands[s]);
        m_gutter[s]->update();
    }
    m_result->setBands(middle);
    const int c = conflicts(), easy = remaining() - c;
    m_auto->setEnabled(easy > 0);
    m_count->setText(c + easy == 0 ? tr("All changes handled")
        : tr("%1 to decide, %2 can merge automatically").arg(c == 1 ? tr("1 conflict") : tr("%1 conflicts").arg(c)).arg(easy));
}

void MergePage::step(int direction)
{
    const int here = m_result->textCursor().blockNumber();
    int to = -1, firstOpen = -1;
    for (const Chunk &k : m_chunks) {
        if (k.state[0] != Pending && k.state[1] != Pending)
            continue;
        if (firstOpen < 0) firstOpen = k.start;
        if (direction > 0 && k.start > here && to < 0) to = k.start;
        if (direction < 0 && k.start < here) to = k.start;
    }
    if (to < 0) to = firstOpen;
    if (to < 0)
        return;
    const QTextBlock b = m_result->document()->findBlockByNumber(std::min(to, m_result->blockCount() - 1));
    m_result->setTextCursor(QTextCursor(b));
    m_result->verticalScrollBar()->setValue(std::max(0, to - 6));
}

int MergePage::mapLine(int line, int from, int to) const
{
    auto range = [](const Chunk &k, int w) -> std::pair<int, int> {
        return w == 0 ? std::pair{k.c.ours, k.c.oursLen} : w == 1 ? std::pair{k.c.theirs, k.c.theirsLen} : std::pair{k.start, k.count};
    };
    int shift = 0;
    for (const Chunk &k : m_chunks) {
        const auto a = range(k, from), b = range(k, to);
        if (line < a.first)
            break;
        if (line < a.first + a.second)
            return b.first + std::min(line - a.first, b.second);
        shift = b.first + b.second - a.first - a.second;
    }
    return line + shift;
}

void MergePage::sync(CodeEdit *from)
{
    if (!m_syncing) {
        m_syncing = true;
        const int w = from == m_result ? 2 : from == m_side[0] ? 0 : 1;
        // Line up a point a third of the way down rather than the top edge.
        const int lead = from->verticalScrollBar()->pageStep() / 3;
        CodeEdit *all[] = {m_side[0], m_side[1], m_result};
        const int at = from->verticalScrollBar()->value();
        for (int t = 0; t < 3; ++t)
            if (t != w)
                all[t]->verticalScrollBar()->setValue(at == 0 ? 0 : mapLine(at + lead, w, t) - lead);
        m_syncing = false;
    }
    m_gutter[0]->update();
    m_gutter[1]->update();
}

QByteArray MergePage::result() const
{
    if (m_empty)
        return {};
    QString t = CodeEdit::rawText(m_result->document());
    if (m_finalNewline)
        t += '\n';
    if (m_crlf)
        t.replace('\n', "\r\n");
    return t.toUtf8();
}

void MergePage::finish()
{
    if (const int n = remaining(); n > 0
        && !confirm(tr("%1 changes have not been handled yet. Finish with the result as it is shown in the middle?").arg(n), tr("Finish anyway")))
        return;
    QSaveFile f(QDir(m_git->workDir()).filePath(m_path));
    f.setDirectWriteFallback(true);
    const QByteArray data = result();
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        emit failed(tr("Could not write %1: %2").arg(m_path, f.errorString()));
        return;
    }
    emit resolved({{"add", "--", m_path}});
}

MergeGutter::MergeGutter(MergePage *page, MergePage::Side side) : m_page(page), m_which(side)
{
    setFixedWidth(62);
    setCursor(Qt::ArrowCursor);
}

QRect MergeGutter::button(int i, bool accept) const
{
    const auto &k = m_page->chunks()[i];
    if (k.state[m_which] != MergePage::Pending)
        return {};
    const int line = m_which == MergePage::Ours ? k.c.ours : k.c.theirs;
    const int y = m_page->pane(m_which)->lineTop(line);
    const int slot = accept == (m_which == MergePage::Theirs) ? 0 : 1; // accept sits next to the result
    const int x = m_which == MergePage::Ours ? 4 + slot * 20 : 18 + slot * 20;
    return {x, y, 18, 18};
}

void MergeGutter::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), theme::panel);
    const auto &chunks = m_page->chunks();
    const CodeEdit *side = m_page->pane(m_which), *mid = m_page->editor();
    for (int i = 0; i < chunks.size(); ++i) {
        const auto &k = chunks[i];
        if (k.state[m_which] != MergePage::Pending)
            continue;
        const int s = m_which == MergePage::Ours ? k.c.ours : k.c.theirs;
        const int n = m_which == MergePage::Ours ? k.c.oursLen : k.c.theirsLen;
        double a0 = side->lineTop(s), a1 = side->lineTop(s + n), b0 = mid->lineTop(k.start), b1 = mid->lineTop(k.start + k.count);
        if (m_which == MergePage::Theirs) { std::swap(a0, b0); std::swap(a1, b1); }
        if (std::max(a1, b1) < -40 || std::min(a0, b0) > height())
            continue;
        const double w = width(), c = w / 2;
        QPainterPath path(QPointF(0, a0 - (a0 == a1)));
        path.cubicTo(c, a0, c, b0, w, b0 - (b0 == b1));
        path.lineTo(w, b1 + (b0 == b1));
        path.cubicTo(c, b1, c, a1, 0, a1 + (a0 == a1));
        path.closeSubpath();
        p.fillPath(path, chunkColor(k.c));
        for (bool accept : {true, false}) {
            const QRectF r = button(i, accept);
            p.setPen(Qt::NoPen);
            p.setBrush(accept ? theme::coral : theme::raised);
            p.drawRoundedRect(r, 4, 4);
            p.setPen(QPen(accept ? theme::base : theme::text, 1.8, Qt::SolidLine, Qt::RoundCap));
            const QPointF m = r.center();
            if (accept) {
                const double d = m_which == MergePage::Ours ? 1 : -1;
                p.drawLine(m - QPointF(4 * d, 0), m + QPointF(4 * d, 0));
                p.drawLine(m + QPointF(4 * d, 0), m + QPointF(0.5 * d, -3.5));
                p.drawLine(m + QPointF(4 * d, 0), m + QPointF(0.5 * d, 3.5));
            } else {
                p.drawLine(m - QPointF(3, 3), m + QPointF(3, 3));
                p.drawLine(m - QPointF(3, -3), m + QPointF(3, -3));
            }
        }
    }
}

void MergeGutter::mousePressEvent(QMouseEvent *e)
{
    const QPoint at = e->position().toPoint();
    for (int i = 0; i < m_page->chunks().size(); ++i) {
        if (button(i, true).contains(at)) { m_page->accept(i, m_which); return; }
        if (button(i, false).contains(at)) { m_page->ignore(i, m_which); return; }
    }
}
