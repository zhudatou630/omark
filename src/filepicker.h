#pragma once
#include <QObject>
#include <QUrl>

class FilePicker : public QObject {
    Q_OBJECT
public:
    virtual void openFile(const QString &folder = {}) = 0;
    virtual void chooseFolder() { emit failed(); }
    virtual void saveFile(const QString &name) { Q_UNUSED(name); emit failed(); }
signals:
    void openSelected(const QUrl &url);
    void folderSelected(const QString &path);
    void saveSelected(const QUrl &url);
    void failed();
    void canceled();
};
