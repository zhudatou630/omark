#include "sourcemap.h"
#include "markdownassets.h"

#include <QRegularExpression>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFrame>
#include <algorithm>

namespace {
bool spacing(QChar c) {
    return c == ' ' || c == '\t' || c == QChar::LineSeparator || c == QChar::ParagraphSeparator;
}
} // namespace

void SourceMap::build(const QString &source, const QTextDocument *rendered) {
    // Both may start after a table row's closing pipe or inside a blockquote; line markers only count at a line start.
    // Group 1 keeps any leading '>' so a literal "> ~~~" inside a fence matches block.text(); group 2 strips it.
    static const QRegularExpression fence(R"((?:[ \t|>]*\n)*((?:[ \t]*>[ \t]?)*([ \t]*(?:`{3,}|~{3,})[^\n]*))\n)");
    static const QRegularExpression prefix(
        R"([ \t|]*(?:\n*(?<![^\n])[ \t]*(?:>[ \t]?)*[ \t]*(?:[-+*][ \t]+(?:\[[ xX]\][ \t]+)?|\d{1,9}[.)][ \t]+|#{1,6}[ \t]+)?)?)");
    // QString is valid UTF-16, so skip the whole-subject check on every per-block match.
    constexpr auto anchored = QRegularExpression::MatchOptions(QRegularExpression::AnchorAtOffsetMatchOption)
                              | QRegularExpression::DontCheckSubjectStringMatchOption;
    const int n = int(source.size());
    int s = frontmatterLength(source);
    m_runs = {{0, s, 0}};

    auto add = [this](int r, int from, int length) {
        auto &last = m_runs.last();
        if (length && last.length && last.rendered + last.length == r && last.source + last.length == from)
            last.length += length;
        else
            m_runs.append({r, from, length});
    };
    // Index after the bracket closing source[open], or -1 past a blank line or 2 KiB.
    auto closing = [&](int open) {
        const QChar left = source[open], right = left == '(' ? ')' : ']';
        for (int t = open, depth = 0; t < n && t < open + 2048; ++t) {
            if (source[t] == '\\') ++t;
            else if (source[t] == '\n' && t + 1 < n && source[t + 1] == '\n') break;
            else if (source[t] == left) ++depth;
            else if (source[t] == right && !--depth) return t + 1;
        }
        return -1;
    };
    // A link destination or reference follows the label in the source but not in the document.
    auto skipLink = [&] {
        int t = s;
        while (t < n && QStringView(u"*_~`").contains(source[t])) ++t;
        int open = -1;
        if (t + 1 < n && source[t] == ']' && (source[t + 1] == '(' || source[t + 1] == '[') && t && source[t - 1] != '[')
            open = t + 1;
        else if (t < n && t && source[t] == '(' && source[t - 1] == ']')
            open = t;
        if (open >= 0 && (t = closing(open)) >= 0) s = t;
    };
    auto match = [&](int r, QChar ch, bool first) {
        if (s < n && source[s] == ch) return add(r, s++, 1);
        skipLink();
        if (spacing(ch)) {
            // A space, soft break or block end pairs with the next blank after markup only.
            for (int t = s; t < n && t < s + 64 && !source[t].isLetterOrNumber(); ++t)
                if (source[t] == ' ' || source[t] == '\t' || source[t] == '\n') {
                    s = t + 1;
                    return add(r, t, 1);
                }
            return;
        }
        // Inside a block stay within the paragraph, so a missing character cannot jump ahead.
        for (int t = s, end = qMin(n, s + (first ? 4096 : 512)); t < end; ++t) {
            if (source[t] == ch) {
                s = t + 1;
                return add(r, t, 1);
            }
            if (!first && source[t] == '\n' && t + 1 < n && source[t + 1] == '\n')
                return;
        }
    };
    // Formulas and drawings know their source text; a picture is the next ![...](...).
    auto object = [&](int r, const QTextCharFormat &format) {
        QString key = format.stringProperty(QTextFormat::UserProperty);
        key.replace(QChar::ParagraphSeparator, '\n');
        if (key.isEmpty()) {
            key = format.stringProperty(QTextFormat::ImageAltText).replace(QChar::LineSeparator, '\n');
            if (!key.startsWith('$'))
                key = QStringLiteral("![");
        }
        const int from = s < n ? int(QStringView(source).sliced(s).first(qMin(n - s, 4096 + int(key.size()))).indexOf(key)) : -1;
        if (from < 0)
            return;
        int end = s + from + int(key.size());
        if (key == "![") {
            const int label = int(QStringView(source).sliced(end, qMin(n - end, 2050)).indexOf(u"]("));
            end = label < 0 || label > 2048 ? -1 : closing(end + label + 1);
            if (end < 0)
                return;
        }
        add(r, s + from, 0);
        s = end;
        add(r + 1, s, 0);
    };

    for (auto block = rendered->begin(); block.isValid(); block = block.next()) {
        // Code keeps its block format, also where Backend replaced a drawing's text with the image.
        const auto format = block.blockFormat();
        if (format.hasProperty(QTextFormat::BlockCodeLanguage) || format.hasProperty(QTextFormat::BlockCodeFence)) {
            // Skip fence lines before each code line, unless the line is the code itself.
            for (QRegularExpressionMatch m; (m = fence.match(source, s, QRegularExpression::NormalMatch, anchored)).hasMatch()
                                            && m.capturedView(1) != block.text() && m.capturedView(2) != block.text();)
                s = int(m.capturedEnd());
        } else if (s < n) {
            s = int(prefix.match(source, s, QRegularExpression::NormalMatch, anchored).capturedEnd());
        }
        bool first = true;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto part = it.fragment();
            const auto text = part.text();
            for (int i = 0; i < text.size(); ++i) {
                if (text[i] == QChar::ObjectReplacementCharacter)
                    object(part.position() + i, part.charFormat());
                else
                    match(part.position() + i, text[i], first);
                first = first && spacing(text[i]);
            }
        }
        // Table cells and frames end in markers, not paragraph separators; those have no source.
        const int end = block.position() + block.length() - 1;
        if (block.next().isValid() && rendered->characterAt(end) == QChar::ParagraphSeparator)
            match(end, QChar::ParagraphSeparator, false);
    }
}

int SourceMap::toSource(int pos) const {
    auto it = std::upper_bound(m_runs.cbegin(), m_runs.cend(), pos, [](int p, const Run &r) { return p < r.rendered; });
    if (it == m_runs.cbegin())
        return 0;
    --it;
    return it->source + qMin(pos - it->rendered, it->length);
}

int SourceMap::toRendered(int pos) const {
    auto it = std::upper_bound(m_runs.cbegin(), m_runs.cend(), pos, [](int p, const Run &r) { return p < r.source; });
    if (it == m_runs.cbegin())
        return 0;
    --it;
    return it->rendered + qMin(pos - it->source, it->length);
}
