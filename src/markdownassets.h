#pragma once

#include <QHash>
#include <QImage>
#include <QSet>

// Only the previous preview of this document is reused. QImage shares its pixels.
struct PreviewCache {
    QHash<QByteArray, QImage> bitmaps;
    QList<QByteArray> expressions;
    QHash<QByteArray, QImage> math;
};

struct MarkdownAssets {
    PreviewCache cache;
    QString markdown;
    QString frontmatter;
    QHash<QString, QImage> images;
    QSet<int> starts;
    QHash<int, QImage> drawings;
    QHash<QString, QString> formulas;
};

int frontmatterLength(const QString &source, QString *metadata = nullptr);
MarkdownAssets prepareMarkdown(const QString &source, const QString &path, const PreviewCache &previous = {});
