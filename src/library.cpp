#include "library.h"
#include "sourcefile.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

namespace {
constexpr int RecentLimit = 20;

QString clean(const QString &path) {
    const QString local = path.startsWith("file:") ? QUrl(path).toLocalFile() : path;
    return local.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(local).absoluteFilePath());
}

QString shortened(const QString &path) {
    const QString home = QDir::homePath();
    if (path == home)
        return "~";
    return path.startsWith(home + '/') ? '~' + path.mid(home.size()) : path;
}

int favoriteIndex(const QJsonArray &favorites, const QString &path) {
    for (int i = 0; i < favorites.size(); ++i)
        if (favorites[i]["path"].toString() == path)
            return i;
    return -1;
}

// Positions are kept only for files still listed, so the file stays small.
void prunePositions(QJsonObject &state) {
    const QJsonArray recent = state.value("recent").toArray(), favorites = state.value("favorites").toArray();
    QJsonObject positions = state.value("positions").toObject();
    QHash<QString, bool> favoriteFiles;
    if (!positions.isEmpty()) {
        for (const QJsonValue &fav : favorites)
            favoriteFiles.tryEmplace(fav["path"].toString(), !fav["folder"].toBool());
    }
    for (auto it = positions.begin(); it != positions.end();) {
        const auto path = it.key();
        const bool kept = recent.contains(path) || favoriteFiles.value(path);
        it = kept ? std::next(it) : positions.erase(it);
    }
    state["positions"] = positions;
}

QVariantMap entry(const QString &path, bool folder, bool favorite, bool recent) {
    const QFileInfo info(path);
    return {{"path", path}, {"name", info.fileName()}, {"display", shortened(path)},
            {"parentPath", path == "/" ? QString() : shortened(info.path())},
            {"markdown", !folder && SourceFile::isMarkdown(path)},
            {"folder", folder}, {"favorite", favorite}, {"recent", recent}};
}
} // namespace

Library::Library(const QString &stateFile)
    : m_file(stateFile.isEmpty()
                 ? QStandardPaths::writableLocation(QStandardPaths::StateLocation) + "/library.json"
                 : stateFile),
      m_state(read().object()) {}

QVariantList Library::entries() const {
    const QJsonArray recent = m_state.value("recent").toArray(), favorites = m_state.value("favorites").toArray();
    QVariantList list;
    for (const QJsonValue &f : favorites) {
        const QString path = f["path"].toString();
        list << entry(path, f["folder"].toBool(), true, recent.contains(path));
    }
    for (const auto &r : recent)
        if (favoriteIndex(favorites, r.toString()) < 0)
            list << entry(r.toString(), false, false, true);
    return list;
}

QJsonDocument Library::read() const {
    QFile file(m_file);
    if (!file.exists()) return QJsonDocument(QJsonObject());
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()) : QJsonDocument();
}

void Library::apply(const QJsonObject &state) {
    const bool listed = state.value("recent") != m_state.value("recent") || state.value("favorites") != m_state.value("favorites");
    m_state = state;
    if (listed)
        emit changed();
}

void Library::refresh() {
    const auto doc = read();
    if (doc.isObject()) apply(doc.object());
}

void Library::update(const std::function<bool(QJsonObject &)> &edit) {
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QLockFile lock(m_file + ".lock");
    if (!lock.tryLock(120)) {
        emit failed(tr("Cannot lock the library file"));
        return;
    }
    const auto doc = read();
    if (!doc.isObject()) {
        emit failed(tr("Cannot save the library file"));
        return;
    }
    auto state = doc.object();
    if (!edit(state)) {
        apply(state);
        return;
    }
    prunePositions(state);
    QSaveFile file(m_file);
    const QByteArray data = QJsonDocument(state).toJson(QJsonDocument::Compact);
    const bool saved = file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
    if (saved) apply(state);
    else emit failed(tr("Cannot save the library file"));
}

void Library::visit(const QString &path) {
    const QString p = clean(path);
    if (!QFileInfo(p).isFile())
        return;
    update([&](QJsonObject &state) {
        QJsonArray recent = state.value("recent").toArray();
        if (!recent.isEmpty() && recent.first().toString() == p)
            return false;
        for (int i = recent.size() - 1; i >= 0; --i)
            if (recent[i].toString() == p)
                recent.removeAt(i);
        recent.prepend(p);
        while (recent.size() > RecentLimit)
            recent.removeLast();
        state["recent"] = recent;
        return true;
    });
}

void Library::toggle(const QString &path, bool folder) {
    const QString p = clean(path);
    if (p.isEmpty())
        return;
    update([&](QJsonObject &state) {
        QJsonArray favorites = state.value("favorites").toArray();
        const int i = favoriteIndex(favorites, p);
        if (i >= 0)
            favorites.removeAt(i);
        else
            favorites.prepend(QJsonObject{{"path", p}, {"folder", folder}});
        state["favorites"] = favorites;
        return true;
    });
}

void Library::forget(const QString &path) {
    const QString p = clean(path);
    update([&](QJsonObject &state) {
        QJsonArray recent = state.value("recent").toArray();
        const qsizetype before = recent.size();
        for (int i = recent.size() - 1; i >= 0; --i)
            if (recent[i].toString() == p)
                recent.removeAt(i);
        state["recent"] = recent;
        return recent.size() != before;
    });
}

void Library::clearRecent() {
    update([](QJsonObject &state) {
        if (state.value("recent").toArray().isEmpty())
            return false;
        state["recent"] = QJsonArray();
        return true;
    });
}

QVariantMap Library::position(const QString &path) const {
    return m_state.value("positions")[clean(path)].toObject().toVariantMap();
}

void Library::remember(const QString &path, const QVariantMap &anchor) {
    const QString p = clean(path);
    const QJsonObject value = QJsonObject::fromVariantMap(anchor);
    update([&](QJsonObject &state) {
        QJsonObject positions = state.value("positions").toObject();
        const int fav = favoriteIndex(state.value("favorites").toArray(), p);
        const bool tracked = state.value("recent").toArray().contains(p)
                             || (fav >= 0 && !state.value("favorites")[fav]["folder"].toBool());
        if (!tracked || positions.value(p) == value)
            return false;
        positions[p] = value;
        state["positions"] = positions;
        return true;
    });
}
