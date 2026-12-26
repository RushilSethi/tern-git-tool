#include "diff.h"
#include <algorithm>

namespace {

// "@@ -a[,b] +c[,d] @@ section"
bool parseHunkHeader(const QByteArray &line, Hunk &h)
{
    if (!line.startsWith("@@ -"))
        return false;
    const int end = line.indexOf(" @@", 4);
    const int plus = line.indexOf(" +", 4);
    if (end < 0 || plus < 0 || plus > end)
        return false;
    auto range = [](const QByteArray &s, int &start, int &count) {
        const int comma = s.indexOf(',');
        bool ok1 = false, ok2 = true;
        start = (comma < 0 ? s : s.left(comma)).toInt(&ok1);
        count = comma < 0 ? 1 : s.mid(comma + 1).toInt(&ok2);
        return ok1 && ok2;
    };
    h.section = line.mid(end + 3).trimmed();
    return range(line.mid(4, plus - 4), h.oldStart, h.oldCount)
        && range(line.mid(plus + 2, end - plus - 2), h.newStart, h.newCount);
}

// "+++ b/x" -> "--- a/x" and the reverse, keeping git's own path quoting.
QByteArray otherSide(QByteArray line)
{
    const bool wasNew = line.startsWith("+++ ");
    line.replace(0, 4, wasNew ? "--- " : "+++ ");
    const int at = line.size() > 4 && line[4] == '"' ? 5 : 4;
    line[at] = wasNew ? 'a' : 'b';
    return line;
}

} // namespace

QList<FileDiff> parseDiff(const QByteArray &raw)
{
    QList<FileDiff> files;
    qsizetype pos = 0;
    int oldLeft = 0, newLeft = 0, oldNo = 0, newNo = 0;
    while (pos < raw.size()) {
        qsizetype nl = raw.indexOf('\n', pos);
        if (nl < 0)
            nl = raw.size();
        const QByteArray line = raw.mid(pos, nl - pos);
        pos = nl + 1;

        // Inside a hunk the counts decide, so content that looks like a
        // header ("--- x") is still read as content.
        if (oldLeft > 0 || newLeft > 0) {
            if (line.startsWith('\\')) {
                auto &lines = files.last().hunks.last().lines;
                if (!lines.isEmpty())
                    lines.last().noEol = true;
                continue;
            }
            DiffLine d;
            const char c = line.isEmpty() ? ' ' : line[0];
            d.kind = c == '+' ? DiffLine::Add : c == '-' ? DiffLine::Del : DiffLine::Context;
            d.text = line.mid(1);
            if (d.kind != DiffLine::Add) { d.oldNo = oldNo++; --oldLeft; }
            if (d.kind != DiffLine::Del) { d.newNo = newNo++; --newLeft; }
            files.last().hunks.last().lines.append(d);
            continue;
        }
        if (line.startsWith("diff --git ")) {
            files.append(FileDiff{});
            files.last().header.append(line);
            continue;
        }
        if (files.isEmpty())
            continue;
        FileDiff &f = files.last();
        Hunk h;
        if (parseHunkHeader(line, h)) {
            oldLeft = h.oldCount; newLeft = h.newCount;
            oldNo = h.oldStart; newNo = h.newStart;
            f.hunks.append(h);
        } else if (line.startsWith('\\')) {
            if (!f.hunks.isEmpty() && !f.hunks.last().lines.isEmpty())
                f.hunks.last().lines.last().noEol = true;
        } else if (f.hunks.isEmpty()) {
            f.header.append(line);
            if (line.startsWith("new file mode")) f.isNew = true;
            else if (line.startsWith("deleted file mode")) f.isDeleted = true;
            else if (line.startsWith("Binary files ") || line == "GIT binary patch") f.binary = true;
        }
    }
    return files;
}

