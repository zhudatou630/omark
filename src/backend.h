#pragma once

#include <QFileSystemWatcher>
#include <QImage>
#include <QObject>
#include <QTimer>
#include <QQuickImageProvider>
#include <QQuickTextDocument>
#include <QTextImageFormat>
#include <QUrl>

#include <QPointer>
#include "filepicker.h"
#include "sourcefile.h"
#include "sourcemap.h"
#include "sourceedit.h"
#include "markdownassets.h"

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString frontmatter READ frontmatter NOTIFY previewChanged)
    Q_PROPERTY(bool hasMath READ hasMath NOTIFY previewChanged)
    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    Q_PROPERTY(QString path READ path NOTIFY nameChanged)
    Q_PROPERTY(bool markdown READ markdown NOTIFY previewChanged)
    Q_PROPERTY(bool largeMarkdown READ largeMarkdown NOTIFY previewChanged)
    Q_PROPERTY(QString diskNotice READ diskNotice NOTIFY diskNoticeChanged)
    Q_PROPERTY(bool modified READ modified NOTIFY modifiedChanged)
    Q_PROPERTY(bool empty READ empty NOTIFY previewChanged)
    Q_PROPERTY(bool longLines READ longLines NOTIFY previewChanged)
    Q_PROPERTY(QVariantList outline READ outline NOTIFY indexed)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    explicit Backend(FilePicker &picker);
    QString frontmatter() const { return m_assets.frontmatter; }
    bool hasMath() const { return !m_assets.formulas.isEmpty(); }
    QString name() const { return m_name; }
    QString path() const { return m_file.path; }
    bool markdown() const;
    bool largeMarkdown() const;
    bool longLines() const { return m_longLines; }
    QString diskNotice() const { return m_diskNotice; }
    bool empty() const { return m_source.isEmpty(); }
    QString source() const { return m_source; }
    QImage preview(int index) const { return m_previews.value(index); }
    const QVariantList &outline() const { return m_outline; }
    QVariantList codeBlocks() const;
    bool busy() const { return m_busy || m_picking; }

    Q_INVOKABLE void choose(const QString &folder = {});
    Q_INVOKABLE void chooseFolder();
    Q_INVOKABLE void open(const QUrl &url, bool discard = false);
    Q_INVOKABLE void openPath(const QString &path) { open(QUrl::fromLocalFile(path)); }
    // Input method preedit lives outside the document; reloading would cancel it.
    Q_INVOKABLE void setComposing(bool composing) { m_composing = composing; }
    Q_INVOKABLE void newFile();
    Q_INVOKABLE void save(bool saveAs);
    Q_INVOKABLE QString editorText() const;
    Q_INVOKABLE bool attachEditor(QQuickTextDocument *target, const QVariantMap &colors,
                                  bool live = false, QColor surface = {}, QColor link = {});
    Q_INVOKABLE void recolor(const QVariantMap &colors, QColor surface = {}, QColor link = {});
    Q_INVOKABLE void setEditorLive(bool live);
    Q_INVOKABLE bool setEditorActiveBlock(int position);
    Q_INVOKABLE QVariantMap editorOverlays(QQuickTextDocument *target, qreal top, qreal bottom) const;
    Q_INVOKABLE QString cursorLocation(int position) const;
    Q_INVOKABLE QPoint editKey(int position, int start, int end, int key, int modifiers);
    Q_INVOKABLE int mapPosition(QQuickTextDocument *body, int pos, bool toSource);
    Q_INVOKABLE void preparePreview();
    Q_INVOKABLE QVariantMap anchor(QQuickTextDocument *target, int pos) const;
    Q_INVOKABLE int locate(QQuickTextDocument *target, const QVariantMap &anchor) const;
    bool modified() const;
    Q_INVOKABLE int headingPosition(const QString &fragment) const;
    Q_INVOKABLE QList<int> matches(QQuickTextDocument *target, const QString &query) const;
    Q_INVOKABLE void copyCode(QQuickTextDocument *target, int position) const;
    // Quote bars, code boxes and code headers between top and bottom, in the document's coordinates.
    Q_INVOKABLE QVariantMap overlays(QQuickTextDocument *target, qreal top, qreal bottom);
    // Snaps [top, bottom] (in the TextEdit's coordinates) onto non-empty blocks so Qt's
    // renderedRegion always covers the clip band and stops rebuilding on every scroll frame.
    Q_INVOKABLE QPointF snapBand(QQuickTextDocument *target, qreal top, qreal bottom) const;
    Q_INVOKABLE void render(QQuickTextDocument *target, bool raw, QColor surface, QColor link, const QVariantMap &colors);

signals:
    void loaded();
    void aboutToReplace();
    void aboutToReload();
    void reloaded();
    void diskNoticeChanged();
    void folderSelected(const QString &path);
    void nameChanged();
    void modifiedChanged();
    void confirmOpen(const QUrl &url);
    // The file chooser picked a file; the window decides which tab opens it.
    void openRequested(const QUrl &url);
    void saved();
    void canceled();
    void previewReady(bool changed);
    void previewChanged();
    void indexed();
    void busyChanged();
    void failed(const QString &reason);

private:
    struct TextRange { int start, end; };
    struct CodeRange { int start, end; QString language, drawingSource; };
    struct Span { qreal top, bottom; };
    void indexDocument(QTextDocument *doc);
    QTextImageFormat previewFormat(QTextDocument *doc, const QImage &image, QTextImageFormat format = {});
    void setPicking(bool picking);
    void writeFile(const QString &path);
    void resetEditor();
    QString syntax() const;
    void adopt(const QString &path, const QByteArray &bytes, const QString &source, const MarkdownAssets &assets);
    void watch();
    void checkDisk();
    void setDiskNotice(const QString &notice);
    SourceFile m_file;
    QFileSystemWatcher m_watcher;
    QTimer m_settle;
    int m_generation = 0;
    bool m_composing = false;
    QString m_diskNotice;
    SourceMap m_map;
    bool m_mapped = false;
    bool m_large = false;
    bool m_picking = false;
    QString m_previewPath;
    QPointer<SourceEdit> m_editor;
    bool m_editorLive = false;
    MarkdownAssets m_assets;
    QList<QImage> m_previews;
    QHash<QString, int> m_anchors;
    QVariantList m_outline;
    QList<TextRange> m_quotes;
    QList<CodeRange> m_codeRanges;
    QList<Span> m_quoteSpans;
    QList<Span> m_codeSpans;
    QSizeF m_spanSize; // The layout the spans belong to.
    bool m_longLines = false;
    FilePicker &m_picker;
    QString m_name;
    QString m_source;
    bool m_busy = false;
};

class PreviewProvider : public QQuickImageProvider {
public:
    explicit PreviewProvider(Backend &backend) : QQuickImageProvider(Image), m_backend(backend) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &) override {
        const auto image = m_backend.preview(id.toInt());
        if (size) *size = image.size();
        return image;
    }
private:
    Backend &m_backend;
};
