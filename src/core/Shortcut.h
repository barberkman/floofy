#pragma once

#include <QString>

#include <optional>

namespace floofy {

// A key pressed together with exactly these modifiers.
struct Shortcut
{
    quint32 vk = 0; // Windows virtual-key code; 0 matches nothing
    bool ctrl = false;
    bool alt = false;
    bool shift = false;
    bool win = false;

    // Reads "Ctrl+Alt+F10" (QKeySequence's portable form). nullopt unless it is F1-F24, a letter
    // or a digit together with Ctrl, Alt or Win.
    static std::optional<Shortcut> parse(const QString &text);
};

} // namespace floofy
