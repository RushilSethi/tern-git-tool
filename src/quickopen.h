#pragma once
#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <functional>

// Type to filter, Enter to run: used for commands, branches and files.
class QuickOpen : public QDialog {
    Q_OBJECT
public:
    struct Item { QString text, hint; std::function<void()> run; };
    QuickOpen(const QString &prompt, QList<Item> items, QWidget *parent);
    static int score(const QString &text, const QString &query); // lower is better, -1 for no match
protected:
    bool eventFilter(QObject *o, QEvent *e) override;
private:
    void filter();
    void choose();
    QList<Item> m_items;
    QLineEdit *m_query;
    QListWidget *m_list;
};
