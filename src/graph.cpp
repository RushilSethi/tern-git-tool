#include "graph.h"

short GraphLayout::take(const QByteArray &hash, short color)
{
    for (qsizetype i = 0; i < m_lanes.size(); ++i)
        if (m_lanes[i].waiting.isEmpty()) {
            m_lanes[i] = {hash, color};
            return short(i);
        }
    m_lanes.append({hash, color});
    return short(m_lanes.size() - 1);
}

GraphRow GraphLayout::add(const QByteArray &hash, const QList<QByteArray> &parents)
{
    GraphRow row;
    int col = -1;
    for (qsizetype i = 0; i < m_lanes.size() && col < 0; ++i)
        if (m_lanes[i].waiting == hash)
            col = int(i);
    if (col < 0) {
        row.color = m_nextColor++;
        col = take(hash, row.color);
    } else {
        row.color = m_lanes[col].color;
        for (qsizetype i = 0; i < m_lanes.size(); ++i)
            if (m_lanes[i].waiting == hash)
                row.top.append({short(i), short(col), m_lanes[i].color});
    }
    row.column = short(col);

    for (qsizetype i = 0; i < m_lanes.size(); ++i) {
        Lane &l = m_lanes[i];
        if (l.waiting == hash) {
            l.waiting.clear();
        } else if (!l.waiting.isEmpty()) {
            row.top.append({short(i), short(i), l.color});
            row.bottom.append({short(i), short(i), l.color});
        }
    }
    row.width = short(m_lanes.size());

    for (qsizetype p = 0; p < parents.size(); ++p) {
        int at = -1;
        for (qsizetype i = 0; i < m_lanes.size() && at < 0; ++i)
            if (m_lanes[i].waiting == parents[p])
                at = int(i);
        if (at < 0) {
            if (p == 0) {
                m_lanes[col] = {parents[p], row.color};
                at = col;
            } else {
                at = take(parents[p], m_nextColor++);
            }
        }
        row.bottom.append({short(col), short(at), p == 0 ? row.color : m_lanes[at].color});
    }
    row.width = qMax(row.width, short(m_lanes.size()));
    while (!m_lanes.isEmpty() && m_lanes.last().waiting.isEmpty())
        m_lanes.removeLast();
    return row;
}
