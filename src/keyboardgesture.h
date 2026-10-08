#pragma once
#include <QObject>
#include <QQuickWindow>
#include <QQuickItem>
#include <QTouchEvent>
#include <QMouseEvent>
#include <QGuiApplication>
#include <QInputMethod>
#include <QTimer>
#include <cmath>

// Observe window events before Flickable/Page can take the touch grab.
class KeyboardGesture final : public QObject {
public:
    explicit KeyboardGesture(QQuickWindow *window) : QObject(window), m_window(window) {
        window->installEventFilter(this);
    }
protected:
    bool eventFilter(QObject *, QEvent *event) override {
        const auto type = event->type();
        if (type == QEvent::TouchEnd || type == QEvent::TouchCancel || type == QEvent::MouseButtonRelease) {
            m_tracking = false; m_consuming = false; return false;
        }
        if (m_consuming && (type == QEvent::TouchUpdate || type == QEvent::MouseMove)) return true;
        auto *page = m_window->contentItem()->findChild<QQuickItem *>(QStringLiteral("conferencePage"));
        if (!page || (!QGuiApplication::inputMethod()->isVisible() && page->property("panel").toString().isEmpty())) {
            m_tracking = false; return false;
        }
        QPointF position;
        bool begin = false, update = false;
        if (type == QEvent::TouchBegin || type == QEvent::TouchUpdate) {
            const auto points = static_cast<QTouchEvent *>(event)->touchPoints();
            if (points.size() != 1) { m_tracking = false; return false; }
            position = points.first().pos();
            begin = type == QEvent::TouchBegin;
            update = type == QEvent::TouchUpdate;
        } else if (type == QEvent::MouseButtonPress || type == QEvent::MouseMove) {
            const auto mouse = static_cast<QMouseEvent *>(event);
            if (mouse->source() != Qt::MouseEventNotSynthesized) return false;
            position = mouse->localPos();
            begin = type == QEvent::MouseButtonPress;
            update = type == QEvent::MouseMove && mouse->buttons().testFlag(Qt::LeftButton);
        } else if (type == QEvent::TouchEnd || type == QEvent::TouchCancel || type == QEvent::MouseButtonRelease) {
            m_tracking = false;
            return false;
        } else return false;
        position = page->mapFromScene(position);
        const qreal scale = qMin(page->width(), page->height()) / 540.0;
        if (begin) {
            m_start = position;
            m_tracking = position.x() <= 64 * scale;
        }
        if (update && m_tracking && position.x() - m_start.x() > 75 * scale
                && std::abs(position.y() - m_start.y()) < 100 * scale) {
            m_tracking = false;
            m_consuming = true;
            QMetaObject::invokeMethod(page, "handleBackGesture", Qt::DirectConnection);
            return true;
        }
        return false;
    }
private:
    QQuickWindow *m_window;
    QPointF m_start;
    bool m_tracking = false;
    bool m_consuming = false;
};
