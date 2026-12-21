#include "backend.h"
#include "codehighlight.h"

#include <QPainter>
#include <QQuickItem>
#include <QClipboard>
#include <QGuiApplication>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QEventLoopLocker>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextTable>
#include <QtConcurrentRun>

namespace {
const QTextDocument::MarkdownFeatures features{QTextDocument::MarkdownDialectGitHub, QTextDocument::MarkdownNoHTML};

// Qt loses empty image labels and mispairs ** next to Chinese quotation marks.
// A temporary non-punctuation character fixes the boundaries without changing copied text.
void importMarkdown(QTextDocument &doc, QString text) {
    constexpr QChar marker(0xe001);
    if (!text.contains(marker)) {
        static const QRegularExpression boundaries(
            "(?<=!\\[)(?=\\])|(?<=\\*\\*)(?=[“‘《「『【（])|(?<=[”’》」』】）])(?=\\*\\*)");
        text.replace(boundaries, QString(marker));
        doc.setMarkdown(text, features);
        if (text.contains(marker)) {
            QTextCursor hit(&doc);
            while (!(hit = doc.find(QString(marker), hit)).isNull())
                hit.removeSelectedText();
        }
    } else {
        doc.setMarkdown(text, features);
    }
}

struct ReadResult {
    QString source;
    QString error;
    MarkdownAssets assets = {};
    QByteArray bytes = {};
};

ReadResult readFile(const QString &path, const QByteArray &known) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly))
        return {{}, Backend::tr("Cannot open this file")};
    const QByteArray bytes = file.read(SourceFile::maxBytes + 1);
    if (file.error() != QFileDevice::NoError)
        return {{}, file.errorString()};
    if (bytes.size() > SourceFile::maxBytes)
        return {{}, SourceFile::sizeError(bytes.size(), {})};
    // A disk check that finds the known bytes skips asset preparation.
    if (bytes == known)
        return {{}, {}, {}, bytes};
    if (bytes.contains('\0') || !bytes.isValidUtf8())
        return {{}, Backend::tr("Expected UTF-8 text")};
    const auto source = QString::fromUtf8(bytes);
    if (const auto error = SourceFile::sizeError(bytes.size(), source); !error.isEmpty())
        return {{}, error};
    const bool render = SourceFile::isMarkdown(path) && bytes.size() <= SourceFile::normalBytes;
    return {source, {}, render ? prepareMarkdown(source, path) : MarkdownAssets{}, bytes};
}

struct Run { int start, end; QTextCharFormat style; };

bool webUrl(const QUrl &url) {
    return url.isValid() && !url.host().isEmpty() && (url.scheme() == "https" || url.scheme() == "http");
}

void decorateLink(QTextCharFormat &style, const QColor &color) {
    style.setForeground(color);
    style.setFontUnderline(true);
    auto underline = color;
    underline.setAlphaF(0.45);
    style.setUnderlineColor(underline);
}

// Qt misses bare URLs next to CJK punctuation, in particular localhost and non-ASCII paths.
void bareLinks(QList<Run> &runs, const QTextFragment &part, const QTextCharFormat &style, const QColor &color) {
    const QString text = part.text();
    if (!text.contains("://") && !text.contains("www.", Qt::CaseInsensitive))
        return;
    static const QRegularExpression pattern(
        "(?<![a-z0-9_@])(?:https?://|www\\.)[^\\s<>\"`、。〈〉《》「」『』【】〔〕〖〗！？，：；（）‘’“”…—–·～]+",
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    for (const auto &match : pattern.globalMatch(text)) {
        auto label = match.capturedView();
        // Trim prose punctuation, but keep balanced pairs such as a Wikipedia title or IPv6 host.
        int parens = label.count(u')') - label.count(u'(');
        int brackets = label.count(u']') - label.count(u'[');
        while (!label.isEmpty()) {
            const auto last = label.back();
            if (last == ')' && parens > 0)
                --parens;
            else if (last == ']' && brackets > 0)
                --brackets;
            else if (!QStringView(u".,:;!?'").contains(last))
                break;
            label.chop(1);
        }
        QString href = label.toString();
        if (label.startsWith(u"www.", Qt::CaseInsensitive))
            href.prepend("http://");
        if (!webUrl(QUrl(href)))
            continue;
        auto anchor = style;
        anchor.setAnchor(true);
        anchor.setAnchorHref(href);
        decorateLink(anchor, color);
        const int start = part.position() + match.capturedStart();
        runs.append({start, start + int(label.size()), anchor});
    }
}
} // namespace

