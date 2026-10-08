#include "serverconfig.h"

#include <QJSEngine>
#include <QJSValue>
#include <QUrl>

bool ServerConfig::fromScript(const QString &script, ServerConfig *result, QString *error)
{
    if (!result) {
        if (error)
            *error = QStringLiteral("Не задано место для результата разбора конфигурации.");
        return false;
    }

    QJSEngine engine;
    // The Aurora 5.2 SDK ships Qt 5.6; its JS engine may lack ES6
    // String.prototype.startsWith, which current Jitsi config.js uses.
    const QJSValue compatibility = engine.evaluate(QStringLiteral(
        "if (!String.prototype.startsWith) {"
        " String.prototype.startsWith = function(search, position) {"
        "  position = position || 0;"
        "  return this.indexOf(search, position) === position;"
        " };"
        "}"));
    if (compatibility.isError()) {
        if (error)
            *error = QStringLiteral("Не удалось подготовить совместимый JavaScript разбор config.js: %1")
                    .arg(compatibility.toString());
        return false;
    }
    const QJSValue evaluated = engine.evaluate(script, QStringLiteral("config.js"));
    if (evaluated.isError()) {
        if (error)
            *error = QStringLiteral("Не удалось прочитать config.js: %1").arg(evaluated.toString());
        return false;
    }

    const QJSValue config = engine.globalObject().property(QStringLiteral("config"));
    const QJSValue hosts = config.property(QStringLiteral("hosts"));
    if (!config.isObject() || !hosts.isObject()) {
        if (error) *error = QStringLiteral("В config.js отсутствует объект hosts.");
        return false;
    }
    ServerConfig parsed;
    const auto domain = hosts.property(QStringLiteral("domain"));
    parsed.domain = domain.isString() ? domain.toString().trimmed() : QString();
    const auto anonymous = hosts.property(QStringLiteral("anonymousdomain"));
    parsed.anonymousDomain = anonymous.isString() ? anonymous.toString() : QString();
    const auto auth = hosts.property(QStringLiteral("authdomain"));
    parsed.authDomain = auth.isString() ? auth.toString() : parsed.domain;
    const auto muc = hosts.property(QStringLiteral("muc"));
    parsed.mucDomain = muc.isString() ? muc.toString().trimmed() : QString();
    const QJSValue focus = hosts.property(QStringLiteral("focus"));
    parsed.focusDomain = focus.isString() ? focus.toString() : QString();
    parsed.websocketUrl = QUrl(config.property(QStringLiteral("websocket")).toString());
    parsed.boshUrl = QUrl(config.property(QStringLiteral("bosh")).toString());

    if (parsed.domain.isEmpty() || parsed.mucDomain.isEmpty()
            || !parsed.websocketUrl.isValid() || parsed.websocketUrl.host().isEmpty()
            || !parsed.websocketUrl.userInfo().isEmpty()
            || parsed.websocketUrl.scheme() != QStringLiteral("wss")) {
        if (error)
            *error = QStringLiteral("В config.js отсутствуют обязательные параметры HTTPS/XMPP.");
        return false;
    }

    *result = parsed;
    return true;
}
