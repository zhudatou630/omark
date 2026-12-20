#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QVariantList>
#include <functional>

// Recent files, favorites and reading positions in one small JSON file.
// Every change rereads the file under a lock file, so windows don't overwrite each other.
class Library : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)

public:
    explicit Library(const QString &stateFile = {});
    QVariantList entries() const;

    Q_INVOKABLE void visit(const QString &path);
    Q_INVOKABLE void toggle(const QString &path, bool folder);
    Q_INVOKABLE void forget(const QString &path);
    Q_INVOKABLE void clearRecent();
    Q_INVOKABLE QVariantMap position(const QString &path) const;
    Q_INVOKABLE void remember(const QString &path, const QVariantMap &anchor);
    Q_INVOKABLE void refresh();

signals:
    void changed();
    void failed(const QString &reason);

private:
    QJsonDocument read() const;
    void update(const std::function<bool(QJsonObject &)> &edit);
    void apply(const QJsonObject &state);

    QString m_file;
    QJsonObject m_state;
};
