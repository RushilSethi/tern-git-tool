#include "merge3.h"
#include <algorithm>

TextLines splitLines(const QString &text)
{
    TextLines t;
    t.finalNewline = text.isEmpty() || text.endsWith('\n');
    if (text.isEmpty())
        return t;
    t.lines = text.split('\n');
    if (t.finalNewline)
        t.lines.removeLast();
    return t;
}

QList<Edit> editsFromDiff(const FileDiff &d)
{
    QList<Edit> out;
    for (const Hunk &h : d.hunks)
        out.append({h.oldCount ? h.oldStart - 1 : h.oldStart, h.oldCount,
                    h.newCount ? h.newStart - 1 : h.newStart, h.newCount});
    return out;
}

QList<MergeChunk> merge3(const QStringList &base, const QStringList &ours, const QStringList &theirs,
                         const QList<Edit> &a, const QList<Edit> &b)
{
    QList<MergeChunk> out;
    qsizetype i = 0, j = 0;
    int shiftA = 0, shiftB = 0; // side line minus base line, before this chunk
    while (i < a.size() || j < b.size()) {
        int from = std::min(i < a.size() ? a[i].base : INT_MAX, j < b.size() ? b[j].base : INT_MAX);
        int to = from;
        int growA = 0, growB = 0;
        bool inA = false, inB = false;
        // Edits that overlap or touch belong together, as in git.
        for (bool more = true; more;) {
            more = false;
            if (i < a.size() && a[i].base <= to) {
                to = std::max(to, a[i].base + a[i].baseLen);
                growA += a[i].len - a[i].baseLen;
                ++i;
                inA = more = true;
            }
            if (j < b.size() && b[j].base <= to) {
                to = std::max(to, b[j].base + b[j].baseLen);
                growB += b[j].len - b[j].baseLen;
                ++j;
                inB = more = true;
            }
        }
        MergeChunk c{MergeChunk::Conflict, from, to - from, from + shiftA, to - from + growA,
                     from + shiftB, to - from + growB};
        shiftA += growA;
        shiftB += growB;
        const auto baseText = base.mid(c.base, c.baseLen);
        const auto oursText = ours.mid(c.ours, c.oursLen);
        const auto theirsText = theirs.mid(c.theirs, c.theirsLen);
        if (oursText == baseText && theirsText == baseText)
            continue; // only the final newline differs
        if (oursText == theirsText)
            c.kind = MergeChunk::Same;
        else if (!inB || theirsText == baseText)
            c.kind = MergeChunk::Ours;
        else if (!inA || oursText == baseText)
            c.kind = MergeChunk::Theirs;
        out.append(c);
    }
    return out;
}
