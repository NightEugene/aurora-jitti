#include "audioinputcontroller.h"
#include <QCoreApplication>
#include "persistentsettings.h"
#include <QDebug>
#include <QFileInfo>
#include <QDBusPendingCallWatcher>
#include <QDBusArgument>
#include <QDBusVariant>
#include <QDBusObjectPath>
#include <algorithm>

namespace {
void release(pa_operation *operation) { if (operation) pa_operation_unref(operation); }
QString portName(const QString &port, const QString &description)
{
    if (port == QStringLiteral("input-builtin_mic")) return QObject::tr("Встроенный микрофон");
    if (port.contains(QStringLiteral("wired_headset"))) return QObject::tr("Микрофон проводной гарнитуры");
    if (port.contains(QStringLiteral("bluetooth")) || port.contains(QStringLiteral("sco_headset"))) return QObject::tr("Микрофон Bluetooth-гарнитуры");
    return description;
}
}
AudioInputController::AudioInputController(QObject *parent) : QObject(parent)
{
    m_selected = PersistentSettings().value(QStringLiteral("microphoneSource")).toString();
    m_inputs << QVariantMap{{"id", ""}, {"name", tr("Автоматически")}};
    m_loop = pa_mainloop_new();
    auto *properties = pa_proplist_new();
    pa_proplist_sets(properties, PA_PROP_APPLICATION_ID, "ru.nighteugene.jitti");
    m_context = pa_context_new_with_proplist(pa_mainloop_get_api(m_loop), "jitti", properties);
    pa_proplist_free(properties);
    pa_context_set_state_callback(m_context, stateChanged, this);
    const int connected = pa_context_connect(m_context, nullptr, PA_CONTEXT_NOFLAGS, nullptr);
    qWarning() << "Jitsi microphone: Pulse connection requested" << connected;
    connect(&m_pump, &QTimer::timeout, this, [this]() {
        for (int i = 0; i < 32 && pa_mainloop_iterate(m_loop, 0, nullptr) > 0; ++i) {}
    });
    m_pump.start(20);
    connect(&m_refresh, &QTimer::timeout, this, &AudioInputController::refresh);
    m_refresh.start(3000);
}
AudioInputController::~AudioInputController()
{
    for (int i = 0; i < 32; ++i) pa_mainloop_iterate(m_loop, 0, nullptr);
    m_pump.stop(); m_refresh.stop();
    pa_context_set_state_callback(m_context, nullptr, nullptr);
    pa_context_set_subscribe_callback(m_context, nullptr, nullptr);
    pa_context_disconnect(m_context);
    pa_context_unref(m_context);
    pa_mainloop_free(m_loop);
    QDBusConnection::disconnectFromPeer(QStringLiteral("jitsi-pulse-devices"));
}
int AudioInputController::currentIndex() const
{
    for (int i = 0; i < m_inputs.size(); ++i)
        if (m_inputs[i].toMap().value("id").toString() == m_selected) return i;
    return 0;
}
void AudioInputController::select(int index)
{
    if (index < 0 || index >= m_inputs.size()) return;
    const auto selected = m_inputs[index].toMap().value("id").toString();
    const auto input = m_inputs[index].toMap();
    if (input.value("port").toString().contains("bluetooth")
        && (m_bluetoothCard.isEmpty() || m_bluetoothProfile != m_bluetoothCallProfile)) {
        emit error(tr("Микрофон Bluetooth недоступен в текущем режиме гарнитуры. Выберите встроенный микрофон."));
        return;
    }
    if (selected == m_selected) return;
    if (m_selected.isEmpty()) { m_originalSources.clear(); m_originalPorts = m_activePorts; }
    m_restoreAutomatic = selected.isEmpty();
    m_selected = selected;
    PersistentSettings().setValue(QStringLiteral("microphoneSource"), m_selected);
    emit inputsChanged();
    queryStreams();
}
void AudioInputController::stateChanged(pa_context *context, void *data)
{
    auto *self = static_cast<AudioInputController *>(data);
    qWarning() << "Jitsi microphone: Pulse state" << pa_context_get_state(context);
    if (pa_context_get_state(context) == PA_CONTEXT_READY) {
        pa_context_set_subscribe_callback(context, subscribed, self);
        release(pa_context_subscribe(context, static_cast<pa_subscription_mask_t>(PA_SUBSCRIPTION_MASK_SOURCE | PA_SUBSCRIPTION_MASK_SOURCE_OUTPUT | PA_SUBSCRIPTION_MASK_CARD), nullptr, nullptr));
        self->refresh();
    } else if (pa_context_get_state(context) == PA_CONTEXT_FAILED) {
        qWarning() << "Jitsi microphone: Pulse connection failed" << pa_strerror(pa_context_errno(context));
    }
}
void AudioInputController::subscribed(pa_context *, pa_subscription_event_type_t event, uint32_t index, void *data)
{
    auto *self = static_cast<AudioInputController *>(data);
    if ((event & PA_SUBSCRIPTION_EVENT_FACILITY_MASK) == PA_SUBSCRIPTION_EVENT_SOURCE
        || (event & PA_SUBSCRIPTION_EVENT_FACILITY_MASK) == PA_SUBSCRIPTION_EVENT_CARD) self->refresh();
    else {
        if ((event & PA_SUBSCRIPTION_EVENT_TYPE_MASK) == PA_SUBSCRIPTION_EVENT_REMOVE) self->m_originalSources.remove(index);
        self->queryStreams();
    }
}
void AudioInputController::refresh()
{
    if (pa_context_get_state(m_context) != PA_CONTEXT_READY || m_queryBusy) return;
    m_queryBusy = true;
    m_pending = {QVariantMap{{"id", ""}, {"name", tr("Автоматически")}}};
    m_activePorts.clear(); m_sourceIndices.clear();
    auto *operation = pa_context_get_source_info_list(m_context, sourceInfo, this);
    if (!operation) m_queryBusy = false;
    release(operation);
}
void AudioInputController::sourceInfo(pa_context *, const pa_source_info *info, int end, void *data)
{
    auto *self = static_cast<AudioInputController *>(data);
    if (end) {
        if (end < 0) { self->m_queryBusy = false; return; }
        self->m_bluetoothCard.clear();
        self->m_bluetoothProfile.clear();
        self->m_bluetoothCallProfile.clear();
        auto *operation = pa_context_get_card_info_list(self->m_context, cardInfo, self);
        if (!operation) self->discoverPeer();
        release(operation);
        return;
    }
    if (!info || info->monitor_of_sink != PA_INVALID_INDEX) return;
    const auto source = QString::fromUtf8(info->name);
    if (source == QStringLiteral("source.null")) return;
    self->m_sourceIndices[source] = info->index;
    const QString activePort = info->active_port ? QString::fromUtf8(info->active_port->name) : QString();
    self->m_activePorts[source] = activePort;
    if (!self->m_originalPorts.contains(source)) self->m_originalPorts[source] = activePort;
    const auto description = QString::fromUtf8(info->description ? info->description : info->name);
    auto add = [&](const QString &port, const QString &name) {
        self->m_pending << QVariantMap{{"id", source + '\n' + port}, {"name", name}, {"source", source}, {"port", port}};

    };
    if (!info->n_ports) add({}, description);
    else for (uint32_t i = 0; i < info->n_ports; ++i) {
        const auto *port = info->ports[i];
        if (port->available == PA_PORT_AVAILABLE_NO) continue;
        add(QString::fromUtf8(port->name), portName(QString::fromUtf8(port->name), QString::fromUtf8(port->description)));
    }
}
void AudioInputController::queryStreams()
{
    if (pa_context_get_state(m_context) == PA_CONTEXT_READY && !m_queryBusy)
        release(pa_context_get_source_output_info_list(m_context, streamInfo, this));
}
void AudioInputController::streamInfo(pa_context *, const pa_source_output_info *info, int end, void *data)
{
    auto *self = static_cast<AudioInputController *>(data);
    if (end) { if (end > 0) self->m_restoreAutomatic = false; return; }
    if (!info || !self->m_conferenceActive || self->m_queryBusy) return;
    const char *pid = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_PROCESS_ID);
    const char *name = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_NAME);
    if (!pid || QString::fromUtf8(pid).toLongLong() != QCoreApplication::applicationPid()
            || !name || QString::fromUtf8(name) != QStringLiteral("WEBRTC VoiceEngine")) return;
    if (!self->m_originalSources.contains(info->index)) self->m_originalSources[info->index] = info->source;
    auto selected = self->m_inputs.value(self->currentIndex()).toMap();
    const bool automaticBluetooth = self->m_selected.isEmpty() && !self->m_bluetoothCard.isEmpty()
        && self->m_bluetoothProfile == self->m_bluetoothCallProfile;
    if (automaticBluetooth) {
        for (const auto &input : self->m_inputs) {
            const auto candidate = input.toMap();
            if (candidate.value("source").toString().startsWith("bluez_source.")
                || candidate.value("port").toString().contains("bluetooth")) {
                selected = candidate;
                if (candidate.value("source").toString().startsWith("bluez_source.")) break;
            }
        }
    }
    const bool bluetooth = selected.value("source").toString().startsWith("bluez_source.")
        || selected.value("port").toString().contains("bluetooth");
    // Let Aurora manage the global Bluetooth profile and audio route.
    if (bluetooth && self->m_bluetoothProfile != self->m_bluetoothCallProfile) return;
    if (!self->m_selected.isEmpty() && selected.value("id").toString() != self->m_selected) return;
    if (self->m_selected.isEmpty() && !automaticBluetooth) {
        if (!self->m_restoreAutomatic) return;
        const auto original = self->m_originalSources.value(info->index);
        if (original != info->source)
            self->moveStream(info->index, original);
        for (auto it = self->m_originalPorts.cbegin(); it != self->m_originalPorts.cend(); ++it)
            if (!it.value().isEmpty() && self->m_activePorts.value(it.key()) != it.value())
                self->setPort(it.key(), it.value());
        return;
    }
    const auto source = selected.value("source").toString();
    const auto port = selected.value("port").toString();
    if (!port.isEmpty() && self->m_activePorts.value(source) != port)
        self->setPort(source, port);
    if (self->m_sourceIndices.contains(source) && info->source != self->m_sourceIndices.value(source))
        self->moveStream(info->index, self->m_sourceIndices.value(source));
}
void AudioInputController::operationDone(pa_context *context, int success, void *data)
{
    if (success) qWarning() << "Jitsi microphone: routing applied";
    else {
        qWarning() << "Jitsi microphone: routing failed" << pa_strerror(pa_context_errno(context));
        emit static_cast<AudioInputController *>(data)->error(QObject::tr("Не удалось переключить микрофон: %1").arg(QString::fromUtf8(pa_strerror(pa_context_errno(context)))));
    }
}

