#pragma once

#include <QPoint>

#include <memory>

class InputCapture;

// The part of InputCapture that every system does its own way: sees the keyboard and mouse on a
// thread of its own and hands every event to InputCapture::handle().
class InputHooks
{
public:
    // Starts the thread. The hooks are not installed yet.
    explicit InputHooks(InputCapture *capture);
    ~InputHooks();

    // Thread-safe; the thread does it as soon as it can.
    void install();
    void remove();

    // Puts the cursor there, which is not reported as a move. park: a slave gets control, and the
    // point is where the cursor is out of sight meanwhile.
    void warp(const QPoint &to, bool park);
    // A slave has control from now on, or this PC has it back.
    void setAway(bool away);

    static QPoint cursor();

private:
    struct Private;
    std::unique_ptr<Private> d; // keeps the system's headers out of this one
};
