#pragma once

#include <QColor>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QVariantMap>

#include "codehighlight.h"

class QTextCursor;

// Highlights Markdown source as it is typed and handles the editing keys that
// Markdown wants: list, task and quote continuation, indent, and inline marks.
class SourceEdit : public QSyntaxHighlighter {
public:
    // language is "markdown", or a file suffix highlighted with the preview's code rules.
    SourceEdit(QTextDocument *doc, const QVariantMap &colors,
               const QString &language = QStringLiteral("markdown"),
               bool live = false, const QColor &surface = {}, const QColor &link = {});
    ~SourceEdit() override;
    void setColors(const QVariantMap &colors, const QColor &surface = {}, const QColor &link = {});
    void setLanguage(const QString &language);
    void setLive(bool live);
    bool live() const { return m_live; }
    // Returns true only when active-block rehighlighting actually ran.
    bool setActiveBlock(int blockNumber);
    int activeBlock() const { return m_activeBlock; }
    // Qt::Key and Qt::KeyboardModifiers; true when the key was handled here.
    static bool key(QTextCursor &cursor, int key, int modifiers, bool markdown = true);

protected:
    void highlightBlock(const QString &text) override;

private:
    void refresh();
    int computeFrontmatterEnd() const;
    void syncFrontmatter(int position, int charsRemoved, int charsAdded);

    QString m_language;
    CodeLanguage m_code = CodeLanguage::None;
    bool m_live = false;
    int m_activeBlock = -1;
    int m_frontmatterEnd = -1;
    bool m_updatingFrontmatter = false;
    QColor m_surface;
    QColor m_link;
    CodePalette m_palette{QVariantMap()};
    CodePalette m_monoPalette{QVariantMap()};
    // Pre-built format templates reused across highlightBlock() calls.
    QTextCharFormat m_markerFormat;
    QTextCharFormat m_mutedFormat;
    QTextCharFormat m_codeFormat;
    QTextCharFormat m_linkFormat;
    QTextCharFormat m_liveLinkFormat;
    QTextCharFormat m_liveCodeFormat;
    QTextCharFormat m_codeDelimFormat;
    QTextCharFormat m_mathFormat;
    QTextCharFormat m_quoteFormat;
    QTextCharFormat m_strikeMutedFormat;
    QTextCharFormat m_monoBase;
    QTextCharFormat m_monoMuted;
    QTextCharFormat m_tableBase;
    QTextCharFormat m_hiddenFormat;
};
