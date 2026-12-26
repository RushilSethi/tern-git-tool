#pragma once
#include "theme.h"
#include <QPainter>
#include <QStyledItemDelegate>

// Rows of the timeline: a line of dots with a title and a quieter second line.
class TimelineDelegate : public QStyledItemDelegate {
public:
    enum Look { Heading, Now, Auto, Kept, AtCommit, Plain };
    enum { LookRole = Qt::UserRole + 20, DetailRole };
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &o, const QModelIndex &i) const override
    {
        const int h = o.fontMetrics.height();
        return {120, i.data(LookRole).toInt() == Heading ? h + 12 : h * 2 + 12};
    }
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override
    {
        const auto look = Look(i.data(LookRole).toInt());
        const QFontMetrics &fm = o.fontMetrics;
        const QRect r(0, o.rect.top(), o.rect.right() + 1, o.rect.height());
        p->save();
        if (look == Heading) {
            p->fillRect(r, theme::base);
            p->setPen(theme::muted);
            p->drawText(r.adjusted(12, 4, -8, 0), Qt::AlignVCenter, i.data().toString());
            p->restore();
            return;
        }
        p->fillRect(r, o.state & QStyle::State_Selected ? theme::pick : theme::base);
        p->setRenderHint(QPainter::Antialiasing);
        const QPointF at(20, r.top() + 6 + fm.height() / 2.0);
        if (look != Plain) {
            p->setPen(QPen(theme::line, 2));
            p->drawLine(QPointF(20, look == Now ? at.y() : r.top()), QPointF(20, r.bottom() + 1));
        }
        const QColor c = look == AtCommit ? theme::addFg : look == Kept || look == Now ? theme::coral : theme::muted;
        p->setPen(QPen(c, 2));
        p->setBrush(look == Kept || look == AtCommit ? c : theme::base);
        p->drawEllipse(at, look == Auto || look == Plain ? 3.5 : 5, look == Auto || look == Plain ? 3.5 : 5);
        const QRect t = r.adjusted(38, 6, -10, -6);
        p->setPen(theme::text);
        QFont f = o.font;
        f.setBold(look == Kept || look == Now);
        p->setFont(f);
        p->drawText(t, Qt::AlignTop, QFontMetrics(f).elidedText(i.data().toString(), Qt::ElideRight, t.width()));
        p->setFont(o.font);
        p->setPen(theme::muted);
        p->drawText(t, Qt::AlignBottom, fm.elidedText(i.data(DetailRole).toString(), Qt::ElideRight, t.width()));
        p->restore();
    }
};
