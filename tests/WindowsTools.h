#pragma once

#include <QDir>
#include <QProcess>

// Runs a Windows command line tool; true when it reports success.
inline bool run(const QString &program, const QStringList &arguments)
{
    QProcess process;
    process.start(program, arguments);
    return process.waitForFinished() && process.exitCode() == 0;
}

// Keeps this user from listing a folder for as long as the object lives.
struct Unreadable
{
    const QString folder;
    const QString user = qEnvironmentVariable("USERNAME");
    const bool ok;

    explicit Unreadable(const QString &path)
        : folder(QDir::toNativeSeparators(path))
        , ok(run("icacls", { folder, "/deny", user + ":(RD)" }))
    {
    }
    ~Unreadable() { run("icacls", { folder, "/remove:d", user }); }
};
