#include "codehighlight.h"

#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

void codeTokens(const QString &text, const QString &language, const QVariantMap &colors,
                const std::function<void(int, int, const QColor &)> &paint) {
    // Qt's text layout can be quadratic in the number of formats on one line.
    if (text.size() > 4096)
        return;
    const auto ink = [&](const char *role) {
        if (role != QLatin1StringView("muted"))
            return colors.value(role).value<QColor>();
        auto muted = colors.value("foreground").value<QColor>();
        muted.setAlphaF(0.7);
        return muted;
    };
    const auto lang = language.toLower();
    if (lang == u"ini" || lang == u"conf" || lang == u"cfg") {
        // One line is a comment, a [section] or key = value; inline comments stay in the value.
        static const QRegularExpression ini(R"(^\s*(?:([#;].*)|(\[[^\]]*\])|([^=:\s][^=:]*?)\s*[=:]\s*(.*)))");
        const auto m = ini.match(text);
        static const char *roles[]{nullptr, "muted", "magenta", "cyan", "green"};
        for (int group = 1; group <= 4; ++group)
            if (m.capturedLength(group) > 0)
                paint(m.capturedStart(group), m.capturedLength(group), ink(roles[group]));
        return;
    }
    static const QStringList slashLanguages{"c", "h", "cpp", "c++", "cc", "cxx", "hpp", "cs", "csharp", "java", "go",
                                     "rust", "rs", "js", "javascript", "jsx", "mjs", "cjs", "ts", "typescript", "tsx",
                                     "json", "jsonc"};
    static const QStringList hashLanguages{"py", "python", "sh", "bash", "zsh", "shell", "yaml", "yml", "toml",
                                    "ruby", "rb"};
    const bool hash = hashLanguages.contains(lang);
    if (!hash && !slashLanguages.contains(lang))
        return;
    static const QString tokens = QStringLiteral(
        "|(?:\"(?:\\\\.|[^\"\\\\])*+\"|'(?:\\\\.|[^'\\\\])*+'|\x60[^\x60]*\x60)"
        "|\\b(?:0x[0-9a-fA-F]+|[0-9]+(?:\\.[0-9]+)?|true|false|null|True|False|None|nil|undefined)\\b"
        "|\\b(?:if|then|fi|else|elif|for|in|of|do|done|while|return|break|continue|try|catch|except|finally|throw|"
        "class|struct|enum|let|const|var|auto|static|void|bool|double|float|int|char|string|new|delete|include|"
        "public|private|import|from|as|export|def|function|fn|async|await|yield|switch|case|default|and|or|not|is|"
        "with|lambda|type|interface|extends|impl|use|pub|mut|echo|local|sudo)\\b"
        "|\\b[A-Za-z_][A-Za-z0-9_]*(?=\\s*\\()");
    static const QRegularExpression cStyle("//.*|/\\*.*?\\*/" + tokens);
    static const QRegularExpression hashStyle("#.*" + tokens);
    const auto &pattern = hash ? hashStyle : cStyle;
    for (const auto &match : pattern.globalMatch(text)) {
        const auto token = match.capturedView();
        const auto first = token.front();
        const char *role = "magenta";
        if (first == '/' || first == '#')
            role = "muted";
        else if (first == '"' || first == '\'' || first == '\x60')
            role = "green";
        else if (first.isDigit() || token == u"true" || token == u"false" || token == u"null"
                 || token == u"True" || token == u"False" || token == u"None")
            role = "orange";
        else if (text.mid(match.capturedEnd(), 1) == "(")
            role = "cyan";
        paint(match.capturedStart(), match.capturedLength(), ink(role));
    }
}

void highlightCode(QTextDocument *doc, int start, int end, const QString &language, const QVariantMap &colors) {
    // Qt's text layout can be quadratic in the number of formats on one line.
    if (end <= start || end - start > 100000)
        return;
    QTextCursor cursor(doc);
    for (auto block = doc->findBlock(start); block.isValid() && block.position() < end; block = block.next()) {
        codeTokens(block.text(), language, colors, [&](int from, int length, const QColor &ink) {
            QTextCharFormat style;
            style.setForeground(ink);
            cursor.setPosition(block.position() + from);
            cursor.setPosition(block.position() + from + length, QTextCursor::KeepAnchor);
            cursor.mergeCharFormat(style);
        });
    }
}
