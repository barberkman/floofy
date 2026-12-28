#pragma once

#include <QIcon>
#include <QMenu>
#include <QObject>
#include <QPointer>
#include <QSystemTrayIcon>

class QWindow;

// Tray icon: click opens the window, the menu quits. The window only hides when closed.
class Tray : public QObject
{
    Q_OBJECT

public:
    enum State { Idle, Connected, Controlling };

    explicit Tray(QWindow *window, QObject *parent = nullptr);

    // detail goes in the tooltip, e.g. the name of the slave being controlled.
    void setState(State state, const QString &detail = QString());
    void showWindow();
    void showWarning(const QString &text); // as a Windows notification
    void showUpdate(const QString &text);  // the same; a click on it leads to the settings
    // The menu gets an entry for each of these slaves (id and name) to open its screen.
    void setRemoteDesktops(const QList<QPair<int, QString>> &slaves);

    static QIcon icon(State state);

signals:
    void remoteDesktopRequested(int slaveId);
    void updateClicked(); // the window is shown already

private:
    QPointer<QWindow> m_window;
    QSystemTrayIcon m_tray;
    QMenu m_menu;
    QAction *m_separator; // the remote desktops go above it
    QList<QAction *> m_remoteDesktops;
    bool m_updateShown = false; // the last notification was about an update
};
