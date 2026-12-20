#pragma once

#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QVariantMap>

class QTextCursor;

// Highlights Markdown source as it is typed and handles the editing keys that
// Markdown wants: list, task and quote continuation, indent, and inline marks.
class SourceEdit : public QSyntaxHighlighter {
public:
    // language is "markdown", or a file suffix highlighted with the preview's code rules.
    SourceEdit(QTextDocument *doc, const QVariantMap &colors, const QString &language = QStringLiteral("markdown"));
    void setColors(const QVariantMap &colors);
    void setLanguage(const QString &language);
    // Qt::Key and Qt::KeyboardModifiers; true when the key was handled here.
    static bool key(QTextCursor &cursor, int key, int modifiers, bool markdown = true);

protected:
    void highlightBlock(const QString &text) override;

private:
    void refresh();
    QVariantMap m_colors;
    QString m_language;
    QTextCharFormat m_marker, m_muted, m_code, m_link;
};
