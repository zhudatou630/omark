#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QReadWriteLock>
#include <QTimer>
#include <QTranslator>

// Follow Omarchy's language live. Chinese variants share zh.json; otherwise use English.
class Translator : public QTranslator {
    Q_OBJECT
    Q_PROPERTY(QString language READ language NOTIFY changed)

public:
    explicit Translator(const QString &languageFile = {}, const QString &catalogDirectory = ":/i18n",
                        QObject *parent = nullptr);
    ~Translator() override;

    QString language() const;
    bool isEmpty() const override;
    QString translate(const char *context, const char *sourceText, const char *disambiguation = nullptr,
                      int n = -1) const override;

    static QString readLanguage(const QString &path);

signals:
    void changed();

private:
    void reload();

    QString m_languageFile;
    QString m_catalogDirectory;
    // translate() also runs on worker threads (an app's background errors),
    // while a language switch replaces the catalog on the GUI thread.
    mutable QReadWriteLock m_lock;
    QString m_language;
    QHash<QString, QString> m_strings;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
