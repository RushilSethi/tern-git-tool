#include "filepage.h"
#include "theme.h"
#include <QButtonGroup>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QSaveFile>
#include <QScrollBar>
#include <QVBoxLayout>

static constexpr qint64 kLargeDiff = 4 * 1024 * 1024;

FilePage::FilePage(Git *git, const FileSource &source, View view, Lookup status, QWidget *parent)
    : QWidget(parent), m_git(git), m_source(source), m_view(view), m_status(std::move(status))
{
    confirm = [](const QString &, const QString &) { return true; };
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(8, 6, 8, 6);
    bar->setSpacing(4);
    auto *group = new QButtonGroup(this);
    const QString names[] = {tr("Edit"), tr("Whole file"), tr("Side by side"), tr("Hunks"), tr("Blame")};
    for (int i = 0; i < ViewCount; ++i) {
        // Needs its parent now: showing it without one opens a window.
        auto *b = m_views[i] = new QPushButton(names[i], this);
        b->setObjectName("view");
        b->setCheckable(true);
        b->setChecked(i == view);
        b->setVisible(source.kind == FileSource::Working || (i != Edit && i != Blame));
        group->addButton(b);
        bar->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, i] { setView(View(i)); emit viewChosen(i); });
    }
    m_counts = new QLabel;
    m_counts->setContentsMargins(8, 0, 0, 0);
    m_counts->setToolTip(tr("Lines added, removed and changed"));
    bar->addWidget(m_counts);
    bar->addStretch();
    auto button = [&](const QString &text, const char *name, auto fn) {
        auto *b = new QPushButton(text);
        b->setObjectName(name);
        connect(b, &QPushButton::clicked, this, fn);
        bar->addWidget(b);
        return b;
    };
    m_large = button(tr("Load this large diff"), "loadLarge", [this] { m_allowLarge = true; m_lastKey.clear(); loadDiff(); });
    m_prev = button(QString(QChar(0x2191)), "prevChange", [this] { m_diff->step(-1); });
    m_prev->setToolTip(tr("Previous change (Shift+F7)"));
    m_next = button(QString(QChar(0x2193)), "nextChange", [this] { m_diff->step(1); });
    m_next->setToolTip(tr("Next change (F7)"));
    m_history = button(tr("History"), "fileHistory", [this] { emit historyRequested(m_source.path); });
    m_restore = button(tr("Bring this file back"), "restoreFile", [this] { emit restoreRequested(m_source.from, m_source.path); });
    m_discard = button(tr("Discard file…"), "discardFile", [this] {
        const auto s = m_status(m_source.path);
        if (s) emit discardFileRequested(m_source.path, s->unstaged == '?');
    });
    m_stage = button(source.kind == FileSource::Index ? tr("Unstage file") : tr("Stage file"), "stageFile",
                     [this] { emit stageFileRequested(m_source.path, m_source.kind == FileSource::Index); });
    m_save = button(tr("Save"), "save", [this] { emit saveRequested(); });
    v->addLayout(bar);
    m_note = new QLabel;
    m_note->setObjectName("notice");
    m_note->setWordWrap(true);
    m_note->hide();
    v->addWidget(m_note);

    m_stack = new QStackedWidget;
    m_edit = new CodeEdit;
    m_edit->setObjectName("editor");
    m_diff = new DiffView;
    m_diff->setObjectName("diff");
    m_blame = new BlameView;
    for (QWidget *w : {static_cast<QWidget *>(m_edit), static_cast<QWidget *>(m_diff), static_cast<QWidget *>(m_blame)})
        m_stack->addWidget(w);
    v->addWidget(m_stack, 1);
    connect(m_diff, &DiffView::applyRequested, this, [this](const LineSet &l) { emit linesRequested(l, false); });
    connect(m_diff, &DiffView::discardRequested, this, [this](const LineSet &l) { emit linesRequested(l, true); });
    connect(m_blame, &BlameView::commitClicked, this, &FilePage::commitRequested);
    connect(m_edit->document(), &QTextDocument::modificationChanged, this, [this] { updateBar(); emit dirtyChanged(); });
    m_large->hide();
    reload();
}

QString FilePage::fullPath() const { return QDir(m_git->workDir()).filePath(m_source.path); }
bool FilePage::isDirty() const { return m_loaded && m_edit->document()->isModified(); }

