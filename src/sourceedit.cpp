#include "sourceedit.h"
#include "codehighlight.h"

#include <QColor>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

namespace {

// A block state above 0 means the block ends inside a fence: length * 2, +1 for ~.
const QRegularExpression fence(R"(^ {0,3}(`{3,}|~{3,}))");
// Indent and quote markers, then an optional list marker and task box.
const QRegularExpression prefix(
    R"(^([ \t]*(?:>[ \t]?)*)[ \t]*(?:([-*+]|(\d{1,9})([.)]))([ \t]+|$)(?:(\[[ xX]\])(?:[ \t]+|$))?)?)");
const QString unit = QStringLiteral("    ");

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
    : QSyntaxHighlighter(doc), m_language(language) {
    setColors(colors);
}

void SourceEdit::setLanguage(const QString &language) {
    if (language == m_language)
        return;
    m_language = language;
    refresh();
}

void SourceEdit::setColors(const QVariantMap &colors) {
    m_colors = colors;
    const auto color = [&](const char *key) { return colors.value(key).value<QColor>(); };
    // Like codehighlight.cpp: theme muted is often too dark to read.
    QColor muted = color("foreground");
    muted.setAlphaF(0.7);
    m_marker = {};
    m_marker.setForeground(color("accent"));
    m_muted = {};
    m_muted.setForeground(muted);
    m_code = {};
    // Large fenced blocks should not compete with headings and links.
    const auto green = color("green"), ink = color("foreground");
    m_code.setForeground(QColor::fromRgbF((green.redF() + ink.redF()) / 2,
                                         (green.greenF() + ink.greenF()) / 2,
                                         (green.blueF() + ink.blueF()) / 2));
    m_link = {};
    m_link.setForeground(color("blue"));
    refresh();
}

void SourceEdit::refresh() {
    // Batch format changes, then finish layout on the GUI thread before Qt Quick paints.
    document()->setLayoutEnabled(false);
    rehighlight();
    document()->setLayoutEnabled(true);
    document()->size();
}

void SourceEdit::highlightBlock(const QString &text) {
    if (m_language != u"markdown") {
        setCurrentBlockState(0);
        // Same limit as highlightCode(): large documents stay plain.
        if (document()->characterCount() <= 100000)
            codeTokens(text, m_language, m_colors, [this](int start, int length, const QColor &ink) {
                QTextCharFormat format;
                format.setForeground(ink);
                setFormat(start, length, format);
            });
        return;
    }
    const int state = previousBlockState();
    const auto f = fence.match(text);
    if (state > 0) {
        const bool closes = f.hasMatch() && f.captured(1)[0] == (state & 1 ? '~' : '`')
                         && f.capturedLength(1) >= state / 2 && QStringView(text).mid(f.capturedEnd()).trimmed().isEmpty();
        setFormat(0, text.size(), closes ? m_muted : m_code);
        setCurrentBlockState(closes ? 0 : state);
        return;
    }
    // A backtick fence's info string can't hold a backtick.
    if (f.hasMatch() && !(f.captured(1)[0] == '`' && text.indexOf('`', f.capturedEnd()) >= 0)) {
        setFormat(0, text.size(), m_muted);
        setCurrentBlockState(f.capturedLength(1) * 2 + (f.captured(1)[0] == '~'));
        return;
    }
    setCurrentBlockState(0);
    // Qt's text layout can be quadratic in the number of formats on one line.
    if (text.size() > 4096)
        return;

    static const QRegularExpression rule(R"(^ {0,3}([-*_])(?:[ \t]*\1){2,}[ \t]*$)");
    if (rule.match(text).hasMatch()) {
        setFormat(0, text.size(), m_muted);
        return;
    }
    const auto merge = [this](int start, int length, auto change) {
        for (int i = start; i < start + length; ++i) {
            QTextCharFormat format = this->format(i);
            change(format);
            setFormat(i, 1, format);
        }
    };
    const auto bold = [](QTextCharFormat &format) { format.setFontWeight(QFont::Bold); };
    static const QRegularExpression heading(R"(^ {0,3}(#{1,6})(?:[ \t]|$))");
    if (const auto m = heading.match(text); m.hasMatch()) {
        merge(0, text.size(), bold);
        merge(m.capturedStart(1), m.capturedLength(1), [this](QTextCharFormat &format) { format.merge(m_marker); });
    } else if (const auto m = prefix.match(text); m.capturedLength(0)) {
        for (int i = 0; i < m.capturedLength(1); ++i)
            if (text[i] == '>')
                setFormat(i, 1, m_marker);
        for (int group : {2, 6})
            if (m.hasCaptured(group))
                setFormat(m.capturedStart(group), m.capturedLength(group), m_marker);
    }

    static const QRegularExpression strong(R"((\*\*|__)(?=\S)(.+?)(?<=\S)\1)");
    for (const auto &m : strong.globalMatch(text))
        merge(m.capturedStart(), m.capturedLength(), bold);
    static const QRegularExpression emphasis(
        R"((?<![*\w])\*(?=[^\s*]).*?(?<=[^\s*])\*(?![*\w])|(?<![_\w])_(?=[^\s_]).*?(?<=[^\s_])_(?![_\w]))");
    for (const auto &m : emphasis.globalMatch(text))
        merge(m.capturedStart(), m.capturedLength(), [](QTextCharFormat &format) { format.setFontItalic(true); });
    static const QRegularExpression links(R"(!?\[([^\]]*)\]\([^)]*\)|<[a-z][a-z0-9+.-]*:[^>\s]+>)",
                                          QRegularExpression::CaseInsensitiveOption);
    for (const auto &m : links.globalMatch(text)) {
        setFormat(m.capturedStart(), m.capturedLength(), m.hasCaptured(1) ? m_muted : m_link);
        if (m.hasCaptured(1))
            setFormat(m.capturedStart(1), m.capturedLength(1), m_link);
    }
    // Last, so nothing inside a code span keeps another format.
    static const QRegularExpression code(R"((?<!`)(`+)(?!`).+?(?<!`)\1(?!`))");
    for (const auto &m : code.globalMatch(text))
        setFormat(m.capturedStart(), m.capturedLength(), m_code);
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
