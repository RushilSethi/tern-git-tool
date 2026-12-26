#include "filetree.h"
#include "theme.h"
#include <QScrollBar>
#include <algorithm>

enum { FullPath = Qt::UserRole, IsDir, Filled };

FileTree::FileTree(QWidget *parent) : QTreeWidget(parent)
{
    setHeaderHidden(true);
    setUniformRowHeights(true);
    connect(this, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *i) {
        if (!i->data(0, Filled).toBool())
            fill(i, i->data(0, FullPath).toString() + '/');
    });
}

QString FileTree::pathOf(const QTreeWidgetItem *i)
{
    return i && !i->data(0, IsDir).toBool() ? i->data(0, FullPath).toString() : QString();
}

void FileTree::setPaths(QStringList paths)
{
    std::sort(paths.begin(), paths.end());
    paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    if (paths == m_paths)
        return;
    m_paths = std::move(paths);
    rebuild();
}

void FileTree::rebuild()
{
    QStringList open;
    for (QTreeWidgetItemIterator it(this); *it; ++it)
        if ((*it)->isExpanded()) open << (*it)->data(0, FullPath).toString();
    const QString current = currentItem() ? currentItem()->data(0, FullPath).toString() : QString();
    const int y = verticalScrollBar()->value();
    blockSignals(true);
    clear();
    fill(invisibleRootItem(), {});
    const QSet<QString> want(open.begin(), open.end());
    for (QTreeWidgetItemIterator it(this); *it; ++it) { // reaches the children it adds
        const QString p = (*it)->data(0, FullPath).toString();
        if ((*it)->data(0, IsDir).toBool() && want.contains(p)) {
            fill(*it, p + '/');
            (*it)->setExpanded(true);
        }
        if (p == current) setCurrentItem(*it);
    }
    blockSignals(false);
    verticalScrollBar()->setValue(y);
}

void FileTree::fill(QTreeWidgetItem *parent, const QString &prefix)
{
    parent->setData(0, Filled, true);
    QList<QTreeWidgetItem *> dirs, files;
    auto it = std::lower_bound(m_paths.cbegin(), m_paths.cend(), prefix);
    while (it != m_paths.cend() && it->startsWith(prefix)) {
        const qsizetype slash = it->indexOf('/', prefix.size());
        const bool dir = slash >= 0;
        const QString full = dir ? it->left(slash) : *it;
        auto *item = new QTreeWidgetItem({full.mid(prefix.size())});
        item->setData(0, FullPath, full);
        item->setData(0, IsDir, dir);
        if (dir)
            item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        colour(item);
        (dir ? dirs : files).append(item);
        // '0' follows '/', so this jumps past everything in the folder.
        it = dir ? std::lower_bound(it, m_paths.cend(), full + '0') : it + 1;
    }
    auto byName = [](const QTreeWidgetItem *a, const QTreeWidgetItem *b) {
        return a->text(0).compare(b->text(0), Qt::CaseInsensitive) < 0;
    };
    std::sort(dirs.begin(), dirs.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    parent->addChildren(dirs + files);
}

void FileTree::colour(QTreeWidgetItem *i)
{
    const QString p = i->data(0, FullPath).toString();
    const char s = i->data(0, IsDir).toBool() ? (m_changedDirs.contains(p) ? 'M' : 0) : m_status.value(p, 0);
    i->setForeground(0, s == 'U' || s == 'D' ? theme::delFg : s == '?' || s == 'A' ? theme::addFg : s ? theme::amber : theme::text);
}

void FileTree::setStatus(const QHash<QString, char> &status)
{
    if (status == m_status)
        return;
    m_status = status;
    m_changedDirs.clear();
    for (auto i = status.begin(); i != status.end(); ++i)
        for (qsizetype s = i.key().indexOf('/'); s >= 0; s = i.key().indexOf('/', s + 1))
            m_changedDirs.insert(i.key().left(s));
    for (QTreeWidgetItemIterator it(this); *it; ++it)
        colour(*it);
}

void FileTree::reveal(const QString &path)
{
    QTreeWidgetItem *at = invisibleRootItem();
    const auto parts = path.split('/');
    for (qsizetype n = 1; n <= parts.size() && at; ++n) {
        const QString want = parts.mid(0, n).join('/');
        QTreeWidgetItem *next = nullptr;
        for (int i = 0; i < at->childCount() && !next; ++i)
            if (at->child(i)->data(0, FullPath).toString() == want) next = at->child(i);
        if (next && n < parts.size()) next->setExpanded(true);
        at = next;
    }
    if (at) {
        const bool b = blockSignals(true);
        setCurrentItem(at);
        blockSignals(b);
        scrollToItem(at);
    }
}
