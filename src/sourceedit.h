#pragma once

#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QVariantMap>

class QTextCursor;

// Highlights Markdown source as it is typed and handles the editing keys that
// Markdown wants: list, task and quote continuation, indent, and inline marks.
class SourceEdit : public QSyntaxHighlighter {
public:
    SourceEdit(QTextDocument *doc, const QVariantMap &colors);
    void setColors(const QVariantMap &colors);
    // Qt::Key and Qt::KeyboardModifiers; true when the key was handled here.
    static bool key(QTextCursor &cursor, int key, int modifiers);

protected:
    void highlightBlock(const QString &text) override;

private:
    QTextCharFormat m_marker, m_muted, m_code, m_link;
};
