#include "codeedit.h"
#include "theme.h"
#include <QEvent>
#include <QFontDatabase>
#include <QPainter>
#include <QTextBlock>
#include <cmath>

namespace {
class Colors : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;
    syntax::Lang lang = syntax::Plain;
    void highlightBlock(const QString &text) override
    {
        if (lang == syntax::Plain || text.size() > 20000)
            return;
        int state = std::max(0, previousBlockState());
        for (const auto &s : syntax::lex(text, lang, state))
            setFormat(s.start, s.len, theme::syntax[s.token]);
        setCurrentBlockState(state);
    }
};
}

CodeEdit::CodeEdit(QWidget *parent) : QPlainTextEdit(parent), m_numbers(new QWidget(this))
{
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    // By style sheet, because the application one overrides setFont().
    setStyleSheet(QString("CodeEdit{border:0;border-radius:0;background:%1;font-family:'%2'}").arg(theme::base.name(), f.family()));
    f.setPointSizeF(font().pointSizeF());
    document()->setDefaultFont(f);
    setLineWrapMode(NoWrap);
    setTabStopDistance(QFontMetricsF(f).horizontalAdvance(' ') * 4);
    m_colors = new Colors(document());
    m_numbers->installEventFilter(this);
    connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeEdit::place);
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &r, int dy) {
        if (dy) m_numbers->scroll(0, dy);
        else m_numbers->update(0, r.y(), m_numbers->width(), r.height());
    });
    place();
}

void CodeEdit::setLanguage(const QString &path)
{
    auto *c = static_cast<Colors *>(m_colors);
    const auto lang = syntax::langFor(path);
    if (c->lang == lang)
        return;
    c->lang = lang;
    c->rehighlight();
}

QString CodeEdit::rawText(const QTextDocument *doc)
{
    return doc->toRawText().replace(QChar(0x2029), '\n');
}

void CodeEdit::place()
{
    const int digits = std::max<int>(3, int(QString::number(blockCount()).size()));
    const int w = fontMetrics().horizontalAdvance('0') * (digits + 2);
    setViewportMargins(w, 0, 0, 0);
    m_numbers->setGeometry(contentsRect().left(), contentsRect().top(), w, contentsRect().height());
}

void CodeEdit::resizeEvent(QResizeEvent *e)
{
    QPlainTextEdit::resizeEvent(e);
    place();
}

int CodeEdit::lineTop(int line) const
{
    // Lines never wrap, so they all have the same height.
    const QTextBlock b = firstVisibleBlock();
    const double top = blockBoundingGeometry(b).translated(contentOffset()).top();
    return int(std::lround(top + (line - b.blockNumber()) * blockBoundingRect(b).height()));
}

void CodeEdit::paintEvent(QPaintEvent *e)
{
    if (!m_bands.isEmpty()) {
        QPainter p(viewport());
        for (const Band &b : m_bands) {
            const int y = lineTop(b.line);
            p.fillRect(0, y - (b.count ? 0 : 1), viewport()->width(), b.count ? lineTop(b.line + b.count) - y : 2, b.color);
        }
    }
    QPlainTextEdit::paintEvent(e);
}

bool CodeEdit::eventFilter(QObject *o, QEvent *e)
{
    if (o != m_numbers || e->type() != QEvent::Paint)
        return QPlainTextEdit::eventFilter(o, e);
    QPainter p(m_numbers);
    p.fillRect(m_numbers->rect(), theme::base);
    p.setFont(document()->defaultFont());
    p.setPen(theme::muted.darker(130));
    const int pad = p.fontMetrics().horizontalAdvance('0');
    for (int line = firstLine(); line < blockCount(); ++line) {
        const int y = lineTop(line);
        if (y > m_numbers->height())
            break;
        p.drawText(QRect(0, y, m_numbers->width() - pad, p.fontMetrics().height()), Qt::AlignRight, QString::number(line + 1));
    }
    return true;
}
