#pragma once
#include "theme.h"
#include <QApplication>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>

// A tern in flight: two swept wings and a coral beak.
inline QIcon appIcon()
{
    QPixmap px(256, 256);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(theme::panel);
    p.drawRoundedRect(QRectF(16, 16, 224, 224), 52, 52);
    QPainterPath wings(QPointF(40, 92));
    wings.cubicTo(84, 84, 112, 104, 128, 140);
    wings.cubicTo(144, 104, 172, 84, 216, 92);
    wings.cubicTo(180, 108, 156, 140, 128, 196);
    wings.cubicTo(100, 140, 76, 108, 40, 92);
    p.setBrush(theme::text);
    p.drawPath(wings);
    p.setBrush(theme::coral);
    p.drawPolygon(QPolygonF({{112, 164}, {144, 164}, {128, 196}}));
    return QIcon(px);
}

inline void applyLook(QApplication &app)
{
    app.setApplicationName("Tern");
    app.setStyle("Fusion");
    app.setWindowIcon(appIcon());
    QPalette c;
    c.setColor(QPalette::Window, theme::panel);
    c.setColor(QPalette::Base, theme::base);
    c.setColor(QPalette::AlternateBase, theme::panel);
    c.setColor(QPalette::Button, theme::raised);
    for (auto r : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText, QPalette::ToolTipText, QPalette::HighlightedText})
        c.setColor(r, theme::text);
    c.setColor(QPalette::ToolTipBase, theme::raised);
    c.setColor(QPalette::Highlight, theme::pick);
    c.setColor(QPalette::PlaceholderText, theme::muted);
    for (auto r : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText})
        c.setColor(QPalette::Disabled, r, theme::muted.darker(130));
    app.setPalette(c);
    app.setStyleSheet(QString(
        "QTreeView,QListView{border:0;outline:0}"
        "QTreeView::item{padding:3px 0}"
        "QToolBar{border:0;border-bottom:1px solid %1;padding:4px;spacing:6px}"
        "QSplitter::handle{background:%1}"
        "QPushButton{background:%2;border:0;border-radius:5px;padding:5px 12px}"
        "QPushButton#commit:enabled{background:%3;color:%4;font-weight:600}"
        "QPlainTextEdit{background:%4;border:1px solid %1;border-radius:5px}"
        "QPlainTextEdit:focus{border-color:%3}"
        "QCheckBox::indicator{width:13px;height:13px;border:1px solid %6;border-radius:3px;background:%4}"
        "QCheckBox::indicator:checked{background:%3;border-color:%3}"
        "QLabel#title{font-weight:600;padding-left:10px}"
        "QLabel#notice{background:%5;padding:8px 12px}"
        "QWidget#noticeBar{background:%2}"
        "QWidget#operation{background:%7}"
        "QWidget#strip{border-right:1px solid %1}"
        "QToolButton{border:0;border-radius:6px;padding:5px 0;color:%6}"
        "QToolButton:checked{background:%4;color:%3}"
        "QPushButton:hover{background:%1}"
        "QPushButton:disabled{color:#6d7077}"
        "QPushButton#quick:enabled,QPushButton#quickHere:enabled,QPushButton#autoMerge:enabled,QPushButton#finishMerge,QPushButton#restoreAll:enabled,QPushButton#undo{background:%3;color:%4;font-weight:600}"
        "QPushButton#view{background:transparent;color:%6;padding:5px 9px}"
        "QPushButton#view:checked{background:%2;color:%3}"
        "QPushButton#branch{font-weight:600}"
        "QLineEdit{background:%4;border:1px solid %1;border-radius:5px;padding:5px 8px}"
        "QLineEdit:focus{border-color:%3}"
        "QTabBar::tab{background:%8;color:%6;padding:7px 12px;border:0;border-top:2px solid transparent}"
        "QTabBar::tab:selected{background:%4;color:%3;border-top-color:%3}"
        "QTabWidget::pane{border:0}")
        .arg(theme::line.name(), theme::raised.name(), theme::coral.name(), theme::base.name(), theme::delBg.name(), theme::muted.name(), theme::changeBg.name(), theme::panel.name()));
}