void AudioInputController::peerCall(const QString &path, const QString &interface, const QString &method,
                                  const QVariantList &arguments, const std::function<void(const QDBusMessage &)> &done)
{
    auto message = QDBusMessage::createMethodCall(QString(), path, interface, method);
    message.setArguments(arguments);
    auto *watcher = new QDBusPendingCallWatcher(m_peer.asyncCall(message, 2000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, done]() {
        const auto reply = watcher->reply(); watcher->deleteLater(); done(reply);
    });
}
void AudioInputController::discoverPeer()
{
    if (m_peer.isConnected()) { discoverSources(); return; }
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.pulseaudio.Server"),
        QStringLiteral("/org/pulseaudio/server_lookup1"), QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    message.setArguments({QStringLiteral("org.PulseAudio.ServerLookup1"), QStringLiteral("Address")});
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, 2000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher]() {
        const auto reply = watcher->reply(); watcher->deleteLater();
        if (reply.type() != QDBusMessage::ErrorMessage && !reply.arguments().isEmpty()) {
            const QString address = qdbus_cast<QDBusVariant>(reply.arguments().first()).variant().toString();
            m_peer = QDBusConnection::connectToPeer(address, QStringLiteral("jitsi-pulse-devices"));
        }
        if (!m_peer.isConnected()) {
            // The session bus lookup can be filtered in Sailjail. The peer
            // socket lives alongside the connected local native Pulse socket.
            QString server = QString::fromUtf8(pa_context_get_server(m_context));
            if (server.startsWith(QStringLiteral("unix:"))) server.remove(0, 5);
            if (server.startsWith('/')) {
                const QString address = QStringLiteral("unix:path=%1/dbus-socket").arg(QFileInfo(server).absolutePath());
                QDBusConnection::disconnectFromPeer(QStringLiteral("jitsi-pulse-devices"));
                m_peer = QDBusConnection::connectToPeer(address, QStringLiteral("jitsi-pulse-devices"));
            }
        }
        if (m_peer.isConnected()) discoverSources();
        else {
            if (!m_peerWarning) qWarning() << "Jitsi microphone: peer unavailable" << reply.errorMessage() << m_peer.lastError().message();
            m_peerWarning = true; m_pendingQueries = 1; discoveryFinished();
        }
    });
}
void AudioInputController::discoverSources()
{
    m_pendingQueries = 1;
    m_devicePaths.clear(); m_portPaths.clear();
    peerCall(QStringLiteral("/org/pulseaudio/core1"), QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"),
             {QStringLiteral("org.PulseAudio.Core1"), QStringLiteral("Sources")}, [this](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage) {
            if (!m_peerWarning) qWarning() << "Jitsi microphone: device discovery failed" << reply.errorMessage();
            m_peerWarning = true; discoveryFinished(); return;
        }
        const auto paths = qdbus_cast<QList<QDBusObjectPath>>(qdbus_cast<QDBusVariant>(reply.arguments().value(0)).variant());
        for (const auto &path : paths) {
            ++m_pendingQueries;
            peerCall(path.path(), QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("GetAll"),
                     {QStringLiteral("org.PulseAudio.Core1.Device")}, [this, path](const QDBusMessage &deviceReply) {
                if (deviceReply.type() == QDBusMessage::ErrorMessage) { discoveryFinished(); return; }
                const auto device = qdbus_cast<QVariantMap>(deviceReply.arguments().value(0));
                const auto properties = qdbus_cast<QMap<QString, QByteArray>>(device.value("PropertyList"));
                const QString source = device.value("Name").toString();
                if (source == QStringLiteral("source.null") || source.endsWith(QStringLiteral(".monitor")) || properties.value("device.class") == QByteArray("monitor\0", 8)) { discoveryFinished(); return; }
                m_devicePaths[source] = path.path(); m_sourceIndices[source] = device.value("Index").toUInt();
                const auto active = qdbus_cast<QDBusObjectPath>(device.value("ActivePort")).path();
                const auto ports = qdbus_cast<QList<QDBusObjectPath>>(device.value("Ports"));
                auto add = [this, source](const QString &port, const QString &name) {
                    const QString id = source + '\n' + port;
                    for (const auto &input : m_pending) if (input.toMap().value("id").toString() == id) return;
                    m_pending << QVariantMap{{"id", id}, {"name", name}, {"source", source}, {"port", port}};
                };
                if (ports.isEmpty()) add({}, QString::fromUtf8(properties.value("device.description").constData()));
                for (const auto &portPath : ports) {
                    ++m_pendingQueries;
                    peerCall(portPath.path(), QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("GetAll"),
                             {QStringLiteral("org.PulseAudio.Core1.DevicePort")}, [this, source, active, portPath, add](const QDBusMessage &portReply) {
                        if (portReply.type() != QDBusMessage::ErrorMessage) {
                            const auto port = qdbus_cast<QVariantMap>(portReply.arguments().value(0));
                            const QString name = port.value("Name").toString();
                            if (portPath.path() == active) {
                                m_activePorts[source] = name;
                                if (!m_originalPorts.contains(source)) m_originalPorts[source] = name;
                            }
                            const bool isMicrophone = name.contains("mic") || name.contains("headset") || name.contains("bluetooth");
                            if (port.value("Available").toUInt() != PA_PORT_AVAILABLE_NO && isMicrophone) {
                                m_portPaths[source + '\n' + name] = portPath.path();
                                add(name, portName(name, port.value("Description").toString()));
                            }
                        }
                        discoveryFinished();
                    });
                }
                discoveryFinished();
            });
        }
        discoveryFinished();
    });
}
void AudioInputController::discoveryFinished()
{
    if (--m_pendingQueries > 0) return;
    m_queryBusy = false;
    std::stable_sort(m_pending.begin()+1, m_pending.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("id").toString() < b.toMap().value("id").toString();
    });
    if (m_inputs != m_pending) { m_inputs = m_pending; qWarning() << "Jitsi microphone: inputs" << m_inputs; emit inputsChanged(); }
    queryStreams();
}
void AudioInputController::setPort(const QString &source, const QString &port)
{
    if (!m_peer.isConnected()) {
        release(pa_context_set_source_port_by_name(m_context, source.toUtf8().constData(), port.toUtf8().constData(), operationDone, this)); return;
    }
    const QString path = m_portPaths.value(source + '\n' + port);
    if (path.isEmpty()) return;
    peerCall(m_devicePaths.value(source), QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Set"),
             {QStringLiteral("org.PulseAudio.Core1.Device"), QStringLiteral("ActivePort"), QVariant::fromValue(QDBusVariant(QVariant::fromValue(QDBusObjectPath(path))))},
             [this, source, port](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage) emit error(tr("Не удалось переключить микрофон: %1").arg(reply.errorMessage()));
        else { m_activePorts[source] = port; qWarning() << "Jitsi microphone: active port" << source << port; }
    });
}
void AudioInputController::moveStream(quint32 stream, quint32 source)
{
    QString path;
    for (auto it = m_sourceIndices.cbegin(); it != m_sourceIndices.cend(); ++it)
        if (it.value() == source) { path = m_devicePaths.value(it.key()); break; }
    if (path.isEmpty() || !m_peer.isConnected()) {
        release(pa_context_move_source_output_by_index(m_context, stream, source, operationDone, this)); return;
    }
    peerCall(QStringLiteral("/org/pulseaudio/core1/record_stream%1").arg(stream), QStringLiteral("org.PulseAudio.Core1.Stream"), QStringLiteral("Move"),
             {QVariant::fromValue(QDBusObjectPath(path))}, [this](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage) emit error(tr("Не удалось выбрать источник микрофона: %1").arg(reply.errorMessage()));
        else qWarning() << "Jitsi microphone: recording stream moved";
    });
}

void AudioInputController::cardInfo(pa_context *, const pa_card_info *info, int end, void *data)
{
    auto *self = static_cast<AudioInputController *>(data);
    if (end) { self->discoverPeer(); return; }
    if (!info || !info->name || !QString::fromUtf8(info->name).startsWith("bluez_card.")) return;
    if (!self->m_bluetoothCard.isEmpty()) return;
    QString callProfile;
    for (uint32_t i = 0; i < info->n_profiles; ++i) {
        const auto *profile = info->profiles2 ? info->profiles2[i] : nullptr;
        if (!profile || !profile->available) continue;
        const QString name = QString::fromUtf8(profile->name);
        if (name == "handsfree_head_unit" || name == "headset_head_unit" || name == "headset_head_unit_msbc") {
            callProfile = name;
            break;
        }
    }
    if (callProfile.isEmpty()) return;
    self->m_bluetoothCard = QString::fromUtf8(info->name);
    self->m_bluetoothCallProfile = callProfile;
    self->m_bluetoothProfile = info->active_profile ? QString::fromUtf8(info->active_profile->name) : QString();
}
void AudioInputController::setConferenceActive(bool active)
{
    m_conferenceActive = active;
    if (active) queryStreams();
}
