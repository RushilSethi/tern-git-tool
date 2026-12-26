#pragma once
#include <QList>
#include <QString>

// A small line-by-line lexer: enough colour to read code by, cheap enough to
// run while painting.
namespace syntax {
enum Lang { Plain, CLike, Python, Shell, Markup, Json, Sql, Markdown };
enum Token { Keyword, Literal, Number, Comment, Name };
struct Span { int start, len; Token token; };

Lang langFor(const QString &path);
// `state` carries open comments and strings from line to line; start with 0.
QList<Span> lex(const QString &line, Lang lang, int &state);
}
