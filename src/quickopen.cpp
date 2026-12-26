#include "quickopen.h"
#include <QKeyEvent>
#include <QVBoxLayout>
#include <algorithm>

QuickOpen::QuickOpen(const QString &prompt, QList<Item> items, QWidget *parent)
    : QDialog(parent, Qt::Popup), m_items(std::move(items)), m_query(new QLineEdit), m_list(new QListWidget)
{
    setAttribute(Qt::WA_DeleteOnClose);
    resize(560, 380);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    m_query->setPlaceholderText(prompt);
    v->addWidget(m_query);
    v->addWidget(m_list);
    m_query->installEventFilter(this);
    connect(m_query, &QLineEdit::textChanged, this, &QuickOpen::filter);
    connect(m_query, &QLineEdit::returnPressed, this, &QuickOpen::choose);
    connect(m_list, &QListWidget::itemClicked, this, &QuickOpen::choose);
    if (parent)
        move(parent->mapToGlobal(QPoint((parent->width() - width()) / 2, 60)));
    filter();
    m_query->setFocus();
}

int QuickOpen::score(const QString &text, const QString &query)
{
    if (query.isEmpty())
        return 0;
    const qsizetype name = text.lastIndexOf('/') + 1;
    if (const auto at = text.indexOf(query, name, Qt::CaseInsensitive); at >= 0)
        return int(at - name) + int(text.size() / 20);
    if (const auto at = text.indexOf(query, 0, Qt::CaseInsensitive); at >= 0)
        return 200 + int(at);
    qsizetype pos = 0, gaps = 0;
    for (QChar c : query) {
        if (c.isSpace())
            continue;
        const auto at = text.indexOf(c, pos, Qt::CaseInsensitive);
        if (at < 0)
            return -1;
        gaps += at - pos;
        pos = at + 1;
    }
    return 1000 + int(gaps);
}

void QuickOpen::filter()
{
    const QString q = m_query->text().trimmed();
    QList<std::pair<int, int>> hits;
    for (int i = 0; i < m_items.size(); ++i)
        if (const int s = score(m_items[i].text, q); s >= 0) hits.append({s, i});
    std::stable_sort(hits.begin(), hits.end(), [](auto a, auto b) { return a.first < b.first; });
    m_list->clear();
    for (qsizetype i = 0; i < std::min<qsizetype>(hits.size(), 100); ++i) {
        const Item &it = m_items[hits[i].second];
        auto *w = new QListWidgetItem(it.hint.isEmpty() ? it.text : it.text + "      " + it.hint, m_list);
        w->setData(Qt::UserRole, hits[i].second);
    }
    m_list->setCurrentRow(0);
}

void QuickOpen::choose()
{
    auto *w = m_list->currentItem();
    if (!w)
        return;
    const auto run = m_items[w->data(Qt::UserRole).toInt()].run;
    close();
    // After this popup is gone, so that `run` may open dialogs of its own.
    QMetaObject::invokeMethod(parent(), run, Qt::QueuedConnection);
}

bool QuickOpen::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(e)->key();
        if (key == Qt::Key_Down || key == Qt::Key_Up) {
            m_list->setCurrentRow(std::clamp(m_list->currentRow() + (key == Qt::Key_Down ? 1 : -1), 0, std::max(0, m_list->count() - 1)));
            return true;
        }
    }
    return QDialog::eventFilter(o, e);
}