void FilePage::setView(View v)
{
    m_view = v;
    m_views[v]->setChecked(true);
    reload();
}

void FilePage::updateBar()
{
    const auto s = m_status(m_source.path);
    const bool working = m_source.kind == FileSource::Working;
    const bool diff = m_view == Full || m_view == Split || m_view == Hunks;
    const bool changed = working && s && !s->conflict && s->unstaged != '.';
    m_stage->setVisible(changed || (m_source.kind == FileSource::Index && s && s->staged != '.'));
    m_discard->setVisible(changed);
    m_restore->setVisible(m_source.kind == FileSource::Range);
    m_history->setVisible(working);
    m_prev->setVisible(diff);
    m_next->setVisible(diff);
    m_save->setVisible(m_view == Edit);
    m_save->setEnabled(isDirty());
    m_counts->setVisible(diff);
    if (m_view != Edit)
        m_note->hide();
    const auto c = m_diff->counts();
    auto part = [](const QColor &color, const QString &text) {
        return QString("<span style='color:%1'>%2</span>").arg(color.name(), text);
    };
    m_counts->setText(part(theme::addFg, QString("+%1").arg(c.added)) + "&nbsp;&nbsp;"
                      + part(theme::delFg, QString("-%1").arg(c.removed)) + "&nbsp;&nbsp;"
                      + part(theme::amber, QString("~%1").arg(c.changed)));
}

void FilePage::setNow(const QString &tree)
{
    if (m_source.kind != FileSource::Range || m_source.to == tree)
        return;
    m_source.to = tree;
    reload();
}

void FilePage::reload()
{
    if (m_source.kind == FileSource::Working && (m_view == Edit || m_loaded))
        loadEditor();
    if (m_view == Edit)
        m_stack->setCurrentWidget(m_edit);
    else if (m_view == Blame)
        loadBlame();
    else
        loadDiff();
    updateBar();
}

void FilePage::loadEditor()
{
    QFile f(fullPath());
    QByteArray data;
    QString why;
    if (!f.exists())
        why = tr("This file is not on disk.");
    else if (f.size() > 8 * 1024 * 1024)
        why = tr("This file is over 8 MB, so it is not opened for editing.");
    else if (!f.open(QIODevice::ReadOnly))
        why = f.errorString();
    else
        data = f.readAll();
    if (m_loaded && data == m_disk && why.isEmpty())
        return;
    if (isDirty()) {
        m_note->setText(tr("This file changed on disk while you were editing it. Saving will ask before replacing it."));
        m_note->setVisible(m_view == Edit);
        return;
    }
    const int y = m_edit->verticalScrollBar()->value(), at = m_edit->textCursor().position();
    m_disk = data;
    m_loaded = why.isEmpty();
    m_bom = data.startsWith("\xef\xbb\xbf");
    QString text = QString::fromUtf8(m_bom ? data.mid(3) : data);
    m_crlf = text.contains("\r\n");
    m_edit->setPlainText(text.replace("\r\n", "\n"));
    m_edit->setLanguage(m_source.path);
    // Only editable if saving it untouched would give back the same bytes.
    if (why.isEmpty()) {
        QString back = CodeEdit::rawText(m_edit->document());
        if (m_crlf) back.replace('\n', "\r\n");
        if (data.contains('\0')) {
            why = tr("This is a binary file.");
            m_edit->clear();
        } else if ((m_bom ? QByteArray("\xef\xbb\xbf") : QByteArray()) + back.toUtf8() != data) {
            why = tr("Read-only: this file has mixed line endings or is not UTF-8, so editing it here could damage it.");
        }
    }
    m_edit->setReadOnly(!why.isEmpty());
    m_edit->document()->setModified(false);
    m_note->setText(why);
    m_note->setVisible(!why.isEmpty() && m_view == Edit);
    QTextCursor c = m_edit->textCursor();
    c.setPosition(std::min(at, m_edit->document()->characterCount() - 1));
    m_edit->setTextCursor(c);
    m_edit->verticalScrollBar()->setValue(y);
}

