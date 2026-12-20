#pragma once
#include <QByteArray>
#include <QString>

struct SourceFile {
    QString path;     // absolute
    QByteArray bytes; // exactly what is on disk, BOM included
    static QString normalize(QString source);
    QString text() const;
    // Empty on success (path and bytes then describe the new file), else a translated error.
    QString save(const QString &normalized, const QString &destination = {});
};