Backend::Backend(FilePicker &picker) : m_picker(picker) {
    // Writers truncate then write, or write a temporary file and rename it: wait for them to settle.
    m_settle.setSingleShot(true);
    m_settle.setInterval(250);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_settle, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_settle, qOverload<>(&QTimer::start));
    connect(&m_settle, &QTimer::timeout, this, &Backend::checkDisk);
    // A picker may be shared between backends: only the one that asked handles the reply.
    connect(&picker, &FilePicker::openSelected, this, [this](const QUrl &url) {
        if (!m_picking) return;
        setPicking(false);
        emit openRequested(url);
    });
    connect(&picker, &FilePicker::folderSelected, this, [this](const QString &path) {
        if (!m_picking) return;
        setPicking(false);
        emit folderSelected(path);
    });
    connect(&picker, &FilePicker::saveSelected, this, [this](const QUrl &url) {
        if (!m_picking) return;
        setPicking(false);
        if (!url.isLocalFile() || !url.host().isEmpty() || url.toLocalFile().isEmpty())
            emit failed(tr("Drop a local file"));
        else
            writeFile(url.toLocalFile());
    });
    connect(&picker, &FilePicker::canceled, this, [this] {
        if (!m_picking) return;
        setPicking(false);
        emit canceled();
    });
    connect(&picker, &FilePicker::failed, this, [this] {
        if (!m_picking) return;
        setPicking(false);
        emit failed(tr("Cannot open the file chooser"));
    });
}

void Backend::setPicking(bool picking) {
    m_picking = picking;
    emit busyChanged();
}

void Backend::choose(const QString &folder) {
    if (busy()) return;
    setPicking(true);
    m_picker.openFile(folder);
}

void Backend::chooseFolder() {
    if (busy()) return;
    setPicking(true);
    m_picker.chooseFolder();
}

void Backend::open(const QUrl &url, bool discard) {
    if (busy()) return;
    if (modified() && !discard) {
        emit confirmOpen(url);
        return;
    }
    if (!url.isLocalFile() || !url.host().isEmpty()) {
        emit failed(tr("Drop a local file"));
        return;
    }
    const QString path = url.toLocalFile();
    ++m_generation;
    m_busy = true;
    emit busyChanged();
    auto *job = new QFutureWatcher<ReadResult>(this);
    const auto lock = QSharedPointer<QEventLoopLocker>::create();
    connect(job, &QFutureWatcherBase::finished, this, [this, job, path, lock] {
        const auto result = job->result();
        job->deleteLater();
        m_busy = false;
        emit busyChanged();
        if (!result.error.isEmpty()) {
            emit failed(result.error);
            return;
        }
        emit aboutToReplace();
        adopt(path, result.bytes, result.source, result.assets);
        m_settle.start(); // Catch saves made while the initial renderers ran, before watch().
        m_name = QFileInfo(path).fileName();
        resetEditor();
    });
    job->setFuture(QtConcurrent::run(readFile, path, QByteArray()));
}

void Backend::adopt(const QString &path, const QByteArray &bytes, const QString &source, const MarkdownAssets &assets) {
    m_file = {path, bytes};
    m_large = bytes.size() > SourceFile::normalBytes;
    m_previewPath = path;
    m_source = source;
    m_assets = assets;
    m_editor = nullptr;
    m_composing = false;
    m_map = {};
    watch();
    setDiskNotice({});
}

