#pragma once
#include "graph.h"
#include <QAbstractListModel>
#include <QHash>
#include <QMutex>
#include <QStyledItemDelegate>
#include <QThread>
#include <QWaitCondition>

struct Commit {
    QByteArray hash; // 20 raw bytes (32 for SHA-256 repositories)
    QByteArray author, subject;
    qint64 time = 0;
    GraphRow graph;
};

// Reads `git log` on its own thread and stops reading once enough commits have
// been delivered. The pipe then fills up and git itself waits.
class LogReader : public QThread {
    Q_OBJECT
public:
    LogReader(QString workDir, QStringList filter) : m_dir(std::move(workDir)), m_filter(std::move(filter)) {}
    ~LogReader() override;
    void request(qsizetype total);
signals:
    void batch(const QList<Commit> &commits);
protected:
    void run() override;
private:
    QString m_dir;
    QStringList m_filter;
    QMutex m_mutex;
    QWaitCondition m_wake;
    qsizetype m_wanted = 0;
    bool m_stop = false;
};

// Row 0 is the working tree; commits follow. History is loaded only as
// far as it is scrolled.
class CommitModel : public QAbstractListModel {
    Q_OBJECT
public:
    using QAbstractListModel::QAbstractListModel;
    ~CommitModel() override;
    // A filter is extra `git log` arguments; filtered history has no graph lines.
    void load(const QString &workDir, const QStringList &filter = {});
    void setLabels(const QHash<QByteArray, QStringList> &labels);
    void setChangeCount(int n);
    int changeCount() const { return m_changes; }
    const Commit *commit(int row) const { return row > 0 && row <= m_commits.size() ? &m_commits[row - 1] : nullptr; }
    QStringList labels(const QByteArray &hash) const { return m_labels.value(hash); }
    void seek(const QByteArray &hash); // loads until found, then emits found()

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool canFetchMore(const QModelIndex &parent) const override;
    void fetchMore(const QModelIndex &parent) override;
signals:
    void found(int row);
private:
    void append(const QList<Commit> &batch);
    void stop();
    LogReader *m_log = nullptr;
    int m_generation = 0; // ignores batches still queued from an earlier load
    QList<Commit> m_commits;
    QHash<QByteArray, QStringList> m_labels;
    QByteArray m_seek;
    qsizetype m_wanted = 0;
    int m_changes = 0;
};

class CommitDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override;
    QSize sizeHint(const QStyleOptionViewItem &o, const QModelIndex &i) const override;
};
