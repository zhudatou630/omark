#pragma once

#include <QTextCharFormat>
#include <QVariantMap>
#include <functional>

class QTextDocument;

enum class CodeLanguage { None, Ini, Slash, Hash };
CodeLanguage codeLanguage(const QString &name);

// Token formats resolved once from the theme colors.
struct CodePalette {
    explicit CodePalette(const QVariantMap &colors);
    QTextCharFormat muted, magenta, cyan, green, orange;
};

// Calls paint(start, length, format) for each token of one line; nothing for unknown languages or long lines.
void codeTokens(const QString &line, CodeLanguage language, const CodePalette &palette,
                const std::function<void(int, int, const QTextCharFormat &)> &paint);
void highlightCode(QTextDocument *doc, int start, int end, const QString &language, const QVariantMap &colors);
