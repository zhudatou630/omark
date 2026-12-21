#include "documents.h"

#include <QFileInfo>

#include "portalfilepicker.h"

Documents::Documents(QQmlEngine &engine, std::function<FilePicker *()> picker)
    : m_engine(engine), m_picker(std::move(picker)) {}

Backend *Documents::create() {
    FilePicker *picker = m_picker ? m_picker() : new PortalFilePicker;
    auto *backend = new Backend(*picker);
    if (!m_picker) picker->setParent(backend);
    // The engine tears down the QML pages and image providers before its QObject children.
    backend->setParent(&m_engine);
    backend->setObjectName("preview-" + QString::number(++m_next));
    QQmlEngine::setObjectOwnership(backend, QQmlEngine::CppOwnership);
    m_engine.addImageProvider(backend->objectName(), new PreviewProvider(*backend));
    return backend;
}

void Documents::release(Backend *backend) {
    m_engine.removeImageProvider(backend->objectName());
    // QML may call this from one of the backend's own signal handlers.
    backend->deleteLater();
}

QString Documents::canonical(const QUrl &url) const {
    if (!url.isLocalFile() || !url.host().isEmpty()) return {};
    return canonicalPath(url.toLocalFile());
}

QString Documents::canonicalPath(const QString &path) const {
    if (path.isEmpty()) return {};
    const QFileInfo info(path);
    const QString resolved = info.canonicalFilePath();
    return resolved.isEmpty() ? info.absoluteFilePath() : resolved;
}

QUrl Documents::localUrl(const QString &path) const {
    return path.isEmpty() ? QUrl() : QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath());
}
