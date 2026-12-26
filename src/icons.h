#pragma once
#include "theme.h"
#include <QIcon>
#include <QPainter>
#include <QPixmap>

// Line icons for the sidebar strip, drawn on a 24-unit grid.
inline QIcon stripIcon(int which)
{
    QIcon icon;
    for (bool on : {false, true}) {
        QPixmap px(72, 72);
        px.fill(Qt::transparent);
        QPainter p(&px);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(3, 3);
        const QColor c = on ? theme::coral : theme::muted;
        p.setPen(QPen(c, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (which == 0) { // files: two stacked sheets
            p.drawPolyline(QPolygonF({{8, 6}, {8, 3.5}, {20, 3.5}, {20, 17}, {17, 17}}));
            p.drawRect(QRectF(4, 7, 12.5, 14));
        } else if (which == 1) { // changes: plus over minus
            p.drawLine(QPointF(12, 4), QPointF(12, 14));
            p.drawLine(QPointF(7, 9), QPointF(17, 9));
            p.drawLine(QPointF(7, 19), QPointF(17, 19));
        } else if (which == 2) { // history: a fork
            p.drawLine(QPointF(7, 7.5), QPointF(7, 16.5));
            p.drawPolyline(QPolygonF({{7, 15}, {17, 11}, {17, 8.5}}));
            p.setBrush(c);
            for (QPointF at : {QPointF(7, 5.5), QPointF(7, 18.5), QPointF(17, 6.5)}) p.drawEllipse(at, 1.9, 1.9);
        } else { // timeline: a clock
            p.drawEllipse(QPointF(12, 12), 8.5, 8.5);
            p.drawPolyline(QPolygonF({{12, 7}, {12, 12.5}, {15.5, 14.5}}));
        }
        px.setDevicePixelRatio(3);
        p.end();
        icon.addPixmap(px, QIcon::Normal, on ? QIcon::On : QIcon::Off);
    }
    return icon;
}
