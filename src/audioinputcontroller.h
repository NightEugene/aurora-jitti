#pragma once
#include <QObject>
#include <QVariantList>
#include <QMap>
#include <QTimer>
#include <QDBusConnection>
#include <QDBusMessage>
#include <functional>
#include <pulse/pulseaudio.h>

// Routes only this process's WebRTC recording streams, without changing
// the system default source or moving other applications' streams.
class AudioInputController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList inputs READ inputs NOTIFY inputsChanged)
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY inputsChanged)
public:
    explicit AudioInputController(QObject *parent = nullptr);
    ~AudioInputController() override;
    QVariantList inputs() const { return m_inputs; }
    int currentIndex() const;
    Q_INVOKABLE void select(int index);
    Q_INVOKABLE void refresh();
    void setConferenceActive(bool active);
signals:
    void inputsChanged();
    void error(const QString &message);
private:
    void queryStreams();
    static void cardInfo(pa_context *, const pa_card_info *, int, void *);
    void discoverPeer();
    void discoverSources();
    void discoveryFinished();
    void peerCall(const QString &path, const QString &interface, const QString &method,
                  const QVariantList &arguments, const std::function<void(const QDBusMessage &)> &done);
    void setPort(const QString &source, const QString &port);
    void moveStream(quint32 stream, quint32 source);
    QDBusConnection m_peer{QStringLiteral("jitsi-pulse-devices")};
    int m_pendingQueries = 0;
    QMap<QString, QString> m_devicePaths, m_portPaths;
    bool m_peerWarning = false;
    static void stateChanged(pa_context *, void *);
    static void sourceInfo(pa_context *, const pa_source_info *, int, void *);
    static void streamInfo(pa_context *, const pa_source_output_info *, int, void *);
    static void subscribed(pa_context *, pa_subscription_event_type_t, uint32_t, void *);
    static void operationDone(pa_context *, int, void *);
    pa_mainloop *m_loop = nullptr;
    pa_context *m_context = nullptr;
    QTimer m_pump, m_refresh;
    QVariantList m_inputs, m_pending;
    QString m_selected;
    bool m_queryBusy = false;
    bool m_conferenceActive = false;
    QString m_bluetoothCard, m_bluetoothProfile, m_bluetoothCallProfile;
    bool m_restoreAutomatic = false;
    QMap<quint32, quint32> m_originalSources;
    QMap<QString, QString> m_originalPorts;
    QMap<QString, QString> m_activePorts;
    QMap<QString, quint32> m_sourceIndices;
};
