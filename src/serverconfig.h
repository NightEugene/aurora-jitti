#pragma once

#include <QString>
#include <QUrl>

struct ServerConfig
{
    QString domain;
    QString anonymousDomain;
    QString authDomain;
    QString mucDomain;
    QString focusDomain;
    QUrl websocketUrl;
    QUrl boshUrl;

    static bool fromScript(const QString &script, ServerConfig *result, QString *error);
};
