#pragma once

#include "ServiceConfig.h"
#include "net/SlaveSession.h"
#include "platform/win/InjectorThread.h"
#include "platform/win/ScreenShare.h"

#include <QList>
#include <QLocalServer>
#include <QTimer>

class QLocalSocket;

// The part of the service that works in the user's session: takes the master's input like Floofy
// does on a slave without the service, but as SYSTEM, so it also reaches programs that run as
// administrator. Tells Floofy how it is doing over a local socket.
class Helper : public QObject
{
    Q_OBJECT

public:
    explicit Helper(const ServiceConfig &config, QObject *parent = nullptr);

private:
    void listen();
    void onFloofyConnected();
    void onCommands(QLocalSocket *socket);
    void setPaused(bool paused);
    void report();
    QByteArray status() const;

    ServiceConfig m_config;
    floofy::SlaveSession m_session;
    ScreenShare m_share;
    InjectorThread m_injector;
    QTimer m_poll;
    QSize m_screen;

    QLocalServer m_server;
    QList<QLocalSocket *> m_clients;
    bool m_paused = false;
    bool m_listening = false;
    QString m_error;
    QString m_master; // its address while connected
    bool m_viewing = false; // it is looking at the screen
};
