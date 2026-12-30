#include "commitmodel.h"
#include "git.h"
#include "theme.h"
#include <QDateTime>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QProcessEnvironment>
#include <algorithm>
#include <limits>

static constexpr int kChunk = 1000;

LogReader::~LogReader()
{
    {
        QMutexLocker lock(&m_mutex);
        m_stop = true;
        m_wake.wakeAll();
    }
    wait();
}

void LogReader::request(qsizetype total)
{
    QMutexLocker lock(&m_mutex);
    m_wanted = total;
    m_wake.wakeAll();
}

void LogReader::run()
{
    if (Git::program().isEmpty())
        return;
    QProcess git;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_OPTIONAL_LOCKS", "0");
    env.insert("GIT_LITERAL_PATHSPECS", "1");
    git.setProcessEnvironment(env);
    git.setWorkingDirectory(m_dir);
    git.setStandardErrorFile(QProcess::nullDevice());
    QStringList args{"log", "--topo-order", "--no-color", "--no-show-signature", "--encoding=UTF-8",
                     "--format=%H%x00%P%x00%an%x00%at%x00%s"};
    if (!m_filter.contains("--follow")) // which takes a single starting point
        args << "--exclude=refs/stash" << "--exclude=refs/worktree/*" << "--all";
    git.start(Git::program(), args + m_filter, QIODevice::ReadOnly);
    GraphLayout layout;
    qsizetype sent = 0;
    for (;;) {
        {
            QMutexLocker lock(&m_mutex);
            while (sent >= m_wanted && !m_stop)
                m_wake.wait(&m_mutex);
            if (m_stop)
                break;
        }
        if (!git.canReadLine() && !git.waitForReadyRead(100)) {
            if (git.state() == QProcess::NotRunning && !git.canReadLine())
                break;
            continue;
        }
        QList<Commit> out;
        while (out.size() < kChunk && git.canReadLine()) {
            const QByteArray line = git.readLine();
            const auto f = line.left(line.size() - 1).split('\0');
            if (f.size() < 5)
                continue;
            Commit c;
            c.hash = QByteArray::fromHex(f[0]);
            QList<QByteArray> parents;
            for (const QByteArray &p : f[1].split(' '))
                if (!p.isEmpty())
                    parents.append(QByteArray::fromHex(p));
            c.author = f[2];
            c.time = f[3].toLongLong();
            c.subject = f[4];
            c.graph = layout.add(c.hash, m_filter.isEmpty() ? parents : QList<QByteArray>());
            out.append(c);
        }
        sent += out.size();
        if (!out.isEmpty())
            emit batch(out);
    }
    git.kill();
    git.waitForFinished(2000);
}

CommitModel::~CommitModel() { stop(); }

void CommitModel::stop()
{
    ++m_generation;
    delete m_log; // joins the thread
    m_log = nullptr;
}

void CommitModel::load(const QString &workDir, const QStringList &filter)
{
    beginResetModel();
    stop();
    m_commits.clear();
    m_seek.clear();
    m_wanted = kChunk;
    m_log = new LogReader(workDir, filter);
    const int generation = m_generation;
    connect(m_log, &LogReader::batch, this, [this, generation](const QList<Commit> &b) {
        if (generation == m_generation)
            append(b);
    });
    connect(m_log, &QThread::finished, this, [this, generation] {
        if (generation == m_generation)
            stop();
    });
    m_log->request(m_wanted);
    m_log->start();
    endResetModel();
}

void CommitModel::append(const QList<Commit> &batch)
{
    const int first = int(m_commits.size()) + 1;
    beginInsertRows({}, first, first + int(batch.size()) - 1);
    m_commits.append(batch);
    endInsertRows();
    if (m_seek.isEmpty())
        return;
    for (qsizetype i = 0; i < batch.size(); ++i)
        if (batch[i].hash == m_seek) {
            m_seek.clear();
            m_wanted = m_commits.size();
            if (m_log)
                m_log->request(m_wanted);
            emit found(first + int(i));
            return;
        }
}

void CommitModel::seek(const QByteArray &hash)
{
    for (qsizetype i = 0; i < m_commits.size(); ++i)
        if (m_commits[i].hash == hash) {
            emit found(int(i) + 1);
            return;
        }
    if (!m_log)
        return;
    m_seek = hash;
    m_log->request(std::numeric_limits<qsizetype>::max());
}

