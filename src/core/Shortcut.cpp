#include "Shortcut.h"

#include <QKeySequence>

namespace floofy {

std::optional<Shortcut> Shortcut::parse(const QString &text)
{
    const QKeySequence sequence = QKeySequence::fromString(text, QKeySequence::PortableText);
    if (sequence.count() != 1)
        return std::nullopt;
    const Qt::Key key = sequence[0].key();
    const Qt::KeyboardModifiers modifiers = sequence[0].keyboardModifiers();
    if (modifiers & Qt::KeypadModifier)
        return std::nullopt; // Windows has other codes for the digits there

    Shortcut shortcut;
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24)
        shortcut.vk = 0x70 + quint32(key - Qt::Key_F1);
    else if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9))
        shortcut.vk = quint32(key); // the same codes in Qt and Windows
    else
        return std::nullopt;

    shortcut.ctrl = modifiers & Qt::ControlModifier;
    shortcut.alt = modifiers & Qt::AltModifier;
    shortcut.shift = modifiers & Qt::ShiftModifier;
    shortcut.win = modifiers & Qt::MetaModifier;
    if (!shortcut.ctrl && !shortcut.alt && !shortcut.win)
        return std::nullopt;
    return shortcut;
}

} // namespace floofy
