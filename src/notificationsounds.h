#pragma once
#include <QSoundEffect>
#include <QElapsedTimer>
#include <QMap>
#include <QDebug>

class NotificationSounds
{
public:
    explicit NotificationSounds(QObject *owner)
    {
        const QMap<QString, QString> originals {
            {"join", "joined"}, {"leave", "left"}, {"connected", "joined"}, {"disconnected", "left"},
            {"message", "incomingMessage"}, {"poll", "incomingMessage"},
            {"hand", "reactions-raised-hand"}, {"reaction", "reactions-thumbs-up"},
            {"reaction-like", "reactions-thumbs-up"}, {"reaction-clap", "reactions-applause"},
            {"reaction-laugh", "reactions-laughter"}, {"reaction-surprised", "reactions-surprise"},
            {"reaction-boo", "reactions-boo"}, {"reaction-silence", "reactions-crickets"}, {"reaction-love", "reactions-love"}
        };
        for (const auto &name : {"join", "leave", "hand", "reaction", "reaction-like", "reaction-clap", "reaction-laugh", "reaction-surprised", "reaction-boo", "reaction-silence", "reaction-love", "message", "poll", "connected", "disconnected"}) {
            auto *effect = new QSoundEffect(owner);
            // Aurora routes WebRTC playout to x-maemo (the player volume group).
            // Use the same role so hardware volume controls affect call and cues together.
            effect->setCategory(QStringLiteral("x-maemo"));
            effect->setVolume(0.35);
            effect->setSource(QUrl(QStringLiteral("qrc:/sounds/jitsi/%1.wav").arg(originals.value(QString::fromLatin1(name)))));
            QObject::connect(effect, &QSoundEffect::statusChanged, owner, [effect, name]() {
                if (effect->status() == QSoundEffect::Ready) qWarning() << "Jitsi sound ready:" << name;
                if (effect->status() == QSoundEffect::Error) qWarning() << "Jitsi sound load failed:" << name;
            });
            m_effects.insert(QString::fromLatin1(name), effect);
        }
    }
    void setEnabled(bool enabled) {
        m_enabled = enabled;
        if (!enabled) for (auto *effect : m_effects) effect->stop();
    }
    void play(const QString &name) {
        auto *effect = m_effects.value(name);
        if (!m_enabled || !effect || effect->status() != QSoundEffect::Ready) return;
        if (m_lastPlayed.contains(name) && m_lastPlayed[name].elapsed() < 400) return;
        m_lastPlayed[name].start();
        effect->play();
    }
private:
    bool m_enabled = true;
    QMap<QString, QSoundEffect *> m_effects;
    QMap<QString, QElapsedTimer> m_lastPlayed;
};
