#pragma once
#include "filepicker.h"
#include <QDBusContext>
#include <QVariantMap>

class QDBusPendingCallWatcher;

class PortalFilePicker : public FilePicker, protected QDBusContext {
    Q_OBJECT
public:
    ~PortalFilePicker() override;
    void openFile(const QString &folder = {}) override;
    void chooseFolder() override;
    void saveFile(const QString &name) override;
private slots:
    void handleResponse(uint response, const QVariantMap &results);
private:
    void clearPending();
    enum Mode { Open, Save, Folder };
    void startRequest(Mode mode, const QString &title, QVariantMap options);
    Mode m_mode = Open;
    QString m_pendingPath;
    QDBusPendingCallWatcher *m_watcher = nullptr;
};
