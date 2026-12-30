#include "Tray.h"

#include <QCoreApplication>
#include <QFont>
#include <QPainter>
#include <QPixmap>
#include <QWindow>

Tray::Tray(QWindow *window, QObject *parent)
    : QObject(parent)
    , m_window(window)
{
    m_menu.addAction(tr("Open Floofy"), this, &Tray::showWindow);
    m_separator = m_menu.addSeparator();
    m_menu.addAction(tr("Quit"), qApp, &QCoreApplication::quit);

    m_tray.setContextMenu(&m_menu);
#ifndef Q_OS_MACOS // there, a click opens the menu
    connect(&m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            showWindow();
    });
#endif
    connect(&m_tray, &QSystemTrayIcon::messageClicked, this, [this] {
        showWindow();
        if (m_updateShown)
            emit updateClicked();
    });

    if (m_window)
        m_window->setIcon(icon(Connected));
    setState(Idle);
    m_tray.show();
}

void Tray::setState(State state, const QString &detail)
{
    m_tray.setIcon(icon(state));
    QString tip = "Floofy";
    if (!detail.isEmpty())
        tip += " \u2013 " + detail;
    m_tray.setToolTip(tip);
}

void Tray::setRemoteDesktops(const QList<QPair<int, QString>> &slaves)
{
    qDeleteAll(m_remoteDesktops);
    m_remoteDesktops.clear();
    for (const auto &[id, name] : slaves) {
        auto *action = new QAction(tr("Show %1").arg(name), &m_menu);
        connect(action, &QAction::triggered, this, [this, id = id] { emit remoteDesktopRequested(id); });
        m_menu.insertAction(m_separator, action);
        m_remoteDesktops.append(action);
    }
}

void Tray::showWarning(const QString &text)
{
    m_updateShown = false;
    m_tray.showMessage("Floofy", text, QSystemTrayIcon::Warning);
}

void Tray::showUpdate(const QString &text)
{
    m_updateShown = true;
    m_tray.showMessage("Floofy", text, QSystemTrayIcon::Information);
}

// Drawn at runtime, so the app ships no image files: a rounded square with an "F",
// grey when idle, blue when connected, orange while the keyboard and mouse are on a slave.
QIcon Tray::icon(State state)
{
    static const QColor colors[] = { QColor(0x8a, 0x8f, 0x98), QColor(0x2f, 0x6f, 0xed), QColor(0xf0, 0x8c, 0x1a) };

    QIcon icon;
    for (int size : { 16, 24, 32, 48 }) {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(colors[state]);
        painter.drawRoundedRect(QRectF(0.5, 0.5, size - 1, size - 1), size * 0.25, size * 0.25);
#ifdef Q_OS_MACOS
        QFont font;
#else
        QFont font("Segoe UI");
#endif
        font.setBold(true);
        font.setPixelSize(int(size * 0.72));
        painter.setFont(font);
        painter.setPen(Qt::white);
        painter.drawText(QRect(0, 0, size, size), Qt::AlignCenter, "F");
        icon.addPixmap(pixmap);
    }
    return icon;
}

void Tray::showWindow()
{
    if (!m_window)
        return;
    m_window->show();
    m_window->raise();
    m_window->requestActivate();
}
