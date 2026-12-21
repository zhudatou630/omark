#include "codehighlight.h"

#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

CodeLanguage codeLanguage(const QString &name) {
    const auto lang = name.toLower();
    if (lang == u"ini" || lang == u"conf" || lang == u"cfg")
        return CodeLanguage::Ini;
    static const QStringList slashLanguages{"c", "h", "cpp", "c++", "cc", "cxx", "hpp", "cs", "csharp", "java", "go",
                                     "rust", "rs", "js", "javascript", "jsx", "mjs", "cjs", "ts", "typescript", "tsx",
                                     "json", "jsonc"};
    static const QStringList hashLanguages{"py", "python", "sh", "bash", "zsh", "shell", "yaml", "yml", "toml",
                                    "ruby", "rb"};
    if (hashLanguages.contains(lang))
        return CodeLanguage::Hash;
    return slashLanguages.contains(lang) ? CodeLanguage::Slash : CodeLanguage::None;
}

CodePalette::CodePalette(const QVariantMap &colors) {
    const auto ink = [&](const char *role) {
        QTextCharFormat format;
        format.setForeground(colors.value(role).value<QColor>());
        return format;
    };
    magenta = ink("magenta");
    cyan = ink("cyan");
    green = ink("green");
    orange = ink("orange");
    auto faded = colors.value("foreground").value<QColor>();
    faded.setAlphaF(0.7);
    muted.setForeground(faded);
}

void codeTokens(const QString &text, CodeLanguage language, const CodePalette &palette,
                const std::function<void(int, int, const QTextCharFormat &)> &paint) {
    // Qt's text layout can be quadratic in the number of formats on one line.
    if (text.size() > 4096 || language == CodeLanguage::None)
        return;
    if (language == CodeLanguage::Ini) {
        // One line is a comment, a [section] or key = value; inline comments stay in the value.
        static const QRegularExpression ini(R"(^\s*(?:([#;].*)|(\[[^\]]*\])|([^=:\s][^=:]*?)\s*[=:]\s*(.*)))");
        const auto m = ini.match(text);
        const QTextCharFormat *roles[]{nullptr, &palette.muted, &palette.magenta, &palette.cyan, &palette.green};
        for (int group = 1; group <= 4; ++group)
            if (m.capturedLength(group) > 0)
                paint(m.capturedStart(group), m.capturedLength(group), *roles[group]);
        return;
    }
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
    const auto &pattern = language == CodeLanguage::Hash ? hashStyle : cStyle;
    for (const auto &match : pattern.globalMatch(text)) {
        const auto token = match.capturedView();
        const auto first = token.front();
        const int end = int(match.capturedEnd());
        const QTextCharFormat *role = &palette.magenta;
        if (first == '/' || first == '#')
            role = &palette.muted;
        else if (first == '"' || first == '\'' || first == '\x60')
            role = &palette.green;
        else if (first.isDigit() || token == u"true" || token == u"false" || token == u"null"
                 || token == u"True" || token == u"False" || token == u"None")
            role = &palette.orange;
        else if (end < text.size() && text[end] == '(')
            role = &palette.cyan;
        paint(match.capturedStart(), match.capturedLength(), *role);
    }
}

void highlightCode(QTextDocument *doc, int start, int end, const QString &language, const QVariantMap &colors) {
    // Qt's text layout can be quadratic in the number of formats on one line.
    if (end <= start || end - start > 100000)
        return;
    const auto lang = codeLanguage(language);
    if (lang == CodeLanguage::None)
        return;
    const CodePalette palette(colors);
    QTextCursor cursor(doc);
    for (auto block = doc->findBlock(start); block.isValid() && block.position() < end; block = block.next()) {
        codeTokens(block.text(), lang, palette, [&](int from, int length, const QTextCharFormat &style) {
            cursor.setPosition(block.position() + from);
            cursor.setPosition(block.position() + from + length, QTextCursor::KeepAnchor);
            cursor.mergeCharFormat(style);
        });
    }
}
