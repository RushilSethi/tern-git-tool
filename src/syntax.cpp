#include "syntax.h"
#include <QSet>

namespace syntax {

Lang langFor(const QString &path)
{
    const QString file = path.section('/', -1).toLower();
    const QString ext = file.contains('.') ? file.section('.', -1) : QString();
    static const QSet<QString> c{"c", "h", "cc", "cpp", "cxx", "hpp", "hh", "m", "mm", "java", "kt", "kts", "js", "jsx",
        "mjs", "cjs", "ts", "tsx", "go", "rs", "swift", "dart", "cs", "php", "scala", "groovy", "gradle", "css", "scss",
        "less", "proto"};
    static const QSet<QString> sh{"sh", "bash", "zsh", "yml", "yaml", "toml", "ini", "conf", "properties", "env", "rb",
        "pl", "cmake", "mk", "tf"};
    static const QSet<QString> ml{"html", "htm", "xml", "svg", "vue", "xhtml", "plist"};
    if (c.contains(ext)) return CLike;
    if (ext == "py" || ext == "pyi") return Python;
    if (sh.contains(ext) || file == "dockerfile" || file == "makefile" || file == ".gitignore" || file == "cmakelists.txt")
        return Shell;
    if (ml.contains(ext)) return Markup;
    if (ext == "json" || ext == "arb") return Json;
    if (ext == "sql") return Sql;
    if (ext == "md" || ext == "markdown") return Markdown;
    return Plain;
}

static const QSet<QString> &words(Lang lang)
{
    static const auto set = [](const char *s) {
        const auto l = QString::fromLatin1(s).split(' ');
        return QSet<QString>(l.begin(), l.end());
    };
    static const QSet<QString> c = set(
        "abstract as async await auto bool boolean break byte case catch char class const constexpr continue data "
        "default defer delete do double dynamic else enum explicit export extends extension extern false final finally "
        "float fn for from func fun function go goto if impl implements import in include inline instanceof int "
        "interface internal is late let long match mod mut namespace native new nil null nullptr object of open operator "
        "out override package private protected protocol pub public readonly ref required return sealed self short "
        "signed sizeof static struct super suspend switch synchronized template this throw throws trait true try type "
        "typedef typename typeof undefined union unsigned use using val var virtual void volatile when where while with yield");
    static const QSet<QString> py = set(
        "False None True and as assert async await break class continue def del elif else except finally for from global "
        "if import in is lambda match nonlocal not or pass raise return self try while with yield");
    static const QSet<QString> sh = set(
        "if then else elif fi for while until do done case esac function in return export local true false null yes no on "
        "off def end module require begin rescue unless set FROM RUN COPY CMD ENV WORKDIR ENTRYPOINT EXPOSE ARG");
    static const QSet<QString> js = set("true false null");
    static const QSet<QString> sql = set(
        "add all alter and as asc begin between by case cascade check column commit constraint create default delete desc "
        "distinct drop else end exists foreign from full group having if in index inner insert into is join key left like "
        "limit not null offset on or order outer primary references returning right rollback select set table then "
        "transaction union unique update values view when where with");
    static const QSet<QString> none;
    switch (lang) {
    case CLike: return c;
    case Python: return py;
    case Shell: return sh;
    case Json: return js;
    case Sql: return sql;
    default: return none;
    }
}

QList<Span> lex(const QString &s, Lang lang, int &state)
{
    enum { Normal, BlockComment, Back, Triple2, Triple1, Fence, Tag };
    QList<Span> out;
    const int n = int(s.size());
    int i = 0;
    auto until = [&](const QString &end, Token t, int from) {
        const int at = int(s.indexOf(end, i));
        const int stop = at < 0 ? n : at + int(end.size());
        out.append({from, stop - from, t});
        i = stop;
        return at >= 0;
    };
    if (lang == Plain)
        return out;
    if (lang == Markdown) {
        if (s.startsWith("```")) { state = state == Fence ? Normal : Fence; out.append({0, n, Comment}); }
        else if (state == Fence) out.append({0, n, Literal});
        else if (s.startsWith('#')) out.append({0, n, Keyword});
        else for (; (i = int(s.indexOf('`', i))) >= 0;) { const int from = i++; until("`", Literal, from); }
        return out;
    }
    if (state == BlockComment && !until(lang == Markup ? "-->" : "*/", Comment, 0)) return out;
    if (state == Back && !until("`", Literal, 0)) return out;
    if (state == Triple2 && !until("\"\"\"", Literal, 0)) return out;
    if (state == Triple1 && !until("'''", Literal, 0)) return out;
    if (state != Tag)
        state = Normal;

    const auto &kw = words(lang);
    while (i < n) {
        const QChar c = s[i];
        const int from = i;
        const auto rest = QStringView(s).mid(i);
        if (lang == Markup) {
            if (rest.startsWith(u"<!--")) {
                i += 4;
                if (!until("-->", Comment, from)) { state = BlockComment; return out; }
            } else if (state == Normal && c == '<') {
                ++i;
                while (i < n && (s[i].isLetterOrNumber() || QStringView(u"/!?:-_.").contains(s[i]))) ++i;
                out.append({from, i - from, Keyword});
                state = Tag;
            } else if (state == Tag && c == '>') {
                ++i;
                state = Normal;
            } else if (state == Tag && (c == '"' || c == '\'')) {
                ++i;
                until(c, Literal, from);
            } else {
                ++i;
            }
            continue;
        }
        if (lang == CLike || lang == Sql) {
            if (rest.startsWith(u"/*")) {
                i += 2;
                if (!until("*/", Comment, from)) { state = BlockComment; return out; }
                continue;
            }
            if ((lang == CLike && rest.startsWith(u"//")) || (lang == Sql && rest.startsWith(u"--"))) {
                out.append({i, n - i, Comment});
                return out;
            }
        }
        if ((lang == Python || (lang == Shell && (i == 0 || s[i - 1].isSpace()))) && c == '#') {
            out.append({i, n - i, Comment});
            return out;
        }
        if (rest.startsWith(u"\"\"\"") && (lang == Python || lang == CLike)) {
            i += 3;
            if (!until("\"\"\"", Literal, from)) { state = Triple2; return out; }
            continue;
        }
        if (rest.startsWith(u"'''") && lang == Python) {
            i += 3;
            if (!until("'''", Literal, from)) { state = Triple1; return out; }
            continue;
        }
        if (c == '`' && lang == CLike) {
            ++i;
            if (!until("`", Literal, from)) { state = Back; return out; }
            continue;
        }
        if (c == '"' || c == '\'') {
            ++i;
            while (i < n && s[i] != c) i += s[i] == '\\' ? 2 : 1;
            i = qMin(i + 1, n);
            out.append({from, i - from, Literal});
            continue;
        }
        if (c.isDigit()) {
            while (i < n && (s[i].isLetterOrNumber() || s[i] == '.' || s[i] == '_')) ++i;
            out.append({from, i - from, Number});
            continue;
        }
        if (c.isLetter() || c == '_' || c == '$' || c == '@') {
            ++i;
            while (i < n && (s[i].isLetterOrNumber() || s[i] == '_')) ++i;
            const QString w = s.mid(from, i - from);
            if (kw.contains(lang == Sql ? w.toLower() : w))
                out.append({from, i - from, Keyword});
            else if ((lang == CLike || lang == Python) && (c == '@' || c.isUpper() || (i < n && s[i] == '(')))
                out.append({from, i - from, Name});
            continue;
        }
        ++i;
    }
    return out;
}
}
