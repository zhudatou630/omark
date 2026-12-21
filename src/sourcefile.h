#pragma once
#include <QByteArray>
#include <QString>

struct SourceFile {
    QString path;     // absolute
    QByteArray bytes; // exactly what is on disk, BOM included
    static constexpr int normalBytes = 2 * 1024 * 1024;
    static constexpr int maxBytes = 10 * 1024 * 1024;
    static bool isMarkdown(const QString &path);
    static QString sizeError(qsizetype bytes, QStringView text);
    static QString normalize(QString source);
    QString text() const;
    // Empty on success (path and bytes then describe the new file), else a translated error.
    QString save(const QString &normalized, const QString &destination = {});
};
