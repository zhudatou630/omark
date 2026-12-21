#pragma once

#include <QObject>
#include <QQmlEngine>
#include <functional>

#include "backend.h"

// Owns one Backend per tab, each with its own "preview-N" image provider.
class Documents : public QObject {
    Q_OBJECT
public:
    // Without a factory every backend gets its own PortalFilePicker; a factory's
    // pickers are not owned and may be shared (backends ignore replies they did not ask for).
    explicit Documents(QQmlEngine &engine, std::function<FilePicker *()> picker = {});

    Q_INVOKABLE Backend *create();
    Q_INVOKABLE void release(Backend *backend);
    // Key for finding an already open file: the resolved local path, empty if not local.
    Q_INVOKABLE QString canonical(const QUrl &url) const;
    Q_INVOKABLE QString canonicalPath(const QString &path) const;
    // QUrl::fromLocalFile keeps '#' and '?' in the path instead of parsing them.
    Q_INVOKABLE QUrl localUrl(const QString &path) const;

private:
    QQmlEngine &m_engine;
    std::function<FilePicker *()> m_picker;
    int m_next = 0;
};
