#include "sourceedit.h"
#include "codehighlight.h"

#include <QColor>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <algorithm>

namespace {

// A block state above 0 means the block ends inside a fence: length * 2, +1 for ~.
const QRegularExpression fence(R"(^ {0,3}(`{3,}|~{3,}))");
// Indent and quote markers, then an optional list marker and task box.
const QRegularExpression prefix(
    R"(^([ \t]*(?:>[ \t]?)*)[ \t]*(?:([-*+]|(\d{1,9})([.)]))([ \t]+|$)(?:(\[[ xX]\])(?:[ \t]+|$))?)?)");
const QString unit = QStringLiteral("    ");
// Indexes into SourceEdit::m_styles: a color times 4, plus Bold and Italic.
enum Style : quint8 { Plain = 0, Marker = 4, Muted = 8, Link = 12, Code = 16, Bold = 1, Italic = 2 };

QString trimEnd(QString s) {
    while (!s.isEmpty() && s.back().isSpace())
        s.chop(1);
    return s;
}

bool newline(QTextCursor &c, bool markdown) {
    if (c.hasSelection())
        return false;
    const QTextBlock block = c.block();
    const QString text = block.text();
    const auto m = prefix.match(text);
    QString lead = m.captured(1);
    bool marker = m.hasCaptured(2);
    int length = m.capturedLength(0);
    // Outside Markdown and inside fences, only carry over indentation.
    if (!markdown || block.previous().userState() > 0) {
        static const QRegularExpression space("^[ \t]*");
        lead = space.match(text).captured();
        marker = false;
        length = lead.size();
    }
    if (c.positionInBlock() < length)
        return false;
    const bool quoted = !marker && lead.contains('>');
    if ((marker || quoted) && QStringView(text).mid(length).trimmed().isEmpty()) {
        // An empty item ends the list, an empty quote line drops one level.
        c.movePosition(QTextCursor::StartOfBlock);
        c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        c.insertText(trimEnd(marker ? lead : lead.left(lead.lastIndexOf('>'))));
        return true;
    }
    QString next = lead;
    if (marker) {
        next += m.hasCaptured(3) ? QString::number(m.captured(3).toLongLong() + 1) + m.captured(4) : m.captured(2);
        next += m.captured(5).isEmpty() ? QStringLiteral(" ") : m.captured(5);
        if (m.hasCaptured(6))
            next += QStringLiteral("[ ] ");
    }
    if (next.isEmpty())
        return false;
    c.insertText('\n' + next);
    return true;
}

bool indent(QTextCursor &c, bool in, bool markdown) {
    static const QRegularExpression item(R"(^[ \t]*(?:>[ \t]?)*[ \t]*(?:[-*+]|\d{1,9}[.)])(?:[ \t]|$))");
    QTextDocument *doc = c.document();
    const QTextBlock first = doc->findBlock(c.selectionStart());
    QTextBlock last = doc->findBlock(c.selectionEnd());
    if (last != first && c.selectionEnd() == last.position())
        last = last.previous();
    if (in && !c.hasSelection() && (!markdown || !item.match(first.text()).hasMatch())) {
        c.insertText(unit);
        return true;
    }
    const bool selected = c.hasSelection();
    QTextCursor edit(c);
    edit.beginEditBlock();
    for (QTextBlock b = first;; b = b.next()) {
        const QString text = b.text();
        edit.setPosition(b.position());
        if (in && !(first != last && text.trimmed().isEmpty())) {
            edit.insertText(unit);
        } else if (!in) {
            int n = 0;
            if (text.startsWith('\t'))
                n = 1;
            else
                while (n < unit.size() && n < text.size() && text[n] == ' ')
                    ++n;
            edit.setPosition(b.position() + n, QTextCursor::KeepAnchor);
            edit.removeSelectedText();
        }
        if (b == last)
            break;
    }
    edit.endEditBlock();
    if (selected) {
        c.setPosition(first.position());
        c.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
    }
    return true;
}

// Toggles a mark like ** around the selection, or opens an empty pair.
bool wrap(QTextCursor &c, const QString &mark) {
    const int n = mark.size();
    const int s = c.selectionStart(), e = c.selectionEnd();
    if (!c.hasSelection()) {
        c.insertText(mark + mark);
        c.setPosition(s + n);
        return true;
    }
    const QTextBlock block = c.block();
    if (c.document()->findBlock(s) != c.document()->findBlock(e))
        return false;
    // A run of n marks is this mark, a run of 3 is bold and italic together.
    const auto run = [&](const QString &t, int from, int step) {
        int r = 0;
        for (int i = from; i >= 0 && i < t.size() && t[i] == mark[0]; i += step)
            ++r;
        return r == n || r == 3;
    };
    const QString sel = c.selectedText();
    const QString text = block.text();
    const int bs = s - block.position(), be = e - block.position();
    c.beginEditBlock();
    if (sel.size() > 2 * n && run(sel, 0, 1) && run(sel, sel.size() - 1, -1)) {
        c.insertText(sel.mid(n, sel.size() - 2 * n));
        c.setPosition(s);
        c.setPosition(e - 2 * n, QTextCursor::KeepAnchor);
    } else if (bs >= n && be + n <= text.size() && run(text, bs - 1, -1) && run(text, be, 1)) {
        c.setPosition(e);
        c.setPosition(e + n, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        c.setPosition(s - n);
        c.setPosition(s, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        c.setPosition(s - n);
        c.setPosition(e - n, QTextCursor::KeepAnchor);
    } else {
        c.insertText(mark + sel + mark);
        c.setPosition(s + n);
        c.setPosition(e + n, QTextCursor::KeepAnchor);
    }
    c.endEditBlock();
    return true;
}

// [text]() with the cursor in the parentheses, or [](url) with it in the brackets.
bool link(QTextCursor &c) {
    static const QRegularExpression url(R"(^[a-z][a-z0-9+.-]*://\S+$)", QRegularExpression::CaseInsensitiveOption);
    const int s = c.selectionStart();
    if (c.document()->findBlock(s) != c.document()->findBlock(c.selectionEnd()))
        return false;
    const QString sel = c.selectedText();
    const bool isUrl = url.match(sel).hasMatch();
    c.insertText(isUrl ? "[](" + sel + ')' : '[' + sel + "]()");
    c.setPosition(isUrl || sel.isEmpty() ? s + 1 : s + sel.size() + 3);
    return true;
}

} // namespace

SourceEdit::SourceEdit(QTextDocument *doc, const QVariantMap &colors, const QString &language)
    : QSyntaxHighlighter(doc), m_language(language), m_code(codeLanguage(language)) {
    setColors(colors);
}

void SourceEdit::setLanguage(const QString &language) {
    if (language == m_language)
        return;
    m_language = language;
    m_code = codeLanguage(language);
    refresh();
}

void SourceEdit::setColors(const QVariantMap &colors) {
    m_palette = CodePalette(colors);
    const auto color = [&](const char *key) { return colors.value(key).value<QColor>(); };
    QTextCharFormat bases[5];
    bases[Marker / 4].setForeground(color("accent"));
    // The code palette's muted: the theme's is often too dark to read.
    bases[Muted / 4] = m_palette.muted;
    // Large fenced blocks should not compete with headings and links.
    const auto green = color("green"), ink = color("foreground");
    bases[Code / 4].setForeground(QColor::fromRgbF((green.redF() + ink.redF()) / 2,
                                                   (green.greenF() + ink.greenF()) / 2,
                                                   (green.blueF() + ink.blueF()) / 2));
    bases[Link / 4].setForeground(color("blue"));
    for (int i = 0; i < int(m_styles.size()); ++i) {
        m_styles[i] = bases[i / 4];
        if (i & Bold) m_styles[i].setFontWeight(QFont::Bold);
        if (i & Italic) m_styles[i].setFontItalic(true);
    }
    refresh();
}

void SourceEdit::refresh() {
    // Batch format changes, then finish layout on the GUI thread before Qt Quick paints.
    // A caller that already paused layout lays out once itself.
    const bool wasEnabled = document()->isLayoutEnabled();
    if (wasEnabled) document()->setLayoutEnabled(false);
    rehighlight();
    if (!wasEnabled) return;
    document()->setLayoutEnabled(true);
    document()->size();
}

void SourceEdit::highlightBlock(const QString &text) {
    if (m_language != u"markdown") {
        setCurrentBlockState(0);
        // Same limit as highlightCode(): large documents stay plain.
        if (document()->characterCount() <= 100000)
            codeTokens(text, m_code, m_palette, [this](int start, int length, const QTextCharFormat &format) {
                setFormat(start, length, format);
            });
        return;
    }
    const int state = previousBlockState();
    const auto f = fence.match(text);
    if (state > 0) {
        const bool closes = f.hasMatch() && f.captured(1)[0] == (state & 1 ? '~' : '`')
                         && f.capturedLength(1) >= state / 2 && QStringView(text).mid(f.capturedEnd()).trimmed().isEmpty();
        setFormat(0, text.size(), m_styles[closes ? Muted : Code]);
        setCurrentBlockState(closes ? 0 : state);
        return;
    }
    // A backtick fence's info string can't hold a backtick.
    if (f.hasMatch() && !(f.captured(1)[0] == '`' && text.indexOf('`', f.capturedEnd()) >= 0)) {
        setFormat(0, text.size(), m_styles[Muted]);
        setCurrentBlockState(f.capturedLength(1) * 2 + (f.captured(1)[0] == '~'));
        return;
    }
    setCurrentBlockState(0);
    // Qt's text layout can be quadratic in the number of formats on one line.
    const int n = int(text.size());
    if (n > 4096)
        return;

    static const QRegularExpression rule(R"(^ {0,3}([-*_])(?:[ \t]*\1){2,}[ \t]*$)");
    if (rule.match(text).hasMatch()) {
        setFormat(0, n, m_styles[Muted]);
        return;
    }
    // Combine the rules per character, then hand Qt one format per run.
    quint8 styles[4096];
    std::fill_n(styles, n, quint8(Plain));
    const auto mark = [&](qsizetype start, qsizetype length, auto change) {
        for (qsizetype i = start; i < start + length; ++i)
            styles[i] = change(styles[i]);
    };
    const auto bold = [](quint8 s) { return quint8(s | Bold); };
    const auto set = [](quint8 style) { return [style](quint8) { return style; }; };
    static const QRegularExpression heading(R"(^ {0,3}(#{1,6})(?:[ \t]|$))");
    if (const auto m = heading.match(text); m.hasMatch()) {
        mark(0, n, bold);
        mark(m.capturedStart(1), m.capturedLength(1), [](quint8 s) { return quint8((s & (Bold | Italic)) | Marker); });
    } else if (const auto m = prefix.match(text); m.capturedLength(0)) {
        for (int i = 0; i < m.capturedLength(1); ++i)
            if (text[i] == '>')
                styles[i] = Marker;
        for (int group : {2, 6})
            if (m.hasCaptured(group))
                mark(m.capturedStart(group), m.capturedLength(group), set(Marker));
    }

    // Skip the inline rules a line cannot match.
    if (text.contains('*') || text.contains('_')) {
        static const QRegularExpression strong(R"((\*\*|__)(?=\S)(.+?)(?<=\S)\1)");
        for (const auto &m : strong.globalMatch(text))
            mark(m.capturedStart(), m.capturedLength(), bold);
        static const QRegularExpression emphasis(
            R"((?<![*\w])\*(?=[^\s*]).*?(?<=[^\s*])\*(?![*\w])|(?<![_\w])_(?=[^\s_]).*?(?<=[^\s_])_(?![_\w]))");
        for (const auto &m : emphasis.globalMatch(text))
            mark(m.capturedStart(), m.capturedLength(), [](quint8 s) { return quint8(s | Italic); });
    }
    if (text.contains('[') || text.contains('<')) {
        static const QRegularExpression links(R"(!?\[([^\]]*)\]\([^)]*\)|<[a-z][a-z0-9+.-]*:[^>\s]+>)",
                                              QRegularExpression::CaseInsensitiveOption);
        for (const auto &m : links.globalMatch(text)) {
            mark(m.capturedStart(), m.capturedLength(), set(m.hasCaptured(1) ? Muted : Link));
            if (m.hasCaptured(1))
                mark(m.capturedStart(1), m.capturedLength(1), set(Link));
        }
    }
    // Last, so nothing inside a code span keeps another format.
    if (text.contains('`')) {
        static const QRegularExpression code(R"((?<!`)(`+)(?!`).+?(?<!`)\1(?!`))");
        for (const auto &m : code.globalMatch(text))
            mark(m.capturedStart(), m.capturedLength(), set(Code));
    }
    for (int i = 0; i < n;) {
        int j = i + 1;
        while (j < n && styles[j] == styles[i])
            ++j;
        if (styles[i] != Plain)
            setFormat(i, j - i, m_styles[styles[i]]);
        i = j;
    }
}

bool SourceEdit::key(QTextCursor &cursor, int key, int modifiers, bool markdown) {
    const auto mods = Qt::KeyboardModifiers(modifiers) & ~Qt::KeypadModifier;
    if (markdown && mods == Qt::ControlModifier) {
        switch (key) {
        case Qt::Key_B: return wrap(cursor, QStringLiteral("**"));
        case Qt::Key_I: return wrap(cursor, QStringLiteral("*"));
        case Qt::Key_QuoteLeft: return wrap(cursor, QStringLiteral("`"));
        case Qt::Key_K: return link(cursor);
        }
        return false;
    }
    if ((key == Qt::Key_Return || key == Qt::Key_Enter) && mods == Qt::NoModifier)
        return newline(cursor, markdown);
    if (key == Qt::Key_Tab && mods == Qt::NoModifier)
        return indent(cursor, true, markdown);
    if ((key == Qt::Key_Backtab || key == Qt::Key_Tab) && (mods == Qt::ShiftModifier || mods == Qt::NoModifier))
        return indent(cursor, false, markdown);
    return false;
}
