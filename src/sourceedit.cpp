#include "sourceedit.h"
#include "codehighlight.h"

#include <QColor>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QVector>
#include <algorithm>

namespace {

// A block state above 0 means the block ends inside a fence:
// low 16 bits = fenceLen * 2 + (isTilde ? 1 : 0); high bits = CodeLanguage << 16 (when live).
// Highlighting may depend only on the previous state and the block's own text,
// or incremental edits drift from a full rehighlight.
constexpr int fenceMask = 0xFFFF;
enum BlockState {
    StateStart = -1,        // Qt's value before the first block
    StateNormal = 0,        // Paragraph, or the line closing a fence or frontmatter
    StateFrontmatter = -2,
    StateIndentedCode = -3,
    StateBlockBreak = -4,   // Blank line, heading or rule: indented code may follow
    StateList = -5,         // List item or its indented continuation
    StateListBlank = -6,    // Blank line in a list: indented lines still belong to it
};
const QRegularExpression fence(R"(^ {0,3}(`{3,}|~{3,}))");
const QRegularExpression fmOpen(R"(^---[ \t]*$)");
const QRegularExpression fmClose(R"(^(?:---|\.\.\.)[ \t]*$)");
const QRegularExpression quoteStart(R"(^ {0,3}>)");
// Indent and quote markers, then an optional list marker and task box.
const QRegularExpression prefix(
    R"(^([ \t]*(?:>[ \t]?)*)[ \t]*(?:([-*+]|(\d{1,9})([.)]))([ \t]+|$)(?:(\[[ xX]\])(?:[ \t]+|$))?)?)");
const QString unit = QStringLiteral("    ");

// Packed per-character style cell: low 3 bits = Role, high bits = style flags.
enum Role : quint8 {
    RolePlain = 0,
    RoleMarker = 1,
    RoleMuted = 2,
    RoleLink = 3,
    RoleCode = 4,
    RoleCodeDelim = 5,
    RoleMath = 6,
    RoleHidden = 7,
};
constexpr quint8 roleMask = 0x07;
constexpr quint8 flagBold = 0x08;
constexpr quint8 flagItalic = 0x10;
constexpr quint8 flagStrike = 0x20;

// Protection classes for the inline scanner.
enum Protect : quint8 {
    ProtectNone = 0,
    ProtectAtom = 1,      // Block prefix, inline code, inline math, autolink, image
    ProtectEscape = 2,    // Backslash escape (\p)
    ProtectShell = 3,     // Link brackets/url or consumed emphasis delimiters
};

inline Role cellRole(quint8 cell) { return static_cast<Role>(cell & roleMask); }
inline void setRole(quint8 &cell, Role role) {
    cell = (role == RoleHidden) ? quint8(RoleHidden) : quint8((cell & ~roleMask) | quint8(role));
}

bool isAsciiPunct(QChar c) {
    const ushort u = c.unicode();
    return (u >= 0x21 && u <= 0x2F) || (u >= 0x3A && u <= 0x40)
        || (u >= 0x5B && u <= 0x60) || (u >= 0x7B && u <= 0x7E);
}

bool isAsciiAlnum(QChar c) {
    const ushort u = c.unicode();
    return (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z');
}

bool isWordChar(QChar c) {
    return c == '_' || c.isLetterOrNumber();
}

// Punctuation/symbols for CommonMark flanking checks, excluding CJK quotation marks
// that Omark's preview explicitly treats as valid emphasis neighbors (backend.cpp).
bool isFlankingPunct(QChar c) {
    if (!c.isPunct() && !c.isSymbol())
        return false;
    return !QStringView(u"“‘《「『【（”’》」』】）").contains(c);
}

void applyMonospace(QTextCharFormat &fmt) {
    fmt.setFontFamilies({QStringLiteral("monospace")});
    fmt.setFontFixedPitch(true);
}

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
    // Outside Markdown and inside fenced or indented code, only carry over indentation.
    if (!markdown || block.previous().userState() > 0 || block.userState() == StateIndentedCode) {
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

QString fenceLanguage(QStringView info) {
    info = info.trimmed();
    qsizetype end = 0;
    while (end < info.size() && !info[end].isSpace())
        ++end;
    return info.left(end).toString();
}

// Conservative CommonMark inline link destination + optional title parser.
// Expects text[parenOpen] == '(' and returns the index of the closing ')', or -1 if invalid.
int parseLinkDestination(const QString &text, const quint8 *protect, int parenOpen, int n) {
    int k = parenOpen + 1;
    while (k < n && (text[k] == ' ' || text[k] == '\t'))
        ++k;

    bool hasDest = false;
    if (k < n && protect[k] == ProtectNone && text[k] == '<') {
        // Pointy-bracket destination: <...> may contain ')', but not unescaped '<' or line breaks.
        ++k;
        bool closed = false;
        while (k < n) {
            if (protect[k] == ProtectAtom)
                return -1;
            if (protect[k] == ProtectEscape) {
                ++k;
                continue;
            }
            const QChar c = text[k];
            if (c == '<' || c == '\n' || c == '\r')
                return -1;
            if (c == '>') {
                ++k;
                closed = true;
                break;
            }
            ++k;
        }
        if (!closed)
            return -1;
        hasDest = true;
    } else if (k < n && !(protect[k] == ProtectNone && text[k] == ')')) {
        // Bare destination: no whitespace or ASCII control chars, balanced parentheses allowed.
        const int destStart = k;
        int parenDepth = 0;
        while (k < n) {
            if (protect[k] == ProtectAtom)
                return -1;
            if (protect[k] == ProtectEscape) {
                ++k;
                continue;
            }
            const QChar c = text[k];
            if (c.isSpace() || c.unicode() < 0x20 || c.unicode() == 0x7F)
                break;
            if (c == '(') {
                ++parenDepth;
                ++k;
            } else if (c == ')') {
                if (parenDepth == 0)
                    break;
                --parenDepth;
                ++k;
            } else {
                ++k;
            }
        }
        if (parenDepth != 0 || k == destStart)
            return -1;
        hasDest = true;
    }

    const int wsStart = k;
    while (k < n && (text[k] == ' ' || text[k] == '\t'))
        ++k;
    const bool hadSpace = k > wsStart;

    // Optional quoted or parenthesized title.
    if (k < n && !(protect[k] == ProtectNone && text[k] == ')')) {
        if (hasDest && !hadSpace)
            return -1;
        if (protect[k] != ProtectNone)
            return -1;
        const QChar openQ = text[k];
        if (openQ != '"' && openQ != '\'' && openQ != '(')
            return -1;
        const QChar closeQ = (openQ == '(') ? QChar(')') : openQ;
        ++k;
        bool closed = false;
        while (k < n) {
            if (protect[k] == ProtectAtom)
                return -1;
            if (protect[k] == ProtectEscape) {
                ++k;
                continue;
            }
            if (openQ == '(' && text[k] == '(')
                return -1;
            if (text[k] == closeQ) {
                ++k;
                closed = true;
                break;
            }
            ++k;
        }
        if (!closed)
            return -1;
        while (k < n && (text[k] == ' ' || text[k] == '\t'))
            ++k;
    }

    return (k < n && protect[k] == ProtectNone && text[k] == ')') ? k : -1;
}

} // namespace

SourceEdit::SourceEdit(QTextDocument *doc, const QVariantMap &colors, const QString &language,
                       bool live, const QColor &surface, const QColor &link)
    : QSyntaxHighlighter(doc), m_language(language), m_code(codeLanguage(language)), m_live(live) {
    m_hiddenFormat.setForeground(Qt::transparent);
    m_hiddenFormat.setFontPointSize(0.1);
    if (doc)
        connect(doc, &QTextDocument::contentsChange, this, &SourceEdit::syncFrontmatter);
    setColors(colors, surface, link);
}

SourceEdit::~SourceEdit() {
    // The base destructor edits formats, which would call syncFrontmatter() on a destroyed object.
    if (document())
        disconnect(document(), nullptr, this, nullptr);
}

int SourceEdit::computeFrontmatterEnd() const {
    if (m_language != u"markdown" || !document())
        return -1;
    const QTextBlock first = document()->firstBlock();
    if (!first.isValid() || !fmOpen.match(first.text()).hasMatch())
        return -1;
    for (QTextBlock b = first.next(); b.isValid(); b = b.next()) {
        if (fmClose.match(b.text()).hasMatch())
            return b.blockNumber();
    }
    return -1;
}

void SourceEdit::syncFrontmatter(int position, int charsRemoved, int charsAdded) {
    if (m_updatingFrontmatter || m_language != u"markdown" || !document())
        return;
    // Pure format/rehighlight notifications carry (0, 0): skip in O(1).
    if (charsRemoved == 0 && charsAdded == 0)
        return;
    const QTextBlock first = document()->firstBlock();
    if (!first.isValid())
        return;
    const int oldEnd = m_frontmatterEnd;
    int newEnd = -1;
    if (fmOpen.match(first.text()).hasMatch()) {
        QTextBlock b = document()->findBlock(position);
        if (oldEnd >= 0 && b.blockNumber() > oldEnd)
            return;
        if (oldEnd < 0 && b.blockNumber() >= 1) {
            // Nothing closed it before, so only the edited blocks can close it now.
            const int last = document()->findBlock(
                qMin(position + charsAdded, document()->characterCount() - 1)).blockNumber();
            for (; b.isValid() && b.blockNumber() <= last; b = b.next()) {
                if (fmClose.match(b.text()).hasMatch()) {
                    newEnd = b.blockNumber();
                    break;
                }
            }
        } else {
            newEnd = computeFrontmatterEnd();
        }
    }
    if (newEnd == oldEnd)
        return;

    QScopedValueRollback<bool> guard(m_updatingFrontmatter, true);
    m_frontmatterEnd = newEnd;
    rehighlightBlock(first);
    // If an old closing block is now outside frontmatter, ensure it refreshes too.
    if (oldEnd > 0 && (newEnd < 0 || oldEnd > newEnd)) {
        if (const QTextBlock b = document()->findBlockByNumber(oldEnd); b.isValid())
            rehighlightBlock(b);
    }
}

void SourceEdit::setLanguage(const QString &language) {
    if (language == m_language)
        return;
    m_language = language;
    m_code = codeLanguage(language);
    refresh();
}

void SourceEdit::setLive(bool live) {
    if (live == m_live)
        return;
    m_live = live;
    refresh();
}

bool SourceEdit::setActiveBlock(int blockNumber) {
    if (blockNumber == m_activeBlock)
        return false;
    const int oldBlock = m_activeBlock;
    m_activeBlock = blockNumber;
    if (!m_live || m_language != u"markdown" || !document())
        return false;
    bool changed = false;
    if (oldBlock >= 0) {
        if (const QTextBlock b = document()->findBlockByNumber(oldBlock); b.isValid()) {
            rehighlightBlock(b);
            changed = true;
        }
    }
    if (m_activeBlock >= 0) {
        if (const QTextBlock b = document()->findBlockByNumber(m_activeBlock); b.isValid()) {
            rehighlightBlock(b);
            changed = true;
        }
    }
    return changed;
}

void SourceEdit::setColors(const QVariantMap &colors, const QColor &surface, const QColor &link) {
    m_palette = CodePalette(colors);
    m_monoPalette = m_palette;
    for (auto *fmt : {&m_monoPalette.muted, &m_monoPalette.magenta, &m_monoPalette.cyan,
                      &m_monoPalette.green, &m_monoPalette.orange})
        applyMonospace(*fmt);

    const auto color = [&](const char *key) { return colors.value(key).value<QColor>(); };
    const auto bg = color("background");
    const auto ink = color("foreground");
    const auto green = color("green");

    if (surface.isValid()) {
        m_surface = surface;
    } else if (bg.isValid() && ink.isValid()) {
        constexpr qreal a = 0.075;
        m_surface = QColor::fromRgbF(bg.redF() * (1.0 - a) + ink.redF() * a,
                                     bg.greenF() * (1.0 - a) + ink.greenF() * a,
                                     bg.blueF() * (1.0 - a) + ink.blueF() * a);
    } else if (ink.isValid()) {
        m_surface = ink;
        m_surface.setAlphaF(0.075);
    } else {
        m_surface = QColor(128, 128, 128, 20);
    }

    m_link = link.isValid() ? link : color("blue");
    QColor linkUnderline = m_link;
    linkUnderline.setAlphaF(0.45);
    // Large fenced blocks should not compete with headings and links.
    const QColor codeColor = QColor::fromRgbF((green.redF() + ink.redF()) / 2,
                                              (green.greenF() + ink.greenF()) / 2,
                                              (green.blueF() + ink.blueF()) / 2);
    QColor quoteInk = ink;
    quoteInk.setAlphaF(0.84);

    m_markerFormat = QTextCharFormat();
    m_markerFormat.setForeground(color("accent"));

    m_mutedFormat = m_palette.muted;

    m_codeFormat = QTextCharFormat();
    m_codeFormat.setForeground(codeColor);

    m_linkFormat = QTextCharFormat();
    m_linkFormat.setForeground(m_link);

    m_liveLinkFormat = m_linkFormat;
    m_liveLinkFormat.setFontUnderline(true);
    m_liveLinkFormat.setUnderlineColor(linkUnderline);

    m_monoBase = QTextCharFormat();
    applyMonospace(m_monoBase);

    m_monoMuted = m_mutedFormat;
    applyMonospace(m_monoMuted);

    m_liveCodeFormat = m_monoBase;
    m_liveCodeFormat.setBackground(m_surface);

    m_codeDelimFormat = m_monoMuted;

    m_mathFormat = m_monoBase;
    m_mathFormat.setForeground(codeColor);

    m_quoteFormat = QTextCharFormat();
    m_quoteFormat.setForeground(quoteInk);

    m_strikeMutedFormat = m_mutedFormat;
    m_strikeMutedFormat.setFontStrikeOut(true);

    m_tableBase = m_monoBase;
    m_tableBase.setProperty(QTextFormat::FontSizeAdjustment, -1);

    refresh();
}

void SourceEdit::refresh() {
    if (!document())
        return;
    m_frontmatterEnd = computeFrontmatterEnd();
    // Batch format changes, then finish layout on the GUI thread before Qt Quick paints.
    // Wrapping in an edit block makes QTextDocument::finishEdit() emit documentSizeChanged
    // once layout is re-enabled so TextArea.contentHeight updates without touching undo/modified.
    const bool wasEnabled = document()->isLayoutEnabled();
    if (!wasEnabled) {
        rehighlight();
        return;
    }
    const bool wasModified = document()->isModified();
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    document()->setLayoutEnabled(false);
    rehighlight();
    document()->setLayoutEnabled(true);
    cursor.endEditBlock();
    if (document()->isModified() != wasModified)
        document()->setModified(wasModified);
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

    if (state == StateFrontmatter) {
        const bool closes = fmClose.match(text).hasMatch();
        setFormat(0, text.size(), m_live ? m_monoMuted : m_mutedFormat);
        setCurrentBlockState(closes ? StateNormal : StateFrontmatter);
        return;
    }
    if (currentBlock().blockNumber() == 0) {
        m_frontmatterEnd = computeFrontmatterEnd();
        if (m_frontmatterEnd > 0) {
            setFormat(0, text.size(), m_live ? m_monoMuted : m_mutedFormat);
            setCurrentBlockState(StateFrontmatter);
            return;
        }
    }

    // Fenced code blocks: state > 0.
    const auto f = fence.match(text);
    if (state > 0) {
        const int fenceBits = state & fenceMask;
        const auto lang = static_cast<CodeLanguage>(state >> 16);
        const bool closes = f.hasMatch() && f.captured(1)[0] == ((fenceBits & 1) ? '~' : '`')
                         && f.capturedLength(1) >= fenceBits / 2
                         && QStringView(text).mid(f.capturedEnd()).trimmed().isEmpty();
        if (closes) {
            setFormat(0, text.size(), m_live ? m_monoMuted : m_mutedFormat);
            setCurrentBlockState(StateNormal);
        } else {
            if (m_live) {
                setFormat(0, text.size(), m_monoBase);
                if (lang != CodeLanguage::None && document()->characterCount() <= 100000) {
                    codeTokens(text, lang, m_monoPalette,
                               [this](int start, int length, const QTextCharFormat &format) {
                                   setFormat(start, length, format);
                               });
                }
            } else {
                setFormat(0, text.size(), m_codeFormat);
            }
            setCurrentBlockState(state);
        }
        return;
    }
    // A backtick fence's info string can't hold a backtick.
    if (f.hasMatch() && !(f.captured(1)[0] == '`' && text.indexOf('`', f.capturedEnd()) >= 0)) {
        setFormat(0, text.size(), m_live ? m_monoMuted : m_mutedFormat);
        const int fenceLen = qMin(int(f.capturedLength(1)), 32767);
        const int fenceBits = fenceLen * 2 + (f.captured(1)[0] == '~' ? 1 : 0);
        const auto lang = m_live ? codeLanguage(fenceLanguage(QStringView(text).mid(f.capturedEnd())))
                                 : CodeLanguage::None;
        setCurrentBlockState((static_cast<int>(lang) << 16) | fenceBits);
        return;
    }

    const bool inList = state == StateList || state == StateListBlank;
    if (QStringView(text).trimmed().isEmpty()) {
        setCurrentBlockState(inList ? StateListBlank : StateBlockBreak);
        return;
    }
    if ((state == StateStart || state == StateIndentedCode || state == StateBlockBreak)
        && (text.startsWith(u"    ") || text.startsWith(u'\t'))) {
        setFormat(0, text.size(), m_live ? m_monoBase : m_codeFormat);
        setCurrentBlockState(StateIndentedCode);
        return;
    }

    static const QRegularExpression rule(R"(^ {0,3}([-*_])(?:[ \t]*\1){2,}[ \t]*$)");
    static const QRegularExpression heading(R"(^ {0,3}(#{1,6})(?:[ \t]+|$))");
    const bool isRule = rule.match(text).hasMatch();
    const auto headingMatch = heading.match(text);
    const auto prefixMatch = prefix.match(text);
    // shortcut: code indented inside a list item is styled as list text, track item indent if that matters.
    if (inList && text[0].isSpace())
        setCurrentBlockState(StateList);
    else if (isRule || headingMatch.hasMatch())
        setCurrentBlockState(StateBlockBreak);
    else if (prefixMatch.hasCaptured(2) && !prefixMatch.captured(1).contains('>'))
        setCurrentBlockState(StateList);
    else
        setCurrentBlockState(StateNormal);

    // Qt's text layout can be quadratic in the number of formats on one line.
    const int n = int(text.size());
    if (n > 4096)
        return;

    if (isRule) {
        setFormat(0, n, m_mutedFormat);
        return;
    }

    const bool active = !m_live || (currentBlock().blockNumber() == m_activeBlock);
    const bool fold = m_live && !active;

    quint8 styles[4096];
    quint8 protect[4096];
    qint8 linkDepth[4096];
    std::fill_n(styles, n, quint8(RolePlain));
    std::fill_n(protect, n, quint8(ProtectNone));
    std::fill_n(linkDepth, n, qint8(0));

    int headingAdj = 0;
    bool quoted = false;
    bool tableRow = false;

    // Block-level prefix: heading, quote / list / task, or table row.
    static const QRegularExpression tableRe(R"(^ {0,3}\|.*\|[ \t]*$)");
    if (const auto &m = headingMatch; m.hasMatch()) {
        const int level = int(m.capturedLength(1));
        if (m_live)
            headingAdj = level == 1 ? 3 : level == 2 ? 2 : level == 3 ? 1 : 0;
        const int prefixEnd = int(m.capturedEnd(0));
        const bool hasContent = !QStringView(text).mid(prefixEnd).trimmed().isEmpty();
        for (int i = 0; i < n; ++i)
            styles[i] |= flagBold;
        if (fold && hasContent) {
            for (int i = 0; i < prefixEnd; ++i)
                setRole(styles[i], RoleHidden);
        } else {
            for (int i = int(m.capturedStart(1)); i < int(m.capturedEnd(1)); ++i)
                setRole(styles[i], RoleMarker);
        }
        for (int i = 0; i < prefixEnd; ++i)
            protect[i] = ProtectAtom;
    } else {
        if (const auto &m = prefixMatch; m.capturedLength(0) > 0) {
            const int quoteEnd = int(m.capturedEnd(1));
            const bool isQuoteLine = m.captured(1).contains('>') && quoteStart.match(text).hasMatch();
            if (isQuoteLine) {
                quoted = m_live;
                const bool hasQuoteBody = !QStringView(text).mid(quoteEnd).trimmed().isEmpty();
                if (fold && hasQuoteBody) {
                    for (int i = 0; i < quoteEnd; ++i)
                        setRole(styles[i], RoleHidden);
                } else {
                    for (int i = 0; i < quoteEnd; ++i)
                        if (text[i] == '>')
                            setRole(styles[i], RoleMarker);
                }
            }
            if (isQuoteLine || !m.captured(1).contains('>')) {
                for (int group : {2, 6}) {
                    if (m.hasCaptured(group)) {
                        for (int i = int(m.capturedStart(group)); i < int(m.capturedEnd(group)); ++i)
                            setRole(styles[i], RoleMarker);
                    }
                }
                for (int i = 0; i < int(m.capturedEnd(0)); ++i)
                    protect[i] = ProtectAtom;
            }
        }
        if (m_live && tableRe.match(text).hasMatch())
            tableRow = true;
    }

    // Pass 1: Backslash escapes (\p).
    if (text.contains('\\')) {
        for (int i = 0; i + 1 < n;) {
            if (protect[i] == ProtectNone && text[i] == '\\' && isAsciiPunct(text[i + 1])) {
                protect[i] = ProtectEscape;
                protect[i + 1] = ProtectEscape;
                i += 2;
            } else {
                ++i;
            }
        }
    }

    // Pass 2: Inline code spans (`+ ... \1).
    if (text.contains('`')) {
        for (int i = 0; i < n;) {
            if (protect[i] != ProtectNone || text[i] != '`') {
                ++i;
                continue;
            }
            int len = 1;
            while (i + len < n && text[i + len] == '`')
                ++len;
            int closeAt = -1;
            for (int j = i + len; j < n;) {
                if (text[j] == '`') {
                    int r = 1;
                    while (j + r < n && text[j + r] == '`')
                        ++r;
                    if (r == len) {
                        closeAt = j;
                        break;
                    }
                    j += r;
                } else {
                    ++j;
                }
            }
            if (closeAt >= 0) {
                const int end = closeAt + len;
                for (int k = i; k < end; ++k)
                    protect[k] = ProtectAtom;
                if (!m_live) {
                    for (int k = i; k < end; ++k)
                        setRole(styles[k], RoleCode);
                } else if (fold) {
                    for (int k = i; k < i + len; ++k)
                        setRole(styles[k], RoleHidden);
                    for (int k = i + len; k < closeAt; ++k)
                        setRole(styles[k], RoleCode);
                    for (int k = closeAt; k < end; ++k)
                        setRole(styles[k], RoleHidden);
                } else {
                    for (int k = i; k < i + len; ++k)
                        setRole(styles[k], RoleCodeDelim);
                    for (int k = i + len; k < closeAt; ++k)
                        setRole(styles[k], RoleCode);
                    for (int k = closeAt; k < end; ++k)
                        setRole(styles[k], RoleCodeDelim);
                }
                i = end;
            } else {
                i += len;
            }
        }
    }

    // Pass 3: Inline math ($...$ / $$...$$), guarding against currency like "$5 ... $10".
    if (text.contains('$')) {
        for (int i = 0; i < n;) {
            if (protect[i] != ProtectNone || text[i] != '$') {
                ++i;
                continue;
            }
            const bool dbl = (i + 1 < n && protect[i + 1] == ProtectNone && text[i + 1] == '$');
            const int dlen = dbl ? 2 : 1;
            if (dbl && i + 2 < n && text[i + 2] == '$') {
                while (i < n && text[i] == '$')
                    ++i;
                continue;
            }
            const bool openPrevOk = (i == 0) || (!isAsciiAlnum(text[i - 1]) && text[i - 1] != '\\');
            const bool openNextOk = (i + dlen < n) && (dbl || !text[i + dlen].isSpace());
            if (!openPrevOk || !openNextOk) {
                i += dlen;
                continue;
            }
            int closeAt = -1;
            for (int j = i + dlen; j + dlen <= n; ++j) {
                if (protect[j] == ProtectAtom)
                    break;
                if (protect[j] != ProtectNone)
                    continue;
                if (text[j] == '$') {
                    if (dbl) {
                        if (j + 1 < n && protect[j + 1] == ProtectNone && text[j + 1] == '$'
                            && (j + 2 >= n || text[j + 2] != '$')) {
                            const bool closePrevOk = text[j - 1] != '\\';
                            const bool closeNextOk = (j + 2 >= n) || !isAsciiAlnum(text[j + 2]);
                            if (j > i + 2 && closePrevOk && closeNextOk
                                && !QStringView(text).mid(i + 2, j - (i + 2)).trimmed().isEmpty()) {
                                closeAt = j;
                                break;
                            }
                        }
                    } else {
                        const bool closePrevOk = !text[j - 1].isSpace() && text[j - 1] != '\\';
                        const bool closeNextOk = (j + 1 >= n) || !isAsciiAlnum(text[j + 1]);
                        if (j > i + 1 && closePrevOk && closeNextOk)
                            closeAt = j;
                        break; // Single $ cannot contain a bare $.
                    }
                }
            }
            if (closeAt >= 0) {
                const int end = closeAt + dlen;
                for (int k = i; k < end; ++k) {
                    protect[k] = ProtectAtom;
                    if (m_live)
                        setRole(styles[k], RoleMath);
                }
                i = end;
            } else {
                i += dlen;
            }
        }
    }

    // Pass 4: Links [label](destination [title]), images ![alt](...), and autolinks <scheme:...>.
    if (text.contains('[') || text.contains('<')) {
        // Index of the ']' balancing the '[' at open, or -1.
        const auto closeBracket = [&](int open) {
            int depth = 1;
            for (int k = open + 1; k < n; ++k) {
                if (protect[k] != ProtectNone)
                    continue;
                if (text[k] == '[')
                    ++depth;
                else if (text[k] == ']' && --depth == 0)
                    return k;
            }
            return -1;
        };
        // Index of the ')' ending the link whose label ends at bracketClose, or -1.
        const auto closeLink = [&](int bracketClose) {
            if (bracketClose < 0 || bracketClose + 1 >= n || protect[bracketClose + 1] != ProtectNone
                || text[bracketClose + 1] != '(')
                return -1;
            return parseLinkDestination(text, protect, bracketClose + 1, n);
        };
        // Links can't contain links: the inner one wins and the outer brackets stay text.
        const auto containsLink = [&](int from, int to) {
            for (int k = from; k < to; ++k) {
                if (protect[k] != ProtectNone || text[k] != '['
                    || (protect[k - 1] == ProtectNone && text[k - 1] == '!'))
                    continue;
                if (closeLink(closeBracket(k)) >= 0)
                    return true;
            }
            return false;
        };
        for (int i = 0; i < n;) {
            if (protect[i] != ProtectNone) {
                ++i;
                continue;
            }
            // Autolink <scheme:...>
            if (text[i] == '<') {
                int k = i + 1;
                if (k < n && protect[k] == ProtectNone && ((text[k] >= 'a' && text[k] <= 'z') || (text[k] >= 'A' && text[k] <= 'Z'))) {
                    ++k;
                    while (k < n && protect[k] == ProtectNone
                           && (isAsciiAlnum(text[k]) || text[k] == '+' || text[k] == '.' || text[k] == '-'))
                        ++k;
                    if (k < n && protect[k] == ProtectNone && text[k] == ':') {
                        const int bodyStart = ++k;
                        while (k < n && protect[k] == ProtectNone && !text[k].isSpace()
                               && text[k] != '>' && text[k] != '<')
                            ++k;
                        if (k > bodyStart && k < n && protect[k] == ProtectNone && text[k] == '>') {
                            for (int p = i; p <= k; ++p) {
                                protect[p] = ProtectAtom;
                                setRole(styles[p], RoleLink);
                            }
                            i = k + 1;
                            continue;
                        }
                    }
                }
                ++i;
                continue;
            }

            const bool isImage = (text[i] == '!' && i + 1 < n && protect[i + 1] == ProtectNone && text[i + 1] == '[');
            const bool isLink = (!isImage && text[i] == '[');
            if (!isImage && !isLink) {
                ++i;
                continue;
            }
            const int bracketOpen = isImage ? i + 1 : i;
            const int bracketClose = closeBracket(bracketOpen);
            const int parenClose = closeLink(bracketClose);
            if (parenClose < 0 || (isLink && containsLink(bracketOpen + 1, bracketClose))) {
                ++i;
                continue;
            }
            const bool hasLabel = bracketClose > bracketOpen + 1;
            if (isImage) {
                for (int k = i; k <= bracketOpen; ++k) {
                    protect[k] = ProtectShell;
                    setRole(styles[k], RoleMuted);
                }
                for (int k = bracketOpen + 1; k < bracketClose; ++k) {
                    if (protect[k] != ProtectAtom)
                        setRole(styles[k], RoleLink);
                    protect[k] = ProtectAtom;
                }
                for (int k = bracketClose; k <= parenClose; ++k) {
                    protect[k] = ProtectShell;
                    setRole(styles[k], RoleMuted);
                }
            } else {
                const Role shellRole = (fold && hasLabel) ? RoleHidden : RoleMuted;
                protect[i] = ProtectShell;
                setRole(styles[i], shellRole);
                for (int k = bracketOpen + 1; k < bracketClose; ++k) {
                    linkDepth[k] = 1;
                    if (protect[k] != ProtectAtom)
                        setRole(styles[k], RoleLink);
                }
                for (int k = bracketClose; k <= parenClose; ++k) {
                    protect[k] = ProtectShell;
                    setRole(styles[k], shellRole);
                }
            }
            i = parenClose + 1;
        }
    }

    // Pass 5: Emphasis (***, ___, **, __, *, _) and strikethrough (~~) with CommonMark flanking rules.
    auto scanDelim = [&](QChar ch, int dlen, quint8 flag, bool wordBoundary) {
        if (!text.contains(ch))
            return;
        struct Opener {
            int pos;
            qint8 depth;
        };
        QVector<Opener> stack;
        for (int i = 0; i < n;) {
            if (protect[i] != ProtectNone || text[i] != ch) {
                ++i;
                continue;
            }
            // Measure contiguous unconsumed run of ch.
            int run = 1;
            while (i + run < n && protect[i + run] == ProtectNone && text[i + run] == ch)
                ++run;
            // Exact run match; for dlen == 2, allow pairing against 2 chars of an unmatched run of 3.
            const bool allowRun = (run == dlen) || (dlen == 2 && run == 3);
            if (!allowRun) {
                i += run;
                continue;
            }
            const int runStart = i;
            const int runEnd = i + run;
            const int openStart = i;
            const int closeStart = (run == 3 && dlen == 2) ? (i + 1) : i;
            const int closeEnd = closeStart + dlen;
            const qint8 depth = linkDepth[i];

            // Discard openers from deeper link scopes that we have exited.
            while (!stack.isEmpty() && stack.last().depth > depth)
                stack.pop_back();

            const bool beforeSpace = (runStart == 0) || text[runStart - 1].isSpace();
            const bool afterSpace = (runEnd >= n) || text[runEnd].isSpace();
            const bool beforePunct = (runStart > 0) && isFlankingPunct(text[runStart - 1]);
            const bool afterPunct = (runEnd < n) && isFlankingPunct(text[runEnd]);
            const bool leftFlanking = !afterSpace && (!afterPunct || beforeSpace || beforePunct);
            const bool rightFlanking = !beforeSpace && (!beforePunct || afterSpace || afterPunct);

            const bool canOpen = leftFlanking
                              && (!wordBoundary || runStart == 0 || !isWordChar(text[runStart - 1]));
            const bool canClose = rightFlanking
                               && (!wordBoundary || runEnd >= n || !isWordChar(text[runEnd]));

            bool matched = false;
            if (canClose && !stack.isEmpty() && stack.last().depth == depth) {
                const int oPos = stack.last().pos;
                if (closeStart > oPos + dlen) {
                    // Ensure no unbalanced link shell sits between opener and closer.
                    bool validSpan = true;
                    for (int k = oPos + dlen; k < closeStart; ++k) {
                        if (linkDepth[k] < depth) {
                            validSpan = false;
                            break;
                        }
                    }
                    if (validSpan) {
                        stack.pop_back();
                        if (!m_live) {
                            for (int k = oPos; k < closeEnd; ++k) {
                                if (protect[k] != ProtectAtom && protect[k] != ProtectShell)
                                    styles[k] |= flag;
                            }
                        } else {
                            const Role delimRole = fold ? RoleHidden : RoleMuted;
                            for (int k = oPos; k < oPos + dlen; ++k)
                                setRole(styles[k], delimRole);
                            for (int k = closeStart; k < closeEnd; ++k)
                                setRole(styles[k], delimRole);
                            for (int k = oPos + dlen; k < closeStart; ++k) {
                                if (cellRole(styles[k]) != RoleHidden && protect[k] != ProtectShell)
                                    styles[k] |= flag;
                            }
                        }
                        for (int k = oPos; k < oPos + dlen; ++k)
                            protect[k] = ProtectShell;
                        for (int k = closeStart; k < closeEnd; ++k)
                            protect[k] = ProtectShell;
                        matched = true;
                    }
                }
            }
            if (!matched && canOpen)
                stack.append({openStart, depth});
            i += run;
        }
    };

    if (text.contains('*')) {
        scanDelim('*', 3, flagBold | flagItalic, false);
        scanDelim('*', 2, flagBold, false);
        scanDelim('*', 1, flagItalic, false);
    }
    if (text.contains('_')) {
        scanDelim('_', 3, flagBold | flagItalic, true);
        scanDelim('_', 2, flagBold, true);
        scanDelim('_', 1, flagItalic, true);
    }
    if (text.contains('~'))
        scanDelim('~', 2, flagStrike, false);

    const bool hasLineBase = (headingAdj != 0) || quoted || tableRow;
    auto resolveFormat = [&](quint8 cell) -> QTextCharFormat {
        const Role role = cellRole(cell);
        if (role == RoleHidden)
            return m_hiddenFormat;
        QTextCharFormat fmt;
        switch (role) {
        case RolePlain:
            if ((cell & flagStrike) && m_live)
                fmt = m_strikeMutedFormat;
            else if (quoted)
                fmt = m_quoteFormat;
            break;
        case RoleMarker:
            fmt = m_markerFormat;
            break;
        case RoleMuted:
            fmt = m_mutedFormat;
            break;
        case RoleLink:
            fmt = m_live ? m_liveLinkFormat : m_linkFormat;
            break;
        case RoleCode:
            fmt = m_live ? m_liveCodeFormat : m_codeFormat;
            break;
        case RoleCodeDelim:
            fmt = m_codeDelimFormat;
            break;
        case RoleMath:
            fmt = m_mathFormat;
            break;
        case RoleHidden:
            return m_hiddenFormat;
        }
        if (tableRow)
            fmt.merge(m_tableBase);
        if (headingAdj != 0)
            fmt.setProperty(QTextFormat::FontSizeAdjustment, headingAdj);
        if (cell & flagBold)
            fmt.setFontWeight(QFont::Bold);
        if (cell & flagItalic)
            fmt.setFontItalic(true);
        if (cell & flagStrike)
            fmt.setFontStrikeOut(true);
        return fmt;
    };

    for (int i = 0; i < n;) {
        int j = i + 1;
        while (j < n && styles[j] == styles[i])
            ++j;
        if (styles[i] != 0 || hasLineBase)
            setFormat(i, j - i, resolveFormat(styles[i]));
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
