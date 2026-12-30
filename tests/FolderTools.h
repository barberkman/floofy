#pragma once

#include <QDir>
#include <QProcess>

// What the tests need from the system to make folders that are not ordinary ones.

// Runs a command line tool; true when it reports success.
inline bool run(const QString &program, const QStringList &arguments)
{
    QProcess process;
    process.start(program, arguments);
    return process.waitForFinished() && process.exitCode() == 0;
}

// Makes `link` lead to `folder`: a junction on Windows, where only an administrator may make symbolic
// links. rmdir removes the one, remove the other.
inline bool linkFolder(const QString &link, const QString &folder)
{
#ifdef Q_OS_WIN
    return run("cmd", { "/c", "mklink", "/J", QDir::toNativeSeparators(link), QDir::toNativeSeparators(folder) });
#else
    return QFile::link(folder, link);
#endif
}

inline bool removeLink(const QString &link)
{
#ifdef Q_OS_WIN
    return QDir().rmdir(link);
#else
    return QFile::remove(link);
#endif
}

// Keeps this user from listing a folder for as long as the object lives.
struct Unreadable
{
    const QString folder;
    const bool ok;

#ifdef Q_OS_WIN
    explicit Unreadable(const QString &path)
        : folder(QDir::toNativeSeparators(path))
        , ok(run("icacls", { folder, "/deny", qEnvironmentVariable("USERNAME") + ":(RD)" }))
    {
    }
    ~Unreadable() { run("icacls", { folder, "/remove:d", qEnvironmentVariable("USERNAME") }); }
#else
    explicit Unreadable(const QString &path)
        : folder(path)
        , ok(run("chmod", { "a-r", folder }))
    {
    }
    ~Unreadable() { run("chmod", { "u+r", folder }); }
#endif
};
