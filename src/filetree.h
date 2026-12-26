#pragma once
#include <QHash>
#include <QSet>
#include <QTreeWidget>

// The project's files. Folders are filled in when first opened.
class FileTree : public QTreeWidget {
    Q_OBJECT
public:
    explicit FileTree(QWidget *parent = nullptr);
    void setPaths(QStringList paths);
    void setStatus(const QHash<QString, char> &status);
    void reveal(const QString &path);
    const QStringList &paths() const { return m_paths; }
    static QString pathOf(const QTreeWidgetItem *item); // empty for folders
private:
    void fill(QTreeWidgetItem *parent, const QString &prefix);
    void colour(QTreeWidgetItem *item);
    void rebuild();
    QStringList m_paths;
    QHash<QString, char> m_status;
    QSet<QString> m_changedDirs;
};
