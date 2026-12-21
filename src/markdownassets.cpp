#include "markdownassets.h"
#include "renderers.h"

#include <md4c.h>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImageReader>
#include <QRegularExpression>
#include <QTextDocument>

namespace {
struct Formula {
    int dollars = 0;
    int begin = -1;
    int end = -1;
    QByteArray text;
};

struct Drawing {
    int line;
    bool mermaid;
    QByteArray source;
};

struct Scan {
    const QByteArray &bytes;
    MarkdownAssets &assets;
    QStringList images;
    QList<Drawing> drawings;
    QList<Formula> formulas;
    Formula formula;
    int lines = 0;
    bool code = false;
    bool drawing = false;

    Scan(const QByteArray &text, MarkdownAssets &result) : bytes(text), assets(result) {}

    void finishFormula() {
        if (formula.begin < 0 || formulas.size() >= 512)
            return;
        auto &f = formula;
        while (f.begin && QByteArrayView(" \t\r\n").contains(bytes[f.begin - 1])) --f.begin;
        while (f.end < bytes.size() && QByteArrayView(" \t\r\n").contains(bytes[f.end])) ++f.end;
        f.begin -= f.dollars;
        const QByteArray delimiters(f.dollars, '$');
        if (f.begin < 0 || bytes.mid(f.begin, f.dollars) != delimiters || bytes.mid(f.end, f.dollars) != delimiters)
            return;
        f.text = bytes.mid(f.begin + f.dollars, f.end - f.begin - f.dollars).trimmed();
        f.end += f.dollars;
        if (f.text.isEmpty() || f.text.size() > 4096 || (f.dollars == 1 && f.text.contains('\n')))
            return;
        f.text.replace('\r', ' ').replace('\n', ' ');
        formulas.append(f);
    }
};

// Collect positions before Qt removes Markdown syntax and merges adjacent fences.
void scanMarkdown(Scan &scan) {
    MD_PARSER parser{};
    parser.flags = (unsigned(QTextDocument::MarkdownDialectGitHub) & ~MD_FLAG_FOOTNOTES)
                   | MD_FLAG_NOHTML | MD_FLAG_LATEXMATHSPANS;
    parser.enter_block = [](MD_BLOCKTYPE type, void *detail, void *data) {
        auto &a = *static_cast<Scan *>(data);
        if (type == MD_BLOCK_CODE) {
            a.code = true;
            a.assets.starts.insert(a.lines);
            const auto &lang = static_cast<MD_BLOCK_CODE_DETAIL *>(detail)->lang;
            const auto name = QByteArrayView(lang.text, lang.size);
            a.drawing = (name == "mermaid" || name == "svg") && a.drawings.size() < 32;
            if (a.drawing)
                a.drawings.append({a.lines, name == "mermaid", {}});
        }
        return 0;
    };
    parser.leave_block = [](MD_BLOCKTYPE type, void *, void *data) {
        auto &a = *static_cast<Scan *>(data);
        if (type == MD_BLOCK_CODE)
            a.code = a.drawing = false;
        return 0;
    };
    parser.text = [](MD_TEXTTYPE type, const char *s, unsigned size, void *data) {
        auto &a = *static_cast<Scan *>(data);
        if (a.code && type == MD_TEXT_CODE) {
            if (a.drawing)
                a.drawings.last().source.append(s, size);
            if (size == 1 && *s == '\n') ++a.lines;
        } else if (type == MD_TEXT_LATEXMATH) {
            // MD4C emits a synthetic space for a soft break, not a pointer into the input.
            const auto offset = quintptr(s) - quintptr(a.bytes.constData());
            if (offset < quintptr(a.bytes.size()) && size <= a.bytes.size() - offset) {
                if (a.formula.begin < 0) a.formula.begin = int(offset);
                a.formula.end = int(offset + size);
            }
        }
        return 0;
    };
    parser.enter_span = [](MD_SPANTYPE type, void *detail, void *data) {
        auto &a = *static_cast<Scan *>(data);
        if (type == MD_SPAN_IMG) {
            const auto &src = static_cast<MD_SPAN_IMG_DETAIL *>(detail)->src;
            if (a.images.size() < 128 && src.size <= 4096)
                a.images.append(QString::fromUtf8(src.text, src.size));
        } else if (type == MD_SPAN_LATEXMATH || type == MD_SPAN_LATEXMATH_DISPLAY) {
            a.formula = {};
            a.formula.dollars = type == MD_SPAN_LATEXMATH_DISPLAY ? 2 : 1;
        }
        return 0;
    };
    parser.leave_span = [](MD_SPANTYPE type, void *, void *data) {
        if (type == MD_SPAN_LATEXMATH || type == MD_SPAN_LATEXMATH_DISPLAY)
            static_cast<Scan *>(data)->finishFormula();
        return 0;
    };
    if (md_parse(scan.bytes.constData(), scan.bytes.size(), &parser, &scan) != 0) {
        scan.formulas.clear();
        scan.drawings.clear();
        scan.images.clear();
        scan.assets.starts.clear();
    }
}

QImage drawingImage(const QByteArray &source, bool mermaid, const PreviewCache &previous, PreviewCache &cache,
                    qsizetype &budget, bool local = false) {
    const auto key = (local ? "file" : mermaid ? "mermaid" : "svg") + QCryptographicHash::hash(source, QCryptographicHash::Sha256);
    auto image = previous.bitmaps.value(key);
    if (image.isNull()) {
        image = renderDrawing(source, mermaid);
        if (local) image.setDevicePixelRatio(2);
    }
    if (image.isNull() || image.sizeInBytes() > budget) return {};
    budget -= image.sizeInBytes();
    cache.bitmaps.insert(key, image);
    return image;
}

void readImages(const QStringList &names, const QString &path, MarkdownAssets &assets,
                const PreviewCache &previous, qsizetype &budget, const QElapsedTimer &timer) {
    auto &images = assets.images;
    const QDir root(QFileInfo(path).canonicalPath());
    for (const auto &name : names) {
        const QUrl url(name);
        if (!url.isValid() || !url.authority().isEmpty() || (!url.isRelative() && !url.isLocalFile())
            || images.contains(name) || name.isEmpty())
            continue;
        const QFileInfo file(root, url.path());
        const auto local = file.canonicalFilePath();
        if (local.isEmpty() || root.relativeFilePath(local).startsWith("../") || !file.isFile()
            || file.size() > 10 * 1024 * 1024)
            continue;
        if (file.suffix().compare("svg", Qt::CaseInsensitive) == 0) {
            QFile svg(local);
            if (timer.elapsed() < 5000 && file.size() <= 1024 * 1024 && svg.open(QIODevice::ReadOnly)) {
                auto image = drawingImage(svg.read(1024 * 1024 + 1), false, previous, assets.cache, budget, true);
                if (!image.isNull()) images.insert(name, image);
            }
            continue;
        }
        QBuffer buffer;
        QImageReader reader(local);
        QByteArray key;
        // Qt needs the filename to infer pixel density (e.g. photo@2x.png).
        if (!QFileInfo(local).fileName().contains('@')) {
            QFile input(local);
            if (!input.open(QIODevice::ReadOnly)) continue;
            buffer.setData(input.read(file.size() + 1));
            if (input.error() != QFileDevice::NoError || buffer.size() != file.size()) continue;
            key = QCryptographicHash::hash(buffer.data(), QCryptographicHash::Sha256);
            buffer.open(QIODevice::ReadOnly);
            reader.setDevice(&buffer);
        }
        reader.setDecideFormatFromContent(true);
        const auto type = reader.format();
        if (type != "png" && type != "jpeg" && type != "webp" && type != "gif" && type != "bmp")
            continue;
        const auto size = reader.size();
        if (size.isEmpty() || qint64(size.width()) * size.height() > 24000000)
            continue;
        const auto scaled = size.boundedTo({2048, 2048});
        if (size != scaled)
            reader.setScaledSize(size.scaled(scaled, Qt::KeepAspectRatio));
        reader.setAutoTransform(true);
        auto image = previous.bitmaps.value(key);
        if (image.isNull()) image = reader.read();
        if (image.isNull() || image.sizeInBytes() > budget)
            continue;
        if (!key.isEmpty()) assets.cache.bitmaps.insert(key, image);
        budget -= image.sizeInBytes();
        images.insert(name, image);
        if (budget <= 0)
            break;
    }
}

} // namespace