// Watch the directory only while the file is absent, not on every unrelated build or Git operation.
void Backend::watch() {
    const auto old = m_watcher.files() + m_watcher.directories();
    if (!old.isEmpty()) m_watcher.removePaths(old);
    if (m_file.path.isEmpty()) return;
    if (!m_watcher.addPath(m_file.path))
        m_watcher.addPath(QFileInfo(m_file.path).absolutePath());
}

void Backend::setDiskNotice(const QString &notice) {
    if (notice == m_diskNotice) return;
    m_diskNotice = notice;
    emit diskNoticeChanged();
}

// Compares bytes, so the echo of our own save finds nothing new; a newer generation
// (open, new, save or another check) makes a stale result irrelevant.
void Backend::checkDisk() {
    if (m_file.path.isEmpty()) return;
    if (busy() || m_composing) {
        m_settle.start();
        return;
    }
    if (m_watcher.files().isEmpty()) watch();
    const int id = ++m_generation;
    auto *job = new QFutureWatcher<ReadResult>(this);
    const auto lock = QSharedPointer<QEventLoopLocker>::create();
    connect(job, &QFutureWatcherBase::finished, this, [this, job, id, lock] {
        const auto result = job->result();
        job->deleteLater();
        if (id != m_generation) return;
        if (busy() || m_composing) {
            m_settle.start();
            return;
        }
        if (!result.error.isEmpty()) {
            setDiskNotice(QFileInfo::exists(m_file.path) ? tr("Cannot reload from disk: %1").arg(result.error)
                                                         : tr("Deleted on disk. The text here is kept."));
        } else if (result.bytes == m_file.bytes) {
            setDiskNotice({});
        } else if (modified()) {
            setDiskNotice(tr("Changed on disk. Your edits are kept; save as a new file to keep both."));
        } else {
            emit aboutToReload();
            adopt(m_file.path, result.bytes, result.source, result.assets);
            emit previewChanged();
            emit reloaded();
        }
    });
    job->setFuture(QtConcurrent::run(readFile, m_file.path, m_file.bytes));
}

void Backend::resetEditor() {
    emit nameChanged();
    emit modifiedChanged();
    emit previewChanged();
    emit loaded();
}

void Backend::newFile() {
    if (busy()) return;
    emit aboutToReplace();
    ++m_generation;
    m_name = tr("Untitled") + ".md";
    adopt({}, {}, {}, {});
    resetEditor();
}

bool Backend::markdown() const {
    return !m_large && SourceFile::isMarkdown(m_file.path);
}

bool Backend::largeMarkdown() const {
    return m_large && SourceFile::isMarkdown(m_file.path);
}

bool Backend::longLines() const {
    // Qt's word-boundary wrapping can stall on huge unbroken strings.
    int length = 0;
    for (QChar c : m_source) {
        if (c == '\n' || c == '\r') length = 0;
        else if (++length > 4096) return true;
    }
    return false;
}

QString Backend::syntax() const {
    if (m_large) return {};
    return markdown() ? QStringLiteral("markdown") : QFileInfo(m_file.path).suffix();
}

bool Backend::modified() const {
    return m_editor && m_editor->document()->isModified();
}

static QString draft(const QTextDocument *doc) {
    return doc->toRawText().replace(QChar::ParagraphSeparator, '\n');
}

QString Backend::editorText() const {
    return m_editor ? draft(m_editor->document()) : m_file.text();
}

bool Backend::attach(QQuickTextDocument *target, const QVariantMap &colors) {
    auto *doc = target->textDocument();
    if (draft(doc) != m_file.text()) {
        emit failed(tr("This text cannot be edited without changing special characters"));
        return false;
    }
    doc->setModified(false);
    m_editor = new SourceEdit(doc, colors, syntax());
    connect(doc, &QTextDocument::modificationChanged, this, &Backend::modifiedChanged);
    // Undoing back to the saved text makes a pending disk change loadable again.
    connect(doc, &QTextDocument::modificationChanged, this, [this](bool changed) {
        if (!changed && !m_diskNotice.isEmpty()) m_settle.start();
    });
    return true;
}

void Backend::recolor(const QVariantMap &colors) {
    if (m_editor) m_editor->setColors(colors);
}

