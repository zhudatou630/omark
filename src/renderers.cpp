#include "renderers.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QProcess>
#include <QTemporaryDir>
#include <QXmlStreamReader>
#include <sys/resource.h>

namespace {
// No document paths, user environment, network or desktop session in the renderer.
bool run(const QTemporaryDir &dir, QStringList command, const QByteArray &input = {}) {
    if (!dir.isValid())
        return false;
    const QDir app(QCoreApplication::applicationDirPath());
    const QString tools = app.exists("renderers") ? app.filePath("renderers") : app.absoluteFilePath("../lib/omark");
    if (command.first().startsWith("/tools/") && !QFileInfo::exists(tools + '/' + QFileInfo(command.first()).fileName()))
        return false;
    QStringList args{"--unshare-all", "--die-with-parent", "--clearenv", "--ro-bind", "/usr", "/usr",
                     "--symlink", "usr/lib", "/lib", "--symlink", "usr/lib", "/lib64", "--proc", "/proc", "--dev", "/dev",
                     "--ro-bind", "/etc/fonts", "/etc/fonts", "--ro-bind", "/etc/machine-id", "/etc/machine-id",
                     "--ro-bind-try", "/var/cache/fontconfig", "/var/cache/fontconfig",
                     "--ro-bind-try", tools, "/tools", "--bind", dir.path(), "/tmp", "--chdir", "/tmp",
                     "--setenv", "HOME", "/tmp", "--setenv", "LANG", "C.UTF-8", "--setenv", "LD_LIBRARY_PATH", "/tools",
                     "--setenv", "QT_QPA_PLATFORM", "offscreen"};
    QProcess process;
    process.setChildProcessModifier([] {
        const rlimit memory{1024ULL << 20, 1024ULL << 20}, output{16 << 20, 16 << 20}, core{0, 0};
        setrlimit(RLIMIT_AS, &memory);
        setrlimit(RLIMIT_FSIZE, &output);
        setrlimit(RLIMIT_CORE, &core);
    });
    process.setStandardOutputFile(dir.filePath("output"));
    process.setStandardErrorFile(dir.filePath("errors"));
    process.start("/usr/bin/bwrap", args + command);
    if (!input.isEmpty())
        process.write(input);
    process.closeWriteChannel();
    if (!process.waitForFinished(2500)) {
        process.kill();
        process.waitForFinished(500);
        return false;
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}
} // namespace

QHash<QByteArray, QImage> renderMath(const QList<QByteArray> &expressions, const QHash<QByteArray, QImage> &cached) {
    QHash<QByteArray, QImage> result;
    if (expressions.isEmpty())
        return result;
    QHash<QByteArray, int> missingIndex;
    QList<QByteArray> missing;
    for (const auto &formula : expressions) {
        if (!cached.contains(formula) && !missingIndex.contains(formula)) {
            missingIndex.insert(formula, int(missing.size()));
            missing.append(formula);
        }
    }
    QTemporaryDir dir;
    QByteArray errors;
    bool rendered = false;
    if (!missing.isEmpty() && dir.isValid()) {
        QFile batch(dir.filePath("input"));
        if (batch.open(QIODevice::WriteOnly)) {
            bool valid = true;
            for (int i = 0; i < missing.size(); ++i) {
                // The helper interprets separate lines as filenames and options. Never accept either from Markdown.
                const auto &formula = missing[i];
                if (formula.contains('\n') || formula.contains('\r') || formula.size() > 4096) {
                    valid = false;
                    break;
                }
                batch.write(QByteArray::number(i) + ".png\n$" + formula + "$\n---\n");
            }
            batch.close();
            if (valid && batch.error() == QFileDevice::NoError
                && run(dir, {"/tools/jkqtmathtext_render", "--inputfile", "input",
                             "--outputdir", "/tmp", "--font", "+XITS", "--fontsize", "30",
                             "--sizeincrease", "3", "--background", "transparent"})) {
                rendered = true;
                // JKQT produces a partial PNG and exits successfully even on parse errors.
                errors = read(dir.filePath("errors"));
            }
        }
    }
    // Enforce one pixel budget in document order across cached and freshly rendered formulas alike.
    qint64 budget = 8000000;
    for (const auto &formula : expressions) {
        if (result.contains(formula))
            continue;
        if (const auto it = cached.constFind(formula); it != cached.cend()) {
            const auto &image = it.value();
            const qint64 pixels = qint64(image.width()) * image.height();
            if (!image.isNull() && pixels <= budget) {
                budget -= pixels;
                result.insert(formula, image);
            }
            continue;
        }
        if (!rendered || errors.contains("$" + formula + "$"))
            continue;
        QImageReader reader(dir.filePath(QString::number(missingIndex.value(formula)) + ".png"), "png");
        const auto size = reader.size();
        const qint64 pixels = qint64(size.width()) * size.height();
        if (size.isEmpty() || pixels > budget)
            continue;
        auto image = reader.read();
        if (!image.isNull()) {
            budget -= pixels;
            result.insert(formula, image);
        }
    }
    return result;
}

QImage renderDrawing(const QByteArray &source, bool mermaid) {
    if (source.isEmpty() || source.size() > 1024 * 1024)
        return {};
    QTemporaryDir dir;
    QByteArray svg = source;
    if (mermaid) {
        if (source.size() > 65536 || !run(dir, {"/tools/mmdr", "-i", "-", "-t", "neutral"}, source))
            return {};
        svg = read(dir.filePath("output"));
    }
    QXmlStreamReader xml(svg);
    if (!xml.readNextStartElement() || xml.name() != u"svg")
        return {};
    const double width = xml.attributes().value("width").toDouble();
    const int pixels = width >= 1 && width < 1024 ? qRound(width * 2) : 2048;
    // Resolve from stdin, not a local base URI. Bound both axes, including very tall diagrams.
    if (!run(dir, {"/usr/bin/rsvg-convert", "-a", "-w", QString::number(pixels), "-h", "1800"}, svg))
        return {};
    return QImage(dir.filePath("output"), "PNG");
}
