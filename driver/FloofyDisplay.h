// How Floofy talks to its virtual display driver. Both sides include this, so the driver has to be
// built and installed again after a change. From SudoVDA's sudovda-ioctl.h, with names and
// identifiers of its own, so that both drivers can be installed on one PC.
#pragma once

#include <windows.h>
#include <winioctl.h>

namespace FloofyDisplay {

constexpr DWORD kVersion = 1; // goes up with every change here

constexpr wchar_t kHardwareId[] = L"Root\\Floofy\\Display";
// {4d36e968-e325-11ce-bfc1-08002be10318}, Windows' own class for display adapters
constexpr GUID kClass = { 0x4d36e968, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
// {0e6f3a52-6c1b-4f0e-9d38-3b0c5a7f21d4}
constexpr GUID kInterface = { 0x0e6f3a52, 0x6c1b, 0x4f0e, { 0x9d, 0x38, 0x3b, 0x0c, 0x5a, 0x7f, 0x21, 0xd4 } };

// Without any request for this long, the driver takes all displays away: whoever added them is gone.
constexpr DWORD kWatchdogSeconds = 3;

constexpr DWORD code(DWORD function) { return CTL_CODE(FILE_DEVICE_UNKNOWN, function, METHOD_BUFFERED, FILE_ANY_ACCESS); }

constexpr DWORD kAdd = code(0x800);              // Add -> Added
constexpr DWORD kRemove = code(0x801);           // Remove
constexpr DWORD kSetRenderAdapter = code(0x802); // SetRenderAdapter; for the displays added from then on
constexpr DWORD kResize = code(0x803);           // Resize; Windows then still has to change to the new mode
constexpr DWORD kPing = code(0x888);             // nothing but a sign of life
constexpr DWORD kGetVersion = code(0x8ff);       // -> DWORD, kVersion

struct Add
{
    UINT width;
    UINT height;
    UINT refreshRate; // Hz, or mHz from 1000 on
    GUID monitor;     // chosen by the caller; Windows remembers its settings for a monitor by this
    CHAR name[14];    // as Windows shows it
    CHAR serial[14];
};
struct Added
{
    LUID adapter;
    UINT target;
};
struct Remove
{
    GUID monitor;
};
struct SetRenderAdapter
{
    LUID adapter;
};
struct Resize
{
    GUID monitor;
    UINT width;
    UINT height;
    UINT refreshRate; // as in Add
};

} // namespace FloofyDisplay
