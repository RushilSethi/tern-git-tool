#pragma once
#include <QLineEdit>
#include <QListWidget>
#include <QTextBrowser>
#include <QWidget>

struct HelpTopic { QString title, html; };

class HelpPage : public QWidget {
    Q_OBJECT
public:
    // Shortcuts are {what it does, keys}, taken from the running commands.
    explicit HelpPage(const QList<std::pair<QString, QString>> &shortcuts, QWidget *parent = nullptr);
    void showTopic(int index) { m_list->setCurrentRow(index); }
    const QList<HelpTopic> &topics() const { return m_topics; }
private:
    void filter(const QString &query);
    QList<HelpTopic> m_topics;
    QLineEdit *m_search;
    QListWidget *m_list;
    QTextBrowser *m_text;
};
