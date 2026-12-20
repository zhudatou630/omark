#pragma once

#include <QHash>
#include <QImage>
#include <QSet>

struct MarkdownAssets {
    QString markdown;
    QString frontmatter;
    QHash<QString, QImage> images;
    QSet<int> starts;
    QHash<int, QImage> drawings;
    QHash<QString, QString> formulas;
};

int frontmatterLength(const QString &source, QString *metadata = nullptr);
MarkdownAssets prepareMarkdown(const QString &source, const QString &path);
