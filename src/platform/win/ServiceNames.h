#pragma once

// What Floofy and its service must agree on.
namespace ServiceNames {

constexpr wchar_t kService[] = L"FloofyService";
constexpr wchar_t kDisplayName[] = L"Floofy";
constexpr wchar_t kExe[] = L"FloofyService.exe";
constexpr wchar_t kFolder[] = L"Floofy"; // in Program Files

// The local socket the helper reports its status on, one JSON object per line. The only things it
// listens to are the two commands, each a line of its own: any program can connect.
constexpr char kSocket[] = "floofy-service";
constexpr char kPause[] = "pause";   // stop listening for the master
constexpr char kResume[] = "resume";

} // namespace ServiceNames
