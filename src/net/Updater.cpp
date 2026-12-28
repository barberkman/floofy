#include "Updater.h"

#include <QDir>
#include <QFile>
#include <QNetworkReply>

namespace floofy {

namespace {

constexpr int kTimeoutMs = 20000;             // without any data
constexpr qint64 kLargestAnswer = 1024 * 1024; // GitHub's description of a release

QNetworkRequest requestFor(const QUrl &url)
{
    QNetworkRequest request(url);
    // GitHub wants a name. Without the language Qt would tell the one Windows is set to.
    request.setHeader(QNetworkRequest::UserAgentHeader, "Floofy");
    request.setRawHeader("Accept-Language", "en");
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    // The download is on another server of GitHub's. Never from HTTPS to HTTP.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(kTimeoutMs);
    return request;
}

} // namespace

Updater::Updater(const QString &version, const QString &folder, QObject *parent)
    : Updater(version, folder, Source(), Intervals(), parent)
{
}

Updater::Updater(const QString &version, const QString &folder, const Source &source, const Intervals &intervals, QObject *parent)
    : QObject(parent)
    , m_version(version)
    , m_folder(folder)
    , m_source(source)
    , m_intervals(intervals)
    , m_network(this)
    , m_timer(this)
{
    connect(&m_timer, &QTimer::timeout, this, &Updater::look);
    clearFolder(); // from an update that has been installed, or was not
}

Updater::~Updater()
{
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
    }
}

void Updater::start(bool automatic, const QDateTime &lastCheck, const QString &announced)
{
    m_lastCheck = lastCheck;
    m_announced = announced;
    m_automatic = automatic;
    if (m_automatic)
        m_timer.start(m_intervals.firstMs);
}

void Updater::setAutomatic(bool automatic)
{
    if (automatic == m_automatic)
        return;
    m_automatic = automatic;
    if (!m_automatic) {
        m_timer.stop();
        return;
    }
    m_timer.start(m_intervals.lookMs);
    if (!m_reply && m_state != Downloaded)
        request(false);
}

// A timer of a whole day would start over with every start of Floofy, and its last check may be
// days ago when the PC was asleep.
void Updater::look()
{
    m_timer.start(m_intervals.lookMs);
    const QDateTime now = QDateTime::currentDateTimeUtc();
    // A time in the future is from a clock that was wrong.
    const bool due = !m_lastCheck.isValid() || m_lastCheck > now || m_lastCheck.msecsTo(now) >= m_intervals.checkMs;
    if (due && !m_reply && m_state != Downloaded)
        request(false);
}

void Updater::check()
{
    if (!m_reply && m_state != Downloaded)
        request(true);
}

void Updater::request(bool byUser)
{
    if (!isVersion(m_version))
        return;
    m_lastCheck = QDateTime::currentDateTimeUtc();
    emit checked(m_lastCheck);
    QNetworkRequest request = requestFor(QUrl(m_source.latest));
    request.setRawHeader("Accept", "application/vnd.github+json");
    m_reply = m_network.get(request);
    connect(m_reply, &QNetworkReply::finished, this, [this, reply = m_reply, byUser] { onAnswer(reply, byUser); });
    connect(m_reply, &QNetworkReply::downloadProgress, m_reply, [reply = m_reply](qint64 received) {
        if (received > kLargestAnswer)
            reply->abort();
    });
    if (byUser) {
        m_before = m_state;
        setState(Checking);
    }
}

void Updater::onAnswer(QNetworkReply *reply, bool byUser)
{
    reply->deleteLater();
    m_reply = nullptr;
    // What went wrong with a check nobody asked for is not worth a word.
    if (reply->error() != QNetworkReply::NoError) {
        if (byUser)
            setState(m_before, Unreachable);
        return;
    }
    const std::optional<Release> release = parseRelease(reply->readAll(), m_source.repository);
    if (!release) {
        if (byUser)
            setState(m_before, BadAnswer);
        return;
    }
    if (!isNewer(release->version, m_version)) {
        setState(UpToDate);
        return;
    }
    m_release = *release;
    setState(Available);
    if (!byUser && m_announced != m_release.version)
        emit announce(m_release.version);
    m_announced = m_release.version; // whoever asked has seen it
}

void Updater::download()
{
    if (m_reply || m_state != Available || m_release.installer.isEmpty())
        return;
    clearFolder();
    m_percent = 0;
    m_file = std::make_unique<QFile>(m_folder + "/" + m_release.installerName());
    if (!QDir().mkpath(m_folder) || !m_file->open(QIODevice::WriteOnly))
        return endDownload(NotWritten);
    m_reply = m_network.get(requestFor(m_release.installer));
    connect(m_reply, &QNetworkReply::readyRead, this, &Updater::onData);
    connect(m_reply, &QNetworkReply::finished, this, &Updater::onDownloaded);
    setState(Downloading);
}

void Updater::onData()
{
    const QByteArray data = m_reply->readAll();
    if (m_file->size() + data.size() > m_release.size)
        return endDownload(BadDownload);
    if (m_file->write(data) != data.size() || !m_file->flush())
        return endDownload(NotWritten);
    const int percent = int(m_file->size() * 100 / m_release.size);
    if (percent != m_percent) {
        m_percent = percent;
        emit changed();
    }
}

void Updater::onDownloaded()
{
    if (m_reply->error() != QNetworkReply::NoError)
        return endDownload(Unreachable);
    m_reply->deleteLater();
    m_reply = nullptr;
    const QString path = m_file->fileName();
    m_file.reset(); // closed
    if (!isInstallerOf(m_release, path))
        return endDownload(BadDownload);
    setState(Downloaded);
    emit downloaded(path);
}

void Updater::cancelDownload()
{
    if (m_state == Downloading)
        endDownload(None);
}

void Updater::giveBack()
{
    if (m_state != Downloaded)
        return;
    clearFolder();
    setState(Available);
}

// Without the installer; it is still available.
void Updater::endDownload(Problem problem)
{
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    m_file.reset();
    clearFolder();
    setState(Available, problem);
}

void Updater::setState(State state, Problem problem)
{
    m_state = state;
    m_problem = problem;
    emit changed();
}

// Only files that were downloaded here.
void Updater::clearFolder()
{
    QDir folder(m_folder);
    const QStringList files = folder.entryList({ Release::installerName("*") }, QDir::Files);
    for (const QString &file : files)
        folder.remove(file);
}

} // namespace floofy