int frontmatterLength(const QString &source, QString *metadata) {
    if (!source.startsWith("---")) return 0;
    static const QRegularExpression header(R"(\A---[ \t]*\r?\n(?:([\s\S]*?)\r?\n)??(?:---|\.\.\.)[ \t]*(?:\r?\n|\z))");
    const auto match = header.match(source);
    if (metadata) *metadata = match.captured(1);
    return match.capturedLength();
}

MarkdownAssets prepareMarkdown(const QString &source, const QString &path, const PreviewCache &previous) {
    MarkdownAssets assets;
    assets.markdown = source;
    assets.markdown.remove(0, frontmatterLength(source, &assets.frontmatter));
    const auto bytes = assets.markdown.toUtf8();
    Scan scan(bytes, assets);
    scanMarkdown(scan);
    QElapsedTimer timer;
    timer.start();
    qsizetype budget = 48 * 1024 * 1024;
    if (!path.isEmpty() && !scan.images.isEmpty())
        readImages(scan.images, path, assets, previous, budget, timer);
    if (!scan.formulas.isEmpty()) {
        QList<QByteArray> unique;
        for (const auto &f : scan.formulas)
            if (!unique.contains(f.text)) unique.append(f.text);
        const auto math = unique == previous.expressions ? previous.math : renderMath(unique);
        if (math.size() == unique.size()) {
            assets.cache.expressions = unique;
            assets.cache.math = math;
        }
        QByteArray preview;
        int offset = 0;
        for (const auto &f : scan.formulas) {
            if (f.begin < offset)
                continue;
            const auto key = QByteArray("omark-math:") + QByteArray::number(f.begin);
            const auto name = QString::fromLatin1(key);
            assets.images.insert(name, math.value(f.text));
            auto original = QString::fromUtf8(bytes.mid(f.begin, f.end - f.begin));
            assets.formulas.insert(name, original.replace("\r\n", "\n").replace('\n', QChar::LineSeparator));
            preview.append(bytes.constData() + offset, f.begin - offset);
            preview += "![formula](" + key + ")";
            offset = f.end;
        }
        preview += bytes.mid(offset);
        assets.markdown = QString::fromUtf8(preview);
    }
    for (const auto &drawing : scan.drawings) {
        if (timer.elapsed() >= 5000 || budget <= 0)
            break;
        auto image = drawingImage(drawing.source, drawing.mermaid, previous, assets.cache, budget);
        if (!image.isNull()) assets.drawings.insert(drawing.line, image);
    }
    return assets;
}
