#include "translator.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>

Translator::Translator(const QString &languageFile, const QString &catalogDirectory, QObject *parent)
    : QTranslator(parent),
      m_languageFile(languageFile.isEmpty() ? QDir::homePath() + "/.config/omarchy/language" : languageFile),
      m_catalogDirectory(catalogDirectory) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Translator::reload);
    reload();
}

QString Translator::language() const {
    QReadLocker locker(&m_lock);
    return m_language;
}

bool Translator::isEmpty() const {
    QReadLocker locker(&m_lock);
    return m_strings.isEmpty();
}

// Unregistered before the catalog and its lock go, since a worker thread can
// still be translating through QCoreApplication while the app shuts down;
// one outliving the application (a test's) has nothing to unregister from.
Translator::~Translator() {
    if (QCoreApplication::instance())
        QCoreApplication::removeTranslator(this);
}

// One registry code on the first line; anything else, or no file, is English.
QString Translator::readLanguage(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return "en";
    const QString code = QString::fromUtf8(file.readLine()).trimmed();
    static const QRegularExpression chinese("^zh(-[A-Za-z]{4})?(-[A-Za-z]{2})?$");
    return chinese.match(code).hasMatch() ? "zh" : "en";
}

QString Translator::translate(const char *, const char *sourceText, const char *, int) const {
    // A null string lets Qt show the English source text.
    QReadLocker locker(&m_lock);
    return m_strings.value(QString::fromUtf8(sourceText));
}

void Translator::reload() {
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    // omarchy-language replaces the file, which drops it from the watch, and a
    // first pick creates it, and maybe its directory; watch the nearest
    // existing directory too and re-arm every time.
    QString directory = QFileInfo(m_languageFile).absolutePath();
    while (!QFileInfo::exists(directory) && directory != "/")
        directory = QFileInfo(directory).absolutePath();
    m_watcher.addPath(directory);
    if (QFileInfo::exists(m_languageFile))
        m_watcher.addPath(m_languageFile);

    // Catalogs are compiled in, so only a different language needs a reload.
    const QString language = readLanguage(m_languageFile);
    if (language == this->language())
        return;

    QHash<QString, QString> strings;
    QFile catalog(m_catalogDirectory + "/" + language + ".json");
    if (catalog.open(QIODevice::ReadOnly)) {
        const auto object = QJsonDocument::fromJson(catalog.readAll()).object();
        for (auto it = object.begin(); it != object.end(); ++it)
            if (!it.value().toString().isEmpty())
                strings.insert(it.key(), it.value().toString());
    }

    {
        QWriteLocker locker(&m_lock);
        m_language = language;
        m_strings = strings;
    }
    QLocale::setDefault(QLocale(language));
    QGuiApplication::setLayoutDirection(Qt::LeftToRight);
    emit changed();
}