QString Backend::cursorLocation(int position) const {
    if (!m_editor) return {};
    const auto block = m_editor->document()->findBlock(position);
    if (!block.isValid()) return {};
    return QString::number(block.blockNumber() + 1) + ':' + QString::number(position - block.position() + 1);
}

QPoint Backend::editKey(int position, int start, int end, int key, int modifiers) {
    QTextCursor cursor(m_editor->document());
    cursor.setPosition(position == start ? end : start);
    cursor.setPosition(position, QTextCursor::KeepAnchor);
    if (!SourceEdit::key(cursor, key, modifiers, markdown())) return {-1, -1};
    return {cursor.anchor(), cursor.position()};
}

void Backend::save(bool saveAs) {
    if (busy()) return;
    if (saveAs || m_file.path.isEmpty()) {
        setPicking(true);
        m_picker.saveFile(m_name);
    } else {
        writeFile({});
    }
}

void Backend::writeFile(const QString &path) {
    const auto error = m_file.save(editorText(), path);
    if (!error.isEmpty()) {
        emit failed(error);
        return;
    }
    ++m_generation;
    watch();
    setDiskNotice({});
    m_name = QFileInfo(m_file.path).fileName();
    const bool large = m_file.bytes.size() > SourceFile::normalBytes;
    if (m_large != large) {
        m_large = large;
        m_previewPath.clear();
    }
    if (m_previewPath != m_file.path) emit previewChanged();
    if (m_editor) {
        m_editor->setLanguage(syntax()); // Save as may change the suffix.
        m_editor->document()->setModified(false);
    }
    emit nameChanged();
    emit saved();
}

int Backend::mapPosition(QQuickTextDocument *body, int pos, bool toSource) {
    if (!m_mapped) {
        m_map.build(editorText(), body->textDocument());
        m_mapped = true;
    }
    return toSource ? m_map.toSource(pos) : m_map.toRendered(pos);
}

void Backend::preparePreview() {
    if (busy()) return;
    const auto source = editorText();
    if (m_previewPath == m_file.path && (source == m_source || source == SourceFile::normalize(m_source))) {
        emit previewReady(false);
        return;
    }
    // Unsaved Markdown can cross the preview limit in either direction (including undo).
    if (SourceFile::isMarkdown(m_file.path)) {
        const bool large = modified()
            ? source.size() > SourceFile::normalBytes / 3 && source.toUtf8().size() > SourceFile::normalBytes
            : m_file.bytes.size() > SourceFile::normalBytes;
        if (large != m_large) {
            m_large = large;
            m_editor->setLanguage(syntax());
        }
    }
    if (!markdown()) {
        m_assets = {};
        m_source = source;
        m_previewPath = m_file.path;
        emit previewChanged();
        emit previewReady(true);
        return;
    }
    m_busy = true;
    emit busyChanged();
    auto *job = new QFutureWatcher<MarkdownAssets>(this);
    const auto lock = QSharedPointer<QEventLoopLocker>::create();
    connect(job, &QFutureWatcherBase::finished, this, [this, job, source, lock] {
        m_assets = job->result();
        job->deleteLater();
        m_source = source;
        m_previewPath = m_file.path;
        m_busy = false;
        emit busyChanged();
        emit previewChanged();
        emit previewReady(true);
    });
    job->setFuture(QtConcurrent::run(prepareMarkdown, source, m_file.path, m_assets.cache));
}

int Backend::headingPosition(const QString &fragment) const {
    const auto slug = QUrl::fromPercentEncoding(fragment.mid(1).toUtf8()).toLower();
    return slug.isEmpty() ? 0 : m_anchors.value(slug, -1);
}

QList<int> Backend::matches(QQuickTextDocument *target, const QString &query) const {
    QList<int> positions;
    if (query.isEmpty())
        return positions;
    // Raw text preserves QTextCursor offsets across tables and frames.
    const auto text = target->textDocument()->toRawText();
    int from = 0;
    while ((from = text.indexOf(query, from, Qt::CaseInsensitive)) >= 0) {
        positions.append(from);
        from += query.size();
    }
    return positions;
}

