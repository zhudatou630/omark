#pragma once

#include <QList>
#include <QString>

class QTextDocument;

// Maps cursor positions between Markdown source and Backend's rendered document.
// Rendered text keeps source order, so one forward pass pairs each visible character
// with its next occurrence and stores the result as runs of 1:1 positions.
class SourceMap {
public:
    void build(const QString &source, const QTextDocument *rendered);
    int toSource(int pos) const;
    int toRendered(int pos) const;

private:
    struct Run { int rendered, source, length; };
    QList<Run> m_runs;
};
