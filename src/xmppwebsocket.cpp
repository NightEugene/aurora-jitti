#include "xmppwebsocket.h"

#include <QCryptographicHash>
#include <QUuid>

namespace {
const int kMaximumMessageSize = 4 * 1024 * 1024;
const QByteArray kWebSocketGuid("258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
}

XmppWebSocket::XmppWebSocket(QObject *parent)
    : QObject(parent)
{
    m_pingTimer.setInterval(5000);
    m_pongTimeout.setSingleShot(true);
    m_pongTimeout.setInterval(5000);
    connect(&m_pongTimeout, &QTimer::timeout, this, [this]() {
        fail(QStringLiteral("Сервер не ответил на WebSocket ping: соединение потеряно."));
    });
    connect(&m_pingTimer, &QTimer::timeout, this, [this]() {
        if (m_open && !m_pongTimeout.isActive()) {
            sendFrame(0x9, QByteArray());
            m_pongTimeout.start();
        }
    });
    connect(&m_socket, &QSslSocket::encrypted, this, [this]() {
        const int port = m_url.port(443);
        QByteArray path = m_url.path(QUrl::FullyEncoded).toUtf8();
        if (path.isEmpty())
            path = "/";
        if (m_url.hasQuery())
            path += "?" + m_url.query(QUrl::FullyEncoded).toUtf8();
        QByteArray host = m_url.host().toUtf8();
        if (port != 443)
            host += ":" + QByteArray::number(port);
        const QByteArray request = "GET " + path + " HTTP/1.1\r\n"
                "Host: " + host + "\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Key: " + m_key + "\r\n"
                "Sec-WebSocket-Version: 13\r\n"
                + (m_subprotocol.isEmpty() ? QByteArray() : "Sec-WebSocket-Protocol: " + m_subprotocol + "\r\n") +
                "Origin: https://" + host + "\r\n\r\n";
        m_socket.write(request);
    });
    connect(&m_socket, &QSslSocket::readyRead, this, &XmppWebSocket::readData);
    connect(&m_socket,
            static_cast<void (QAbstractSocket::*)(QAbstractSocket::SocketError)>(&QAbstractSocket::error),
            this, [this](QAbstractSocket::SocketError) {
        if (!m_closing)
            fail(m_socket.errorString());
    });
    connect(&m_socket, &QSslSocket::disconnected, this, [this]() {
        if (!m_closing) {
            m_open = false;
            emit closed();
        }
    });
}

void XmppWebSocket::open(const QUrl &url, const QByteArray &subprotocol)
{
    close();
    m_url = url;
    m_subprotocol = subprotocol;
    m_buffer.clear();
    m_fragment.clear();
    m_fragmentOpcode = 0;
    m_open = false;
    m_handshakeDone = false;
    m_closing = false;
    if (url.scheme() != QStringLiteral("wss") || url.host().isEmpty()) {
        fail(QStringLiteral("Неверный адрес XMPP WebSocket."));
        return;
    }
    m_key = QUuid::createUuid().toRfc4122().toBase64();
    m_socket.connectToHostEncrypted(url.host(), static_cast<quint16>(url.port(443)));
}

void XmppWebSocket::close()
{
    m_pingTimer.stop();
    m_pongTimeout.stop();
    m_closing = true;
    m_open = false;
    m_socket.abort();
}

void XmppWebSocket::sendTextMessage(const QString &message)
{
    if (m_open)
        sendFrame(0x1, message.toUtf8());
}

void XmppWebSocket::sendFrame(quint8 opcode, const QByteArray &payload)
{
    if (m_socket.state() != QAbstractSocket::ConnectedState)
        return;
    QByteArray frame;
    frame.append(static_cast<char>(0x80 | opcode));
    const quint64 length = static_cast<quint64>(payload.size());
    if (length < 126) {
        frame.append(static_cast<char>(0x80 | length));
    } else if (length <= 0xffff) {
        frame.append(static_cast<char>(0x80 | 126));
        frame.append(static_cast<char>((length >> 8) & 0xff));
        frame.append(static_cast<char>(length & 0xff));
    } else {
        frame.append(static_cast<char>(0x80 | 127));
        for (int shift = 56; shift >= 0; shift -= 8)
            frame.append(static_cast<char>((length >> shift) & 0xff));
    }
    const QByteArray mask = QUuid::createUuid().toRfc4122().left(4);
    frame.append(mask);
    for (int i = 0; i < payload.size(); ++i)
        frame.append(static_cast<char>(payload.at(i) ^ mask.at(i % 4)));
    m_socket.write(frame);
}

void XmppWebSocket::readData()
{
    m_buffer += m_socket.readAll();
    if (!m_handshakeDone && !readHandshake())
        return;
    while (m_handshakeDone && readFrame()) {
    }
}

bool XmppWebSocket::readHandshake()
{
    const int end = m_buffer.indexOf("\r\n\r\n");
    if (end < 0) {
        if (m_buffer.size() > 16384)
            fail(QStringLiteral("Слишком длинный ответ WebSocket сервера."));
        return false;
    }
    const QByteArray headers = m_buffer.left(end);
    m_buffer.remove(0, end + 4);
    const QList<QByteArray> lines = headers.split('\n');
    const QByteArray status = lines.value(0).trimmed();
    if (!status.startsWith("HTTP/1.1 101 ")) {
        fail(QStringLiteral("WebSocket сервер отклонил XMPP: %1")
             .arg(QString::fromLatin1(status)));
        return false;
    }
    QByteArray accept;
    QByteArray protocol;
    for (const QByteArray &line : lines) {
        const int colon = line.indexOf(':');
        if (colon < 0)
            continue;
        const QByteArray name = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        if (name == "sec-websocket-accept")
            accept = value;
        else if (name == "sec-websocket-protocol")
            protocol = value;
    }
    const QByteArray expected = QCryptographicHash::hash(m_key + kWebSocketGuid,
                                                         QCryptographicHash::Sha1).toBase64();
    if (accept != expected || protocol != m_subprotocol) {
        fail(QStringLiteral("Сервер не подтвердил XMPP WebSocket рукопожатие."));
        return false;
    }
    m_handshakeDone = true;
    m_open = true;
    m_pingTimer.start();
    emit opened();
    return true;
}

bool XmppWebSocket::readFrame()
{
    if (m_buffer.size() < 2)
        return false;
    const quint8 first = static_cast<quint8>(m_buffer.at(0));
    const quint8 second = static_cast<quint8>(m_buffer.at(1));
    const bool final = (first & 0x80) != 0;
    const quint8 opcode = first & 0x0f;
    if ((first & 0x70) != 0 || (second & 0x80) != 0) {
        fail(QStringLiteral("Некорректный WebSocket кадр сервера."));
        return false;
    }
    int offset = 2;
    quint64 length = second & 0x7f;
    if (length == 126) {
        if (m_buffer.size() < offset + 2)
            return false;
        length = (static_cast<quint8>(m_buffer.at(offset)) << 8)
                | static_cast<quint8>(m_buffer.at(offset + 1));
        offset += 2;
    } else if (length == 127) {
        if (m_buffer.size() < offset + 8)
            return false;
        length = 0;
        for (int i = 0; i < 8; ++i)
            length = (length << 8) | static_cast<quint8>(m_buffer.at(offset + i));
        offset += 8;
    }
    if (length > kMaximumMessageSize) {
        fail(QStringLiteral("XMPP WebSocket сообщение слишком большое."));
        return false;
    }
    if (static_cast<quint64>(m_buffer.size() - offset) < length)
        return false;
    const QByteArray payload = m_buffer.mid(offset, static_cast<int>(length));
    m_buffer.remove(0, offset + static_cast<int>(length));
    if (opcode >= 0x8) {
        if (!final || length > 125) {
            fail(QStringLiteral("Некорректный служебный WebSocket кадр."));
            return false;
        }
        if (opcode == 0x8) {
            sendFrame(0x8, payload);
            close();
            emit closed();
        } else if (opcode == 0x9) {
            sendFrame(0xA, payload);
        } else if (opcode == 0xA) {
            m_pongTimeout.stop();
        }
        return m_open;
    }
    if (opcode == 0x1) {
        if (m_fragmentOpcode != 0) {
            fail(QStringLiteral("Некорректная последовательность WebSocket кадров."));
            return false;
        }
        m_fragmentOpcode = opcode;
        m_fragment = payload;
    } else if (opcode == 0x0 && m_fragmentOpcode != 0) {
        m_fragment += payload;
    } else {
        fail(QStringLiteral("Неподдерживаемый WebSocket кадр сервера."));
        return false;
    }
    if (m_fragment.size() > kMaximumMessageSize) {
        fail(QStringLiteral("XMPP WebSocket сообщение слишком большое."));
        return false;
    }
    if (final) {
        const QString message = QString::fromUtf8(m_fragment);
        m_fragment.clear();
        m_fragmentOpcode = 0;
        emit textMessageReceived(message);
    }
    return m_open;
}

void XmppWebSocket::fail(const QString &error)
{
    if (m_closing)
        return;
    close();
    emit errorOccurred(error);
}
