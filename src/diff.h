#pragma once
#include <QByteArray>
#include <QList>
#include <QSet>
#include <utility>

struct DiffLine {
    enum Kind : char { Context = ' ', Add = '+', Del = '-' };
    Kind kind = Context;
    QByteArray text;    // without the trailing '\n'; a '\r' is kept
    int oldNo = 0;      // 1-based, 0 when absent on that side
    int newNo = 0;
    bool noEol = false; // followed by "\ No newline at end of file"
};

struct Hunk {
    int oldStart = 0, oldCount = 0, newStart = 0, newCount = 0;
    QByteArray section;
    QList<DiffLine> lines;
};

struct FileDiff {
    QList<QByteArray> header; // raw lines from "diff --git" up to the first hunk
    QList<Hunk> hunks;
    bool binary = false;
    bool isNew = false;
    bool isDeleted = false;
};

using LineRef = std::pair<int, int>; // hunk index, line index
using LineSet = QSet<LineRef>;

QList<FileDiff> parseDiff(const QByteArray &raw);

enum class PatchDirection {
    Forward, // applied to the old side: staging
    Reverse  // applied with --reverse to the new side: unstaging, discarding
};

// A patch holding only the selected added/removed lines. Empty if none are.
QByteArray buildPatch(const FileDiff &file, const LineSet &selected, PatchDirection dir);

// The differing middle of two lines, as {start, length} in each.
struct WordSpan { int aStart, aLen, bStart, bLen; };
WordSpan wordSpan(const QByteArray &a, const QByteArray &b);