bool CommitModel::canFetchMore(const QModelIndex &parent) const { return !parent.isValid() && m_log; }
void CommitModel::fetchMore(const QModelIndex &) 
{
    if (!m_log || !m_seek.isEmpty() || m_wanted > m_commits.size())
        return; // already on its way
    m_wanted = m_commits.size() + kChunk;
    m_log->request(m_wanted);
}
int CommitModel::rowCount(const QModelIndex &p) const { return p.isValid() ? 0 : int(m_commits.size()) + 1; }

void CommitModel::setLabels(const QHash<QByteArray, QStringList> &labels)
{
    m_labels = labels;
    emit dataChanged(index(0), index(rowCount() - 1));
}

void CommitModel::setChangeCount(int n)
{
    m_changes = n;
    emit dataChanged(index(0), index(0));
}

QVariant CommitModel::data(const QModelIndex &i, int role) const
{
    if (role != Qt::DisplayRole && role != Qt::AccessibleTextRole)
        return {};
    const Commit *c = commit(i.row());
    return c ? QString::fromUtf8(c->subject) : tr("Working changes (%1)").arg(m_changes);
}

QSize CommitDelegate::sizeHint(const QStyleOptionViewItem &o, const QModelIndex &) const
{
    return {200, o.fontMetrics.height() * 2 + 14};
}

void CommitDelegate::paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const
{
    const auto *model = static_cast<const CommitModel *>(i.model());
    const Commit *c = model->commit(i.row());
    const QRect r = o.rect;
    p->save();
    p->setClipRect(r);
    p->fillRect(r, o.state & QStyle::State_Selected ? theme::pick : theme::base);
    p->setRenderHint(QPainter::Antialiasing);

    constexpr int lane = 14, maxLanes = 10;
    const int lanes = c ? std::min<int>(c->graph.width, maxLanes) : 1;
    auto x = [&](int col) { return r.left() + 14 + col * lane; };
    const int mid = r.top() + r.height() / 2;
    if (c) {
        auto edges = [&](const QList<GraphEdge> &list, int y0, int y1) {
            for (const GraphEdge &e : list) {
                if (std::min(e.from, e.to) >= maxLanes)
                    continue;
                QPainterPath path(QPointF(x(e.from), y0));
                const qreal my = (y0 + y1) / 2.0;
                path.cubicTo(x(e.from), my, x(e.to), my, x(e.to), y1);
                p->setPen(QPen(theme::lane(e.color), 2));
                p->drawPath(path);
            }
        };
        edges(c->graph.top, r.top(), mid);
        edges(c->graph.bottom, mid, r.bottom() + 1);
        p->setPen(QPen(theme::base, 2));
        p->setBrush(theme::lane(c->graph.color));
        p->drawEllipse(QPoint(x(c->graph.column), mid), 5, 5);
    } else {
        p->setPen(QPen(theme::coral, 2, Qt::DotLine));
        p->setBrush(Qt::NoBrush);
        p->drawEllipse(QPoint(x(0), mid), 5, 5);
    }

    const QFontMetrics &fm = o.fontMetrics;
    QRect t = r.adjusted(22 + lanes * lane, 5, -10, -5);
    const QRect upper(t.left(), t.top(), t.width(), fm.height() + 2);
    const QRect lower(t.left(), upper.bottom() + 2, t.width(), fm.height());
    int left = upper.left();
    if (c) {
        for (const QString &label : model->labels(c->hash)) {
            const QString s = fm.elidedText(label, Qt::ElideMiddle, 150);
            const QRect chip(left, upper.top(), fm.horizontalAdvance(s) + 12, fm.height() + 1);
            if (chip.right() > upper.right() - 40)
                break;
            p->setPen(Qt::NoPen);
            p->setBrush(theme::raised);
            p->drawRoundedRect(chip, 4, 4);
            p->setPen(theme::lane(c->graph.color));
            p->drawText(chip, Qt::AlignCenter, s);
            left = chip.right() + 7;
        }
    }
    p->setPen(theme::text);
    const QRect subject(left, upper.top(), upper.right() - left, upper.height());
    p->drawText(subject, Qt::AlignVCenter, fm.elidedText(i.data().toString(), Qt::ElideRight, subject.width()));
    p->setPen(theme::muted);
    const QString when = c ? QDateTime::fromSecsSinceEpoch(c->time).toString("d MMM yyyy, HH:mm") : QString();
    const int w = fm.horizontalAdvance(when);
    p->drawText(lower, Qt::AlignRight | Qt::AlignVCenter, when);
    p->drawText(lower, Qt::AlignVCenter,
                c ? fm.elidedText(QString::fromUtf8(c->author), Qt::ElideRight, lower.width() - w - 10)
                  : CommitModel::tr("Not committed yet"));
    p->restore();
}
