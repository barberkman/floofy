#include "platform/Autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QSaveFile>
#include <QStandardPaths>

// A file that tells launchd what to start for this user. The other way, a login item, cannot pass
// Floofy the arguments it needs.

namespace {

QString nameOf(const QString &profile)
{
    const QString name = "io.github.barberkman.floofy"; // as in macos/Info.plist.in
    return profile.isEmpty() ? name : name + "-" + profile;
}

QString fileOf(const QString &profile)
{
    return QDir::homePath() + "/Library/LaunchAgents/" + nameOf(profile) + ".plist";
}

} // namespace

bool Autostart::isOn(const QString &profile)
{
    return QFile::exists(fileOf(profile));
}

bool Autostart::set(const QString &profile, bool on)
{
    const QString path = fileOf(profile);
    if (!on)
        return !QFile::exists(path) || QFile::remove(path);

    QStringList arguments = { QCoreApplication::applicationFilePath(), "--tray" };
    if (!profile.isEmpty())
        arguments << "--profile" << profile;
    QString list;
    for (const QString &argument : std::as_const(arguments))
        list += "        <string>" + argument.toHtmlEscaped() + "</string>\n";
    const QString text = QString(R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key>
    <string>%1</string>
    <key>ProgramArguments</key>
    <array>
%2    </array>
    <key>RunAtLoad</key>
    <true/>
    <key>ProcessType</key>
    <string>Interactive</string>
    <key>LimitLoadToSessionType</key>
    <string>Aqua</string>
</dict>
</plist>
)").arg(nameOf(profile).toHtmlEscaped(), list);

    QDir().mkpath(QFileInfo(path).path());
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(text.toUtf8()) >= 0 && file.commit();
}
