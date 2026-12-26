#pragma once
#include <QByteArray>
#include <QList>

struct GraphEdge { short from, to, color; };

struct GraphRow {
    short column = 0;
    short color = 0;
    QList<GraphEdge> top;    // from the row's upper edge to its middle
    QList<GraphEdge> bottom; // from the middle to the lower edge
    short width = 1;
};

// Feed commits newest first, children before parents. Only the open lanes are
// kept between calls, so history can be laid out as it is loaded.
class GraphLayout {
public:
    GraphRow add(const QByteArray &hash, const QList<QByteArray> &parents);
private:
    struct Lane { QByteArray waiting; short color = 0; }; // empty = free
    short take(const QByteArray &hash, short color);
    QList<Lane> m_lanes;
    short m_nextColor = 0;
};
