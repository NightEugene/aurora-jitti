#pragma once

#include <QObject>
#include <QSslSocket>
#include <QTimer>
#include <QUrl>

class XmppWebSocket final : public QObject
{
    Q_OBJECT

public:
    explicit XmppWebSocket(QObject *parent = nullptr);

    void open(const QUrl &url, const QByteArray &subprotocol = QByteArray("xmpp"));
    void close();
    void sendTextMessage(const QString &message);
    bool isOpen() const { return m_open; }

signals:
    void opened();
    void textMessageReceived(const QString &message);
    void errorOccurred(const QString &error);
    void closed();

private:
    void sendFrame(quint8 opcode, const QByteArray &payload);
    void readData();
    bool readHandshake();
    bool readFrame();
    void fail(const QString &error);

    QSslSocket m_socket;
    QTimer m_pingTimer;
    QTimer m_pongTimeout;
    QByteArray m_buffer;
    QByteArray m_key;
    QByteArray m_subprotocol;
    QByteArray m_fragment;
    QUrl m_url;
    quint8 m_fragmentOpcode = 0;
    bool m_open = false;
    bool m_handshakeDone = false;
    bool m_closing = false;
};
