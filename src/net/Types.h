#pragma once

#include "core/Protocol.h"
#include "core/SecureChannel.h"

#include <QList>
#include <QMetaType>
#include <QSize>
#include <QString>

namespace floofy {

// How the master reaches one slave.
struct SlaveConfig
{
    int id = 0;
    QString address;
    quint16 port = kDefaultPort;
    SecretKey key{}; // derived from the passphrase (deriveKey)

    bool operator==(const SlaveConfig &other) const
    {
        return id == other.id && address == other.address && port == other.port && key == other.key;
    }
};

enum class ConnectError {
    None,
    NoAnswer,        // nothing answered at that address and port in time
    Refused,         // the PC answered, but nothing listens on the port
    KeyMismatch,
    SlaveOlder,      // the slave runs an older version of Floofy that this one cannot talk to
    SlaveNewer,      // this PC does
    Lost,            // was connected, then the connection dropped or went silent
};

// Live state of the master's connection to one slave.
struct SlaveStatus
{
    enum State { Off, Connecting, Connected };

    State state = Off;
    ConnectError error = ConnectError::None; // why the last attempt failed
    QString name;                            // the slave's computer name
    QSize screen;                            // the slave's screen size
    quint16 bulkPort = 0;                    // where the slave listens for the bulk connection
    double rttMs = 0;                        // last round trip
    double worstRttMs = 0;                   // worst round trip of the last ten seconds
    quint64 lostPackets = 0;                 // mouse datagrams that never arrived
    double worstMouseDelayMs = 0;            // worst mouse datagram delay of the last ten seconds
    bool udpOk = false;                      // the mouse channel gets through
};

// Outcome of the Test button.
struct TestResult
{
    ConnectError error = ConnectError::None;
    double rttMs = 0;
    bool udpOk = false;
};

} // namespace floofy

Q_DECLARE_METATYPE(floofy::SlaveConfig)
Q_DECLARE_METATYPE(floofy::SlaveStatus)
Q_DECLARE_METATYPE(floofy::TestResult)
Q_DECLARE_METATYPE(floofy::VideoFrame)
Q_DECLARE_METATYPE(floofy::ScreenState)
Q_DECLARE_METATYPE(floofy::CursorShape)
Q_DECLARE_METATYPE(floofy::ViewRequest)
