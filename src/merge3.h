#pragma once
#include "diff.h"
#include <QStringList>

// Lines without their newline; whether the file ends in one is kept apart.
struct TextLines {
    QStringList lines;
    bool finalNewline = true;
};
TextLines splitLines(const QString &text);

struct Edit { int base, baseLen, start, len; }; // zero-based
QList<Edit> editsFromDiff(const FileDiff &zeroContextDiff);

struct MergeChunk {
    enum Kind { Ours, Theirs, Same, Conflict }; // who changed it
    Kind kind;
    int base, baseLen;
    int ours, oursLen;
    int theirs, theirsLen;
};
QList<MergeChunk> merge3(const QStringList &base, const QStringList &ours, const QStringList &theirs,
                         const QList<Edit> &toOurs, const QList<Edit> &toTheirs);
