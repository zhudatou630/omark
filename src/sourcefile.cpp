#include "sourcefile.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryFile>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

// New files have no path and start as Markdown.
bool SourceFile::isMarkdown(const QString &path) {
    static const QStringList suffixes{"md", "markdown", "mdown", "mkd", "mdx"};
    return path.isEmpty() || suffixes.contains(QFileInfo(path).suffix().toLower());
}

namespace {
const QByteArray bom("\xEF\xBB\xBF");

QString restoreEndings(const QString &original, const QString &text) {
    if (!original.contains('\r')) return text;
    if (!original.contains('\n')) return QString(text).replace('\n', '\r');
    const auto crlf = original.count("\r\n");
    if (crlf == original.count('\r') && crlf == original.count('\n'))
        return QString(text).replace("\n", "\r\n");
    QStringList ends;
    QStringList lines;
    qsizetype start = 0;
    for (qsizetype i = 0; i < original.size(); ++i) {
        if (original[i] != '\r' && original[i] != '\n') continue;
        lines << original.mid(start, i - start);
        if (original[i] == '\r' && i + 1 < original.size() && original[i + 1] == '\n') {
            ends << QStringLiteral("\r\n");
            ++i;
        } else {
            ends << QString(original[i]);
        }
        start = i + 1;
    }
    QString dominant = ends.first();
    for (const auto &end : {QStringLiteral("\n"), QStringLiteral("\r\n"), QStringLiteral("\r")})
        if (ends.count(end) > ends.count(dominant)) dominant = end;
    // Unchanged lines may be at their old index or shifted by inserted/deleted lines.
    const auto now = text.split('\n');
    const auto count = now.size() - 1;
    const auto delta = count - lines.size();
    QString out;
    out.reserve(text.size() + count);
    for (qsizetype i = 0; i < count; ++i) {
        out += now[i];
        const auto shifted = i - delta;
        const auto &end = (!delta || (i < lines.size() && lines[i] == now[i])) ? ends[i]
                        : (shifted >= 0 && lines[shifted] == now[i]) ? ends[shifted] : dominant;
        // Don't collapse a bare CR and an empty LF-terminated line into one CRLF.
        if (out.endsWith('\r') && end == "\n") out += '\r';
        out += end;
    }
    return out + now.last();
}

mode_t creationMode() {
    // Reading the mask avoids temporarily changing it for every thread in the process.
    QFile status("/proc/self/status");
    if (status.open(QIODevice::ReadOnly)) {
        for (const auto &line : status.readAll().split('\n'))
            if (line.startsWith("Umask:")) return 0666 & ~line.mid(6).trimmed().toUInt(nullptr, 8);
    }
    return 0600;
}

bool matches(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    return QFileInfo(path).isFile() && file.open(QIODevice::ReadOnly) && file.size() == bytes.size()
        && file.read(bytes.size() + 1) == bytes && file.error() == QFile::NoError;
}

QString writeError(const QString &path, const QString &reason) {
    return QCoreApplication::tr("Cannot save %1: %2").arg(path, reason);
}
} // namespace

QString SourceFile::sizeError(qsizetype bytes, QStringView text) {
    if (bytes <= normalBytes) return {};
    if (bytes > maxBytes) return QCoreApplication::tr("File exceeds %1 MiB").arg(maxBytes / (1024 * 1024));
    // Qt lays out the whole document. Dense blocks and very long lines have different costs.
    int lines = 1, column = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto c = text[i];
        if (c == '\n' || c == '\r' || c == QChar::ParagraphSeparator) {
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
            if (++lines > 150000) return QCoreApplication::tr("Large file exceeds 150,000 lines");
            column = 0;
        } else if (++column > 65536) {
            return QCoreApplication::tr("Large file contains a line longer than 65,536 characters");
        }
    }
    return {};
}

QString SourceFile::normalize(QString source) {
    return source.replace("\r\n", "\n").replace('\r', '\n');
}

QString SourceFile::text() const {
    return normalize(QString::fromUtf8(bytes));
}

QString SourceFile::save(const QString &normalized, const QString &destination) {
    const QString target = destination.isEmpty() ? path : QFileInfo(destination).absoluteFilePath();
    const QFileInfo info(target);
    const QString canonical = info.canonicalFilePath();
    const bool same = destination.isEmpty() || (!path.isEmpty() && !canonical.isEmpty()
                                             && canonical == QFileInfo(path).canonicalFilePath());
    if (!bytes.isValidUtf8() || !normalized.isValidUtf16() || normalized.contains(QChar::Null))
        return QCoreApplication::tr("Expected UTF-8 text");
    if (same && (canonical.isEmpty() || !matches(canonical, bytes)))
        return QCoreApplication::tr("File changed on disk. Save as a new file to keep both versions.");
    const QByteArray data = (bytes.startsWith(bom) ? bom : QByteArray())
                            + restoreEndings(QString::fromUtf8(bytes), normalized).toUtf8();
    if (same && data == bytes) return {};
    if (SourceFile{target, data}.text() != normalized)
        return QCoreApplication::tr("This text cannot be edited without changing special characters");
    if (same && !info.isWritable()) return writeError(target, QString::fromLocal8Bit(strerror(EACCES)));
    if (const auto error = sizeError(data.size(), normalized); !error.isEmpty()) return error;
    const QString output = same ? canonical : target;
    QTemporaryFile temp(QFileInfo(output).absolutePath() + "/.omark-XXXXXX");
    if (!temp.open()) return writeError(target, temp.errorString());
    const auto staged = QFile::encodeName(temp.fileName());
    const auto dest = QFile::encodeName(output);
    if (staged.isEmpty() || temp.write(data) != data.size() || !temp.flush())
        return writeError(target, temp.errorString());
    struct stat status{};
    if ((same && ::stat(dest, &status)) || ::fchmod(temp.handle(), same ? status.st_mode & 0777 : creationMode()))
        return writeError(target, QString::fromLocal8Bit(strerror(errno)));
    if (::fsync(temp.handle())) return writeError(target, QString::fromLocal8Bit(strerror(errno)));
    // Keep the displaced inode until we've checked what was actually replaced, not just the preflight snapshot.
    if (::renameat2(AT_FDCWD, staged, AT_FDCWD, dest, same ? RENAME_EXCHANGE : RENAME_NOREPLACE)) {
        if (errno == EEXIST) return QCoreApplication::tr("%1 already exists. Choose another name.").arg(target);
        return writeError(target, QString::fromLocal8Bit(strerror(errno)));
    }
    temp.setAutoRemove(false);
    if (same) {
        if (QFileInfo(temp.fileName()).isSymLink() || !matches(temp.fileName(), bytes))
            return QCoreApplication::tr("Concurrent save. The other version was preserved at %1").arg(temp.fileName());
        QFile::remove(temp.fileName());
    }
    path = target;
    bytes = data;
    return {};
}