void Backend::copyCode(QQuickTextDocument *target, int position) const {
    const auto *frame = target->textDocument()->frameAt(position);
    if (!frame || !frame->parentFrame())
        return;
    auto cursor = frame->firstCursorPosition();
    cursor.setPosition(frame->lastPosition(), QTextCursor::KeepAnchor);
    auto source = frame->frameFormat().stringProperty(QTextFormat::UserProperty);
    if (source.isEmpty()) source = cursor.selectedText();
    QGuiApplication::clipboard()->setText(source.replace(QChar::ParagraphSeparator, '\n'));
}

QTextImageFormat Backend::previewFormat(QTextDocument *doc, const QImage &bitmap, QTextImageFormat image) {
    const QString key = "omark-image:" + QString::number(m_previews.size());
    m_previews.append(bitmap);
    doc->addResource(QTextDocument::ImageResource, QUrl(key), bitmap);
    image.setName(key);
    image.setAnchor(true);
    image.setAnchorHref(key);
    image.setMaximumWidth(QTextLength(QTextLength::PercentageLength, 100));
    return image;
}

void Backend::indexDocument(QTextDocument *doc) {
    static const QRegularExpression punctuation(R"([^\p{L}\p{M}\p{N}\p{Pc} -])");
    QHash<QString, int> occurrences;
    for (auto block = doc->begin(); block.isValid(); block = block.next()) {
        const auto format = block.blockFormat();
        if (format.intProperty(QTextFormat::BlockQuoteLevel) > 0 && !format.hasProperty(QTextFormat::BlockCodeLanguage))
            m_quotes.append(QVariantMap{{"start", block.position()}, {"end", block.position() + block.length() - 1}});
        const int level = format.headingLevel();
        if (!level)
            continue;
        const auto title = block.text().trimmed();
        QString id = title.toLower().remove(punctuation).replace(' ', '-');
        const int n = occurrences[id]++;
        if (n)
            id += "-" + QString::number(n);
        m_anchors.insert(id, block.position());
        m_outline.append(QVariantMap{{"title", title}, {"level", level}, {"position", block.position()}});
    }
    for (const auto *frame : doc->rootFrame()->childFrames()) {
        if (qobject_cast<const QTextTable *>(frame))
            continue;
        const auto language = frame->frameFormat().stringProperty(QTextFormat::BlockCodeLanguage);
        m_codeBlocks.append(QVariantMap{{"position", frame->firstPosition()}, {"language", language}});
    }
    emit indexed();
}