QByteArray buildPatch(const FileDiff &file, const LineSet &selected, PatchDirection dir)
{
    const bool fwd = dir == PatchDirection::Forward;
    // Lines of `keep` already exist in the file being patched, so when they
    // are not selected they turn into context. The other kind is dropped.
    const auto keep = fwd ? DiffLine::Del : DiffLine::Add;

    struct Out { char tag; QByteArray text; bool noEol; };
    QByteArray body;
    int delta = 0;
    bool all = true;

    for (int hi = 0; hi < file.hunks.size(); ++hi) {
        const Hunk &h = file.hunks[hi];
        QList<Out> out;
        bool changed = false;
        for (int li = 0; li < h.lines.size(); ++li) {
            const DiffLine &l = h.lines[li];
            if (l.kind == DiffLine::Context) {
                out.append({' ', l.text, l.noEol});
            } else if (selected.contains({hi, li})) {
                out.append({char(l.kind), l.text, l.noEol});
                changed = true;
            } else {
                all = false;
                if (l.kind == keep)
                    out.append({' ', l.text, l.noEol});
            }
        }
        if (!changed)
            continue;

        // A line without a final newline must be last on its side. If the
        // result now continues after it, that line gains a newline there.
        const char baseTag = fwd ? '-' : '+';
        const char resultTag = fwd ? '+' : '-';
        for (int i = 0; i < out.size(); ++i) {
            if (!out[i].noEol || out[i].tag == baseTag)
                continue;
            bool more = false;
            for (int j = i + 1; j < out.size(); ++j)
                more |= out[j].tag != baseTag;
            if (!more)
                continue;
            if (out[i].tag == resultTag) {
                out[i].noEol = false;
            } else {
                const QByteArray text = out[i].text;
                out[i].tag = baseTag;
                out.insert(i + 1, {resultTag, text, false});
                ++i;
            }
        }

        int oldCount = 0, newCount = 0;
        QByteArray lines;
        for (const Out &o : out) {
            oldCount += o.tag != '+';
            newCount += o.tag != '-';
            lines += o.tag + o.text + '\n';
            if (o.noEol)
                lines += "\\ No newline at end of file\n";
        }
        // For an empty side git names the line before the change instead.
        auto first = [](int start, int count) { return count == 0 ? start + 1 : start; };
        auto shown = [](int firstLine, int count) { return count == 0 ? firstLine - 1 : firstLine; };
        int oldFirst, newFirst;
        if (fwd) {
            oldFirst = first(h.oldStart, h.oldCount);
            newFirst = oldFirst + delta;
        } else {
            newFirst = first(h.newStart, h.newCount);
            oldFirst = newFirst - delta;
        }
        delta += newCount - oldCount;
        body += "@@ -" + QByteArray::number(shown(oldFirst, oldCount)) + ',' + QByteArray::number(oldCount)
              + " +" + QByteArray::number(shown(newFirst, newCount)) + ',' + QByteArray::number(newCount)
              + " @@\n" + lines;
    }
    if (body.isEmpty())
        return {};

    // Partly undoing a file's creation, or partly staging its deletion,
    // leaves the file in place: describe that as an ordinary edit.
    const bool asEdit = !all && ((fwd && file.isDeleted) || (!fwd && file.isNew));
    QByteArray head;
    for (const QByteArray &line : file.header) {
        if (asEdit) {
            if (line.startsWith("new file mode") || line.startsWith("deleted file mode")
                || line.startsWith("index "))
                continue;
            if (line == "--- /dev/null") {
                for (const QByteArray &o : file.header)
                    if (o.startsWith("+++ ")) head += otherSide(o) + '\n';
                continue;
            }
            if (line == "+++ /dev/null") {
                for (const QByteArray &o : file.header)
                    if (o.startsWith("--- ")) head += otherSide(o) + '\n';
                continue;
            }
        }
        head += line + '\n';
    }
    return head + body;
}

WordSpan wordSpan(const QByteArray &a, const QByteArray &b)
{
    auto word = [](char c) { return uchar(c) >= 0x80 || isalnum(uchar(c)) || c == '_'; };
    const int n = int(std::min(a.size(), b.size()));
    int p = 0;
    while (p < n && a[p] == b[p]) ++p;
    int s = 0;
    while (s < n - p && a[a.size() - 1 - s] == b[b.size() - 1 - s]) ++s;
    // Widen to whole words (and so never split a UTF-8 sequence).
    auto inWord = [&](const QByteArray &t, qsizetype i) {
        return i > 0 && i < t.size() && word(t[i - 1]) && word(t[i]);
    };
    while (p > 0 && (inWord(a, p) || inWord(b, p))) --p;
    while (s > 0 && (inWord(a, a.size() - s) || inWord(b, b.size() - s))) --s;
    return {p, int(a.size()) - s - p, p, int(b.size()) - s - p};
}
