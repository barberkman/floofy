#pragma once

// What a Mac lets a program do only after its user has allowed it in the System Settings. Windows has
// nothing like it; there everything is allowed.
namespace Permissions {

enum Kind {
    Input,  // see and replace the keyboard and mouse input, and make some
    Screen, // capture the screen; takes effect when Floofy is started again
};

bool has(Kind kind);
// Has the system ask, or opens the page of its settings when it has asked before.
void request(Kind kind);

} // namespace Permissions