void Backend::render(QQuickTextDocument *target, bool raw, QColor surface, QColor link, const QVariantMap &colors) {
    QTextDocument *doc = target->textDocument();
    // Setting QTextDocument directly bypasses TextEdit's automatic large-text viewport flag.
    if (auto *item = qobject_cast<QQuickItem *>(target->parent()))
        item->setFlag(QQuickItem::ItemObservesViewport, m_source.size() > 10000);
    doc->setUndoRedoEnabled(false);
    m_mapped = false;
    m_anchors.clear();
    m_previews.clear();
    m_outline.clear();
    m_quotes.clear();
    m_codeBlocks.clear();
    // Remove overlays before replacing the document: their offsets belong to the old text.
    emit indexed();
    if (raw || !markdown()) {
        doc->setPlainText(m_source);
        if (!markdown()) {
            QTextCursor cursor(doc);
            cursor.beginEditBlock();
            highlightCode(doc, 0, doc->characterCount(), QFileInfo(m_file.path).suffix(), colors);
            cursor.endEditBlock();
        }
        return;
    }
    doc->setIndentWidth(24);
    doc->setLayoutEnabled(false);
    importMarkdown(*doc, m_assets.markdown);
    QTextCursor cursor(doc);
    cursor.beginEditBlock();
    // Qt can add a blank line to the first cell when a table follows a quote.
    for (auto *frame : doc->rootFrame()->childFrames()) {
        auto *table = qobject_cast<QTextTable *>(frame);
        if (!table)
            continue;
        auto first = table->firstCursorPosition();
        if (first.block().length() == 1 && first.position() < table->cellAt(0, 0).lastPosition())
            first.deleteChar();
    }
    struct Fence { int start, end; QString language; int line; };
    QList<Fence> fences;
    int codeLine = 0;
    QHash<qint64, QImage> tinted;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        cursor.setPosition(block.position());
        auto fmt = block.blockFormat();
        const bool code = fmt.hasProperty(QTextFormat::BlockCodeLanguage) || fmt.hasProperty(QTextFormat::BlockCodeFence);
        const bool quote = fmt.intProperty(QTextFormat::BlockQuoteLevel) > 0;
        const int heading = fmt.headingLevel();
        auto *table = cursor.currentTable();
        const bool compact = table || code || block.textList();
        fmt.setLineHeight(heading ? 115 : 135, QTextBlockFormat::ProportionalHeight);
        fmt.setTopMargin(heading && block.position() ? 20 : 0);
        if (code && !table && !block.textList()) {
            const auto language = fmt.stringProperty(QTextFormat::BlockCodeLanguage);
            if (!m_assets.starts.contains(codeLine) && !fences.isEmpty() && fences.last().end + 1 == block.position()
                && fences.last().language == language)
                fences.last().end = block.position() + block.length() - 1;
            else
                fences.append({block.position(), block.position() + block.length() - 1, language, codeLine});
        }
        fmt.setBottomMargin(compact ? 0 : 10);
        if (block.textList() && !block.next().textList())
            fmt.setBottomMargin(10);
        if (table && table->rows() > 1) {
            const auto cell = table->cellAt(block.position());
            if (cell.row() == 0)
                fmt.setAlignment(table->cellAt(1, cell.column()).firstCursorPosition().blockFormat().alignment());
        }
        if (code) {
            ++codeLine;
            fmt.setNonBreakableLines(false);
        }
        if (quote) {
            fmt.setLeftMargin(16);
            fmt.setRightMargin(14);
        }
        cursor.setBlockFormat(fmt);
        if (table && table->firstPosition() == block.position()) {
            auto tf = table->format();
            tf.setBorder(1);
            tf.setBorderBrush(surface);
            tf.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            tf.setCellPadding(7);
            tf.setCellSpacing(0);
            tf.setWidth(QTextLength(QTextLength::PercentageLength, 100));
            table->setFormat(tf);
        }
        // Editing can merge adjacent fragments and invalidate the iterator.
        QList<Run> runs;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto part = it.fragment();
            auto style = part.charFormat();
            if (quote && !code) {
                auto ink = colors.value("foreground").value<QColor>();
                ink.setAlphaF(0.84);
                style.setForeground(ink);
            }
            if (table && table->cellAt(block.position()).row() == 0)
                style.setFontWeight(QFont::Bold);
            if (style.isAnchor()) {
                const auto href = style.anchorHref();
                if (webUrl(QUrl(href)) || href.startsWith('#') || href.startsWith("mailto:", Qt::CaseInsensitive)) {
                    decorateLink(style, link);
                } else {
                    style.setAnchor(false);
                    style.setAnchorHref({});
                    style.clearForeground();
                    style.setFontUnderline(false);
                }
            } else if (!code && style.fontFixedPitch()) {
                style.setBackground(surface);
            } else if (!code && !style.isImageFormat()) {
                bareLinks(runs, part, style, link);
            }
            if (style.isImageFormat() || style != part.charFormat())
                runs.append({part.position(), part.position() + part.length(), style});
        }
        for (auto it = runs.crbegin(); it != runs.crend(); ++it) {
            cursor.setPosition(it->start);
            cursor.setPosition(it->end, QTextCursor::KeepAnchor);
            if (!it->style.isImageFormat()) {
                cursor.setCharFormat(it->style);
                continue;
            }
            auto image = it->style.toImageFormat();
            auto bitmap = m_assets.images.value(image.name());
            const auto formula = m_assets.formulas.value(image.name());
            if (bitmap.isNull() && !formula.isEmpty()) {
                cursor.insertText(formula, QTextCharFormat());
                continue;
            }
            if (bitmap.isNull()) {
                auto alt = image.stringProperty(QTextFormat::ImageAltText);
                if (alt == QChar(0xe001)) alt = image.name();
                cursor.insertText("[" + alt + "]", QTextCharFormat());
                continue;
            }
            if (!formula.isEmpty()) {
                const auto key = bitmap.cacheKey();
                if (!tinted.contains(key)) {
                    QPainter tint(&bitmap);
                    tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
                    tint.fillRect(bitmap.rect(), colors.value("foreground").value<QColor>());
                    tint.end();
                    tinted.insert(key, bitmap);
                } else {
                    bitmap = tinted.value(key);
                }
                const bool display = formula.startsWith("$$");
                const int size = qMax(12, doc->defaultFont().pixelSize());
                image.setWidth(bitmap.width() * size * (display ? 1.23 : 1.06) / 40.0);
                image.setVerticalAlignment(QTextCharFormat::AlignMiddle);
                image.setProperty(QTextFormat::ImageAltText, formula);
                if (display && block.length() == 2)
                    fmt.setAlignment(Qt::AlignHCenter | Qt::AlignAbsolute);
                if (display) fmt.setLineHeight(100, QTextBlockFormat::ProportionalHeight);
            } else {
                fmt.setLineHeight(100, QTextBlockFormat::ProportionalHeight);
                if (bitmap.devicePixelRatio() != 1)
                    image.setWidth(bitmap.deviceIndependentSize().width());
            }
            cursor.setBlockFormat(fmt);
            cursor.setCharFormat(previewFormat(doc, bitmap, image));
        }
    }
    QTextFrameFormat frame;
    frame.setBackground(surface);
    frame.setPadding(12);
    frame.setWidth(QTextLength(QTextLength::PercentageLength, 100));
    for (auto it = fences.crbegin(); it != fences.crend(); ++it) {
        cursor.setPosition(it->start);
        cursor.setPosition(it->end, QTextCursor::KeepAnchor);
        frame.setProperty(QTextFormat::BlockCodeLanguage, it->language);
        frame.clearProperty(QTextFormat::UserProperty);
        auto bitmap = m_assets.drawings.value(it->line);
        if (!bitmap.isNull() && (it->language == "mermaid" || it->language == "svg")) {
            frame.setProperty(QTextFormat::UserProperty, cursor.selectedText());
            if (it->language == "mermaid") {
                const bool dark = surface.lightness() < 128;
                if (dark) bitmap.invertPixels();
                QPainter blend(&bitmap);
                blend.setCompositionMode(dark ? QPainter::CompositionMode_Screen : QPainter::CompositionMode_Multiply);
                blend.fillRect(bitmap.rect(), surface);
            }
            auto image = previewFormat(doc, bitmap);
            image.setWidth(bitmap.width() / 2.0);
            image.setMaximumWidth(QTextLength(QTextLength::PercentageLength, 91));
            cursor.insertImage(image);
            cursor.setPosition(it->start);
            cursor.setPosition(it->start + 1, QTextCursor::KeepAnchor);
        } else {
            highlightCode(doc, it->start, it->end, it->language, colors);
        }
        auto *box = cursor.insertFrame(frame);
        if (frame.hasProperty(QTextFormat::UserProperty)) {
            QTextBlockFormat center;
            center.setAlignment(Qt::AlignHCenter | Qt::AlignAbsolute);
            box->firstCursorPosition().setBlockFormat(center);
        }
        QTextBlockFormat edge;
        edge.setLineHeight(36, QTextBlockFormat::FixedHeight);
        cursor.setPosition(box->firstPosition() - 1);
        cursor.setBlockFormat(edge);
        edge.setLineHeight(8, QTextBlockFormat::FixedHeight);
        cursor.setPosition(box->lastPosition() + 1);
        cursor.setBlockFormat(edge);
    }
    doc->setLayoutEnabled(true);
    cursor.endEditBlock();
    indexDocument(doc);
}
