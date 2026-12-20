#pragma once

#include <QColor>
#include <QVariantMap>
#include <functional>

class QTextDocument;

// Calls paint(start, length, ink) for each token of one line; nothing for unknown languages or long lines.
void codeTokens(const QString &line, const QString &language, const QVariantMap &colors,
                const std::function<void(int, int, const QColor &)> &paint);
void highlightCode(QTextDocument *doc, int start, int end, const QString &language, const QVariantMap &colors);