bool FilePage::save(QString *error)
{
    if (!isDirty() || m_edit->isReadOnly())
        return true;
    QFile now(fullPath());
    const QByteArray disk = now.open(QIODevice::ReadOnly) ? now.readAll() : QByteArray();
    now.close();
    if (disk != m_disk && !confirm(tr("“%1” was changed by another program since you opened it. Replace it with your version?").arg(m_source.path), tr("Replace"))) {
        if (error) *error = tr("“%1” was not saved, because it changed on disk.").arg(m_source.path);
        return false;
    }
    QString text = CodeEdit::rawText(m_edit->document());
    if (m_crlf) text.replace('\n', "\r\n");
    const QByteArray data = (m_bom ? QByteArray("\xef\xbb\xbf") : QByteArray()) + text.toUtf8();
    QSaveFile f(fullPath());
    f.setDirectWriteFallback(true);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        if (error) *error = tr("Could not save “%1”: %2").arg(m_source.path, f.errorString());
        return false;
    }
    m_disk = data;
    m_note->hide();
    m_edit->document()->setModified(false);
    return true;
}

void FilePage::loadDiff()
{
    m_stack->setCurrentWidget(m_diff);
    const int context = m_view == Hunks ? 3 : Git::kWholeFile;
    const DiffView::Layout layout = m_view == Hunks ? DiffView::Hunks : m_view == Split ? DiffView::Split : DiffView::Full;
    DiffView::Mode mode = DiffView::ReadOnly;
    QStringList args;
    const auto s = m_status(m_source.path);
    if (m_source.kind == FileSource::Commit) {
        args = Git::commitDiffArgs(m_source.from, m_source.path, context);
    } else if (m_source.kind == FileSource::Range) {
        args = Git::rangeDiffArgs(m_source.from, m_source.to, m_source.path, context);
    } else if (m_source.kind == FileSource::Index) {
        mode = DiffView::Staged;
        args = Git::diffArgs(m_source.path, true, context);
    } else {
        const bool untracked = s && s->unstaged == '?';
        mode = untracked ? DiffView::Untracked : DiffView::Unstaged;
        args = untracked ? Git::untrackedDiffArgs(m_source.path, context) : Git::diffArgs(m_source.path, false, context);
    }
    const int ticket = ++m_ticket;
    const QString key = args.join('|') + QString::number(layout);
    auto *p = m_git->start(this, args, [this, ticket, mode, layout, key](const GitResult &r) {
        if (ticket != m_ticket)
            return;
        if (key == m_lastKey && r.out == m_lastRaw)
            return; // unchanged: keep the selection
        const bool same = key == m_lastKey;
        m_lastKey = key;
        m_lastRaw = r.out;
        const auto files = parseDiff(r.out);
        if (r.code != 0 && !(mode == DiffView::Untracked && r.code == 1))
            m_diff->setMessage(tr("Could not load this diff.\n%1").arg(QString::fromUtf8(r.err)));
        else if (files.isEmpty())
            m_diff->setMessage(m_source.kind == FileSource::Working ? tr("No unstaged changes in this file")
                               : m_source.kind == FileSource::Index ? tr("Nothing staged in this file")
                               : m_source.kind == FileSource::Range ? tr("This file is the same as it was then") : tr("No changes to show"));
        else
            m_diff->setDiff(files.first(), mode, layout, m_source.path, same);
        updateBar();
    });
    m_large->hide();
    if (!m_allowLarge)
        connect(p, &QProcess::readyReadStandardOutput, this, [this, p, ticket] {
            if (p->bytesAvailable() < kLargeDiff)
                return;
            p->kill();
            if (ticket == m_ticket) {
                ++m_ticket;
                m_lastKey.clear();
                m_diff->setMessage(tr("This diff is over 4 MB, so it was not loaded."));
                m_large->show();
                updateBar();
            }
        });
}

void FilePage::loadBlame()
{
    m_stack->setCurrentWidget(m_blame);
    const int ticket = ++m_ticket;
    m_git->start(this, {"blame", "--porcelain", "--", m_source.path}, [this, ticket](const GitResult &r) {
        if (ticket != m_ticket)
            return;
        m_blame->setBlame(r.out);
        m_note->setText(QString::fromUtf8(r.err).trimmed());
        m_note->setVisible(!r.ok() && m_view == Blame);
    });
}
