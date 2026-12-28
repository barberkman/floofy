#pragma once

#include "core/Release.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>

#include <memory>

class QFile;
class QNetworkReply;

namespace floofy {

// Looks for a newer Floofy on GitHub and downloads its installer. It asks GitHub when the user says
// so and, only while that is turned on, once a day by itself. It never downloads by itself, and
// running the installer is up to whoever gets downloaded().
//
// The requests say nothing about the user or the PC but what every connection does.
class Updater : public QObject
{
    Q_OBJECT

public:
    enum State {
        Idle,        // not asked yet
        Checking,
        UpToDate,
        Available,   // see release()
        Downloading,
        Downloaded,  // the installer is complete and checked, and may be running
    };
    // What came of the user's last click, if that went wrong. The state is then the one before it.
    enum Problem {
        None,
        Unreachable, // GitHub did not answer, or not to the end
        BadAnswer,   // it did, with something that makes no sense
        BadDownload, // the installer is not what the release says, and was deleted
        NotWritten,  // the installer could not be saved
    };

    // Where the releases are. Another one is for the tests.
    struct Source
    {
        QString latest = "https://api.github.com/repos/barberkman/floofy/releases/latest";
        QString repository = "https://github.com/barberkman/floofy";
    };
    struct Intervals
    {
        int firstMs = 60 * 1000;          // after the start, when Windows is less busy
        int lookMs = 10 * 60 * 1000;      // how often to see whether a day has passed
        qint64 checkMs = 24ll * 60 * 60 * 1000;
    };

    // version: this Floofy's; without one it does nothing at all. folder: for the installer; it is
    // Floofy's alone and emptied when it is not needed.
    Updater(const QString &version, const QString &folder, QObject *parent = nullptr);
    Updater(const QString &version, const QString &folder, const Source &source, const Intervals &intervals, QObject *parent = nullptr);
    ~Updater() override;

    // Checks by itself from now on, or not any more. lastCheck: from checked(), possibly of an
    // earlier run; announced: the version that announce() was emitted for last.
    void start(bool automatic, const QDateTime &lastCheck, const QString &announced);
    void setAutomatic(bool automatic); // turned on by the user: checks at once
    bool automatic() const { return m_automatic; }

    // The user wants to know now.
    void check();
    // The user wants to have the release().
    void download();
    void cancelDownload();
    // The installer was not run after all: it can be tried again.
    void giveBack();

    State state() const { return m_state; }
    Problem problem() const { return m_problem; }
    const Release &release() const { return m_release; }
    int percent() const { return m_percent; } // while Downloading

signals:
    void changed();
    void checked(const QDateTime &when); // GitHub was asked
    void announce(const QString &version); // found by itself; once for a version
    void downloaded(const QString &path);

private:
    void request(bool byUser);
    void onAnswer(QNetworkReply *reply, bool byUser);
    void onData();
    void onDownloaded();
    void endDownload(Problem problem);
    void look();
    void setState(State state, Problem problem = None);
    void clearFolder();

    const QString m_version;
    const QString m_folder;
    const Source m_source;
    const Intervals m_intervals;
    QNetworkAccessManager m_network;
    QTimer m_timer;
    bool m_automatic = false;
    QDateTime m_lastCheck;
    QString m_announced;

    State m_state = Idle;
    Problem m_problem = None;
    State m_before = Idle; // the check that is running
    Release m_release;
    QNetworkReply *m_reply = nullptr; // the check or the download that is running
    std::unique_ptr<QFile> m_file;    // being downloaded
    int m_percent = 0;
};

} // namespace floofy
