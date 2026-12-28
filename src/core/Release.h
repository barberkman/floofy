#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

#include <optional>

// The latest release of Floofy, as GitHub's API describes it. Whatever is installed from here runs
// as administrator, so nothing is taken from the answer that can be worked out without it, and
// anything unexpected is refused.
namespace floofy {

struct Release
{
    QString version; // "0.1.9"
    QUrl page;       // about it, for a browser
    // The installer. Empty when the release has none that can be checked; then there is only the page.
    QUrl installer;
    qint64 size = 0;
    QByteArray sha256; // 32 bytes

    QString installerName() const { return installerName(version); }
    static QString installerName(const QString &version) { return QString("Floofy-Setup-v%1.exe").arg(version); }
};

// "0.1.9" or "v0.1.9". Nothing for anything else, such as the empty version of a development build.
bool isVersion(const QString &version);
// False unless both are versions.
bool isNewer(const QString &version, const QString &than);

// json: the answer to .../releases/latest. repository: its address, "https://github.com/<owner>/<name>".
// Nothing when it is not a finished release with a proper version.
std::optional<Release> parseRelease(const QByteArray &json, const QString &repository);

// Is that file, all of it, the release's installer?
bool isInstallerOf(const Release &release, const QString &path);

} // namespace floofy
