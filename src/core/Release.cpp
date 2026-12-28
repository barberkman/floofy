#include "Release.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QVersionNumber>

namespace floofy {

namespace {

constexpr qint64 kLargestInstaller = 500ll * 1024 * 1024; // it has about 25 MB

QString withoutPrefix(const QString &version)
{
    return version.startsWith('v') ? version.mid(1) : version;
}

// "sha256:" and 64 hexadecimal digits.
QByteArray readDigest(const QString &digest)
{
    static const QRegularExpression pattern("\\Asha256:([0-9a-fA-F]{64})\\z");
    const QRegularExpressionMatch match = pattern.match(digest);
    return match.hasMatch() ? QByteArray::fromHex(match.captured(1).toLatin1()) : QByteArray();
}

} // namespace

bool isVersion(const QString &version)
{
    static const QRegularExpression pattern("\\Av?[0-9]{1,6}\\.[0-9]{1,6}\\.[0-9]{1,6}\\z");
    return pattern.match(version).hasMatch();
}

bool isNewer(const QString &version, const QString &than)
{
    return isVersion(version) && isVersion(than)
        && QVersionNumber::compare(QVersionNumber::fromString(withoutPrefix(version)), QVersionNumber::fromString(withoutPrefix(than))) > 0;
}

std::optional<Release> parseRelease(const QByteArray &json, const QString &repository)
{
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    const QString tag = object["tag_name"].toString();
    if (!tag.startsWith('v') || !isVersion(tag) || object["draft"].toBool() || object["prerelease"].toBool())
        return std::nullopt;

    Release release;
    release.version = withoutPrefix(tag);
    release.page = QUrl(repository + "/releases/tag/" + tag);
    const QUrl installer(repository + "/releases/download/" + tag + "/" + release.installerName());
    const QJsonArray assets = object["assets"].toArray();
    for (const QJsonValue &value : assets) {
        const QJsonObject asset = value.toObject();
        const QByteArray sha256 = readDigest(asset["digest"].toString());
        const double size = asset["size"].toDouble();
        if (asset["name"].toString() == release.installerName() && QUrl(asset["browser_download_url"].toString()) == installer
            && !sha256.isEmpty() && size > 0 && size <= double(kLargestInstaller)) {
            release.installer = installer;
            release.size = qint64(size);
            release.sha256 = sha256;
        }
    }
    return release;
}

bool isInstallerOf(const Release &release, const QString &path)
{
    QFile file(path);
    if (release.sha256.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() != release.size)
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&file) && hash.result() == release.sha256;
}

} // namespace floofy
