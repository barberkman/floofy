#pragma once

#include <QObject>

#include <memory>

// The slave's hands: turns the master's events into real input. Lives on the
// network thread and is called directly from the session, so nothing waits on the GUI.
class InputInjector : public QObject
{
    Q_OBJECT

public:
    explicit InputInjector(QObject *parent = nullptr);
    ~InputInjector() override;

public slots:
    // Positions are pixels from the top-left corner of this PC's whole desktop.
    void enter(int x, int y);
    void move(int x, int y);
    void button(int button, bool down, int x, int y);
    void wheel(int delta, bool horizontal, int x, int y);
    void key(int scan, int vk, bool down, bool extended);
    // The master's control ended: release every key and button it still holds down.
    void leave();

private:
    struct Private;
    std::unique_ptr<Private> d; // what is held down
};
