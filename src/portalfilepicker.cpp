// Adapted from Omacut (MIT, David Heinemeier Hansson).
#include "portalfilepicker.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QRandomGenerator>
#include <QFile>

namespace {
struct PortalFilterRule {
    uint type;
    QString pattern;
};

using PortalFilterRules = QList<PortalFilterRule>;

struct PortalFileFilter {
    QString name;
    PortalFilterRules rules;
};

using PortalFileFilters = QList<PortalFileFilter>;

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFilterRule &rule) {
    argument.beginStructure();
    argument << rule.type << rule.pattern;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFilterRule &rule) {
    argument.beginStructure();
    argument >> rule.type >> rule.pattern;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFileFilter &filter) {
    argument.beginStructure();
    argument << filter.name << filter.rules;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFileFilter &filter) {
    argument.beginStructure();
    argument >> filter.name >> filter.rules;
    argument.endStructure();
    return argument;
}

const QString service = "org.freedesktop.portal.Desktop";
const QString request = "org.freedesktop.portal.Request";
} // namespace

PortalFilePicker::~PortalFilePicker() { clearPending(); }

void PortalFilePicker::clearPending() {
    if (m_watcher) {
        m_watcher->deleteLater();
        m_watcher = nullptr;
    }
    if (m_pendingPath.isEmpty())
        return;
    auto bus = QDBusConnection::sessionBus();
    bus.disconnect(service, m_pendingPath, request, "Response", this, SLOT(handleResponse(uint,QVariantMap)));
    bus.send(QDBusMessage::createMethodCall(service, m_pendingPath, request, "Close"));
    m_pendingPath.clear();
}

void PortalFilePicker::openFile(const QString &folder) {
    QVariantMap options;
    if (!folder.isEmpty()) options.insert("current_folder", QFile::encodeName(folder) + '\0');
    startRequest(Open, tr("Open Markdown"), options);
}

void PortalFilePicker::chooseFolder() {
    startRequest(Folder, tr("Favorite folder"), {{"directory", true}});
}

void PortalFilePicker::saveFile(const QString &name) {
    startRequest(Save, tr("Save Markdown"), {{"current_name", name}});
}

void PortalFilePicker::startRequest(Mode mode, const QString &title, QVariantMap options) {
    clearPending();
    m_mode = mode;
    qDBusRegisterMetaType<PortalFilterRule>();
    qDBusRegisterMetaType<PortalFilterRules>();
    qDBusRegisterMetaType<PortalFileFilter>();
    qDBusRegisterMetaType<PortalFileFilters>();
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed();
        return;
    }
    // Subscribe before calling OpenFile so an immediate response is not lost.
    const QString token = QString("omark_%1").arg(QRandomGenerator::global()->generate());
    const auto sender = bus.baseService().mid(1).replace('.', '_');
    m_pendingPath = "/org/freedesktop/portal/desktop/request/" + sender + '/' + token;
    if (!bus.connect(service, m_pendingPath, request, "Response", this, SLOT(handleResponse(uint,QVariantMap)))) {
        m_pendingPath.clear();
        emit failed();
        return;
    }
    const PortalFileFilters filters{{"Markdown", {{0, "*.[mM][dD]"}, {0, "*.markdown"}}},
                                    {tr("All files"), {{0, "*"}}}};
    auto call = QDBusMessage::createMethodCall(service, "/org/freedesktop/portal/desktop",
                                                "org.freedesktop.portal.FileChooser", mode == Save ? "SaveFile" : "OpenFile");
    options.insert("handle_token", token);
    if (mode != Folder) options.insert("filters", QVariant::fromValue(filters));
    call << QString() << title << options;
    m_watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
    connect(m_watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *watcher) {
        if (watcher != m_watcher)
            return;
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        if (reply.isError() || reply.value().path() != m_pendingPath) {
            clearPending();
            emit failed();
        }
    });
}

void PortalFilePicker::handleResponse(uint response, const QVariantMap &results) {
    if (message().path() != m_pendingPath)
        return;
    clearPending();
    const auto uris = results.value("uris").toStringList();
    if (!response && !uris.isEmpty()) {
        const QUrl url(uris.first());
        if (m_mode == Save) emit saveSelected(url);
        else if (m_mode == Open) emit openSelected(url);
        else if (url.isLocalFile() && url.host().isEmpty()) emit folderSelected(url.toLocalFile());
        else emit failed();
    } else if (response == 1)
        emit canceled();
    else
        emit failed();
}
