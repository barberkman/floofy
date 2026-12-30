#include "platform/VirtualDisplay.h"

#include "InputDesktop.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QSize>
#include <QStringList>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cfgmgr32.h>
#include <dxgi.h>
#include <wrl/client.h>

#include "../../../windows/driver/FloofyDisplay.h"

#include <algorithm>
#include <climits>
#include <iterator>
#include <string>
#include <vector>

using floofy::ViewRequest;
using Microsoft::WRL::ComPtr;
namespace ViewMode = floofy::ViewMode;
namespace DisplayStatus = floofy::DisplayStatus;

namespace {

constexpr int kPingMs = 1000;    // well within FloofyDisplay::kWatchdogSeconds
constexpr int kPollMs = 50;      // while waiting for Windows
constexpr int kArrivalMs = 3000; // until a new display can be used
constexpr int kGoneMs = 2000;    // until a removed one is really gone
constexpr int kInPlaceMs = 400;  // until a display must have its new size, else it is replaced
constexpr int kRefusals = 3;     // in a row, and Windows is not asked again to resize a display in place
constexpr int kStableMs = 300;   // an arrangement that lasts that long is there to stay, normally
constexpr int kSettleMs = 5000;  // after a change Windows may still rearrange the displays that long
constexpr int kWatchMs = 200;    // how often to look meanwhile
constexpr int kAttempts = 3;     // every one may make the screens flicker

// Two displays, used in turn when a new size needs a new one. Always the same two, as Windows keeps
// settings for every monitor it has ever seen.
struct Identity
{
    GUID guid;
    const wchar_t *name; // as Windows shows it, and how it is found again; 13 characters at most
    const char *driverName;
    const char *serial;
};
constexpr Identity kIdentities[] = {
    { { 0x6a1d2f10, 0x3b52, 0x4c0e, { 0x8f, 0x5a, 0x21, 0x7c, 0x9e, 0x04, 0xb3, 0x01 } }, L"Floofy 1", "Floofy 1", "FLOOFY1" },
    { { 0x6a1d2f11, 0x3b52, 0x4c0e, { 0x8f, 0x5a, 0x21, 0x7c, 0x9e, 0x04, 0xb3, 0x02 } }, L"Floofy 2", "Floofy 2", "FLOOFY2" },
};

std::wstring devicePath()
{
    GUID guid = FloofyDisplay::kInterface;
    ULONG length = 0;
    if (CM_Get_Device_Interface_List_SizeW(&length, &guid, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || length < 2)
        return {};
    std::vector<wchar_t> list(length);
    if (CM_Get_Device_Interface_ListW(&guid, nullptr, list.data(), length, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS)
        return {};
    return list.data(); // the first; there is one device
}

// The driver, while it is open.
class Driver
{
public:
    Driver() = default;
    ~Driver() { close(); }
    Driver(const Driver &) = delete;
    Driver &operator=(const Driver &) = delete;

    bool isOpen() const { return m_device != INVALID_HANDLE_VALUE; }
    bool open()
    {
        const std::wstring path = devicePath();
        if (path.empty())
            return false;
        m_device = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        if (!isOpen()) {
            qWarning() << "The virtual display driver cannot be opened:" << GetLastError();
            return false;
        }
        DWORD version = 0;
        if (!request(FloofyDisplay::kGetVersion, nullptr, 0, &version, sizeof(version)) || version != FloofyDisplay::kVersion) {
            qWarning() << "The virtual display driver has version" << version << "and not" << FloofyDisplay::kVersion;
            close();
            return false;
        }
        return true;
    }
    void close()
    {
        if (isOpen())
            CloseHandle(m_device);
        m_device = INVALID_HANDLE_VALUE;
    }

    bool ping() { return request(FloofyDisplay::kPing); }
    bool setRenderAdapter(const LUID &adapter)
    {
        FloofyDisplay::SetRenderAdapter in = { adapter };
        return request(FloofyDisplay::kSetRenderAdapter, &in, sizeof(in));
    }
    bool add(const Identity &identity, const ViewRequest &view, FloofyDisplay::Added &out)
    {
        FloofyDisplay::Add in = {};
        in.width = UINT(view.width);
        in.height = UINT(view.height);
        in.refreshRate = view.refresh;
        in.monitor = identity.guid;
        qstrncpy(in.name, identity.driverName, sizeof(in.name));
        qstrncpy(in.serial, identity.serial, sizeof(in.serial));
        return request(FloofyDisplay::kAdd, &in, sizeof(in), &out, sizeof(out));
    }
    bool resize(const Identity &identity, const ViewRequest &view)
    {
        FloofyDisplay::Resize in = { identity.guid, UINT(view.width), UINT(view.height), view.refresh };
        return request(FloofyDisplay::kResize, &in, sizeof(in));
    }
    bool remove(const Identity &identity)
    {
        FloofyDisplay::Remove in = { identity.guid };
        return request(FloofyDisplay::kRemove, &in, sizeof(in));
    }

private:
    bool request(DWORD code, void *in = nullptr, DWORD inSize = 0, void *out = nullptr, DWORD outSize = 0)
    {
        DWORD returned = 0;
        return isOpen() && DeviceIoControl(m_device, code, in, inSize, out, outSize, &returned, nullptr) && returned == outSize;
    }

    HANDLE m_device = INVALID_HANDLE_VALUE;
};

// Windows' displays: which are connected, and how they are arranged ------------

struct Layout
{
    std::vector<DISPLAYCONFIG_PATH_INFO> paths; // a display on an output of a graphics card
    std::vector<DISPLAYCONFIG_MODE_INFO> modes; // what the paths' indexes mean
};

bool query(UINT32 which, Layout &layout)
{
    const UINT32 flags = which | QDC_VIRTUAL_MODE_AWARE;
    LONG result = ERROR_INSUFFICIENT_BUFFER;
    while (result == ERROR_INSUFFICIENT_BUFFER) { // they have changed in between
        UINT32 paths = 0, modes = 0;
        if (GetDisplayConfigBufferSizes(flags, &paths, &modes) != ERROR_SUCCESS)
            return false;
        layout.paths.resize(paths);
        layout.modes.resize(modes);
        result = QueryDisplayConfig(flags, &paths, layout.paths.data(), &modes, layout.modes.data(), nullptr);
        layout.paths.resize(paths);
        layout.modes.resize(modes);
    }
    return result == ERROR_SUCCESS;
}

std::wstring nameOf(const DISPLAYCONFIG_PATH_INFO &path)
{
    DISPLAYCONFIG_TARGET_DEVICE_NAME name = {};
    name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
    name.header.size = sizeof(name);
    name.header.adapterId = path.targetInfo.adapterId;
    name.header.id = path.targetInfo.id;
    return DisplayConfigGetDeviceInfo(&name.header) == ERROR_SUCCESS ? name.monitorFriendlyDeviceName : L"";
}

bool isOurs(const DISPLAYCONFIG_PATH_INFO &path)
{
    const std::wstring name = nameOf(path);
    return std::any_of(std::begin(kIdentities), std::end(kIdentities), [&](const Identity &own) { return name == own.name; });
}

const DISPLAYCONFIG_MODE_INFO *modeAt(const Layout &layout, UINT32 index)
{
    return index < layout.modes.size() ? &layout.modes[index] : nullptr;
}

// The display's path when it is on.
std::optional<DISPLAYCONFIG_PATH_INFO> activePath(const Layout &active, const Identity &display)
{
    for (const DISPLAYCONFIG_PATH_INFO &path : active.paths) {
        if (nameOf(path) == display.name)
            return path;
    }
    return std::nullopt;
}

struct Connected
{
    std::optional<DISPLAYCONFIG_PATH_INFO> own; // a way to turn the display on, if Windows knows it
    bool others = false;                        // there are real displays, on or off
};

Connected connectedDisplays(const Identity &display)
{
    Connected result;
    Layout all;
    if (!query(QDC_ALL_PATHS, all))
        return result;
    for (const DISPLAYCONFIG_PATH_INFO &path : all.paths) {
        if (!path.targetInfo.targetAvailable)
            continue;
        if (nameOf(path) == display.name) {
            if (!result.own || (path.flags & DISPLAYCONFIG_PATH_ACTIVE))
                result.own = path;
        } else if (!result.others) {
            result.others = !isOurs(path);
        }
    }
    return result;
}

// For the log: every display Windows knows of.
QString describeDisplays()
{
    Layout all;
    if (!query(QDC_ALL_PATHS, all))
        return "Windows does not tell";
    QStringList list;
    for (const DISPLAYCONFIG_PATH_INFO &path : all.paths) {
        if (!path.targetInfo.targetAvailable)
            continue;
        const QString name = QString("\"%1\" (output %2 of card %3)").arg(QString::fromStdWString(nameOf(path)))
                                 .arg(path.targetInfo.id).arg(path.targetInfo.adapterId.LowPart, 0, 16);
        if (!list.contains(name) && !list.contains(name + " on"))
            list.append(path.flags & DISPLAYCONFIG_PATH_ACTIVE ? name + " on" : name);
    }
    return list.isEmpty() ? "none" : list.join(", ");
}

// Is that display the main one, in that size, and are the others on or off as they should be?
bool isArranged(const Identity &display, const ViewRequest &view)
{
    Layout active;
    if (!query(QDC_ONLY_ACTIVE_PATHS, active))
        return false;
    const std::optional<DISPLAYCONFIG_PATH_INFO> path = activePath(active, display);
    if (!path || (view.mode == ViewMode::FitAlone && active.paths.size() != 1))
        return false;
    const DISPLAYCONFIG_MODE_INFO *source = modeAt(active, path->sourceInfo.sourceModeInfoIdx);
    const DISPLAYCONFIG_MODE_INFO *target = modeAt(active, path->targetInfo.targetModeInfoIdx);
    const UINT32 width = UINT32(view.width), height = UINT32(view.height);
    // Both, or Windows would stretch one to the other.
    return source && source->sourceMode.width == width && source->sourceMode.height == height
        && source->sourceMode.position.x == 0 && source->sourceMode.position.y == 0
        && target && target->targetMode.targetVideoSignalInfo.activeSize.cx == width
        && target->targetMode.targetVideoSignalInfo.activeSize.cy == height;
}

// Takes a path over into another layout, with the modes it needs.
void copyPath(const Layout &from, DISPLAYCONFIG_PATH_INFO path, Layout &to)
{
    // Displays that show the same picture share its mode.
    const auto copyMode = [&](UINT32 index, UINT32 none) {
        const DISPLAYCONFIG_MODE_INFO *mode = modeAt(from, index);
        if (!mode)
            return none;
        for (size_t i = 0; i < to.modes.size(); ++i) {
            const DISPLAYCONFIG_MODE_INFO &other = to.modes[i];
            if (other.infoType == mode->infoType && other.id == mode->id && other.adapterId.LowPart == mode->adapterId.LowPart
                && other.adapterId.HighPart == mode->adapterId.HighPart)
                return UINT32(i);
        }
        to.modes.push_back(*mode);
        return UINT32(to.modes.size() - 1);
    };
    path.sourceInfo.sourceModeInfoIdx = copyMode(path.sourceInfo.sourceModeInfoIdx, DISPLAYCONFIG_PATH_SOURCE_MODE_IDX_INVALID);
    path.targetInfo.targetModeInfoIdx = copyMode(path.targetInfo.targetModeInfoIdx, DISPLAYCONFIG_PATH_TARGET_MODE_IDX_INVALID);
    path.targetInfo.desktopModeInfoIdx = copyMode(path.targetInfo.desktopModeInfoIdx, DISPLAYCONFIG_PATH_DESKTOP_IMAGE_IDX_INVALID);
    to.paths.push_back(path);
}

LONG apply(Layout &layout, UINT32 flags)
{
    return SetDisplayConfig(UINT32(layout.paths.size()), layout.paths.data(), UINT32(layout.modes.size()), layout.modes.data(),
                            SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_VIRTUAL_MODE_AWARE | flags);
}

// Makes that display the main one, in that size. The others go off, or to its right. Nothing is
// saved: that way Windows still knows how the displays were, and goes back to it on its own.
LONG arrange(const Identity &display, const ViewRequest &view, bool allowChanges)
{
    Connected connected = connectedDisplays(display);
    if (!connected.own)
        return ERROR_NOT_FOUND;

    Layout wanted; // the display's own path is the first
    wanted.paths.resize(1);
    wanted.modes.resize(1);
    if (view.mode == ViewMode::FitBeside && connected.others) {
        const auto addOthers = [&] {
            Layout active;
            if (query(QDC_ONLY_ACTIVE_PATHS, active)) {
                for (const DISPLAYCONFIG_PATH_INFO &path : active.paths) {
                    if (!isOurs(path))
                        copyPath(active, path, wanted);
                }
            }
            return wanted.paths.size() > 1;
        };
        if (!addOthers()) { // they were off
            const LONG result = SetDisplayConfig(0, nullptr, 0, nullptr, SDC_APPLY | SDC_TOPOLOGY_EXTEND);
            if (result != ERROR_SUCCESS)
                return result;
            connected = connectedDisplays(display);
            if (!connected.own || !addOthers())
                return ERROR_NOT_FOUND;
        }
        LONG left = LONG_MAX, top = LONG_MAX;
        for (size_t i = 1; i < wanted.modes.size(); ++i) {
            if (wanted.modes[i].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) {
                left = std::min(left, wanted.modes[i].sourceMode.position.x);
                top = std::min(top, wanted.modes[i].sourceMode.position.y);
            }
        }
        for (size_t i = 1; i < wanted.modes.size(); ++i) {
            if (wanted.modes[i].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) {
                wanted.modes[i].sourceMode.position.x += view.width - left;
                wanted.modes[i].sourceMode.position.y -= top;
            }
        }
    }

    DISPLAYCONFIG_MODE_INFO &mode = wanted.modes[0];
    mode = {};
    mode.infoType = DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE;
    mode.id = connected.own->sourceInfo.id;
    mode.adapterId = connected.own->sourceInfo.adapterId;
    mode.sourceMode.width = UINT32(view.width);
    mode.sourceMode.height = UINT32(view.height);
    mode.sourceMode.pixelFormat = DISPLAYCONFIG_PIXELFORMAT_32BPP;

    DISPLAYCONFIG_PATH_INFO &path = wanted.paths[0];
    path = *connected.own;
    path.flags |= DISPLAYCONFIG_PATH_ACTIVE;
    path.sourceInfo.cloneGroupId = DISPLAYCONFIG_PATH_CLONE_GROUP_INVALID;
    path.sourceInfo.sourceModeInfoIdx = 0;
    // Windows finds the signal that goes with the size and the rate.
    path.targetInfo.desktopModeInfoIdx = DISPLAYCONFIG_PATH_DESKTOP_IMAGE_IDX_INVALID;
    path.targetInfo.targetModeInfoIdx = DISPLAYCONFIG_PATH_TARGET_MODE_IDX_INVALID;
    path.targetInfo.refreshRate = { view.refresh, 1 };
    path.targetInfo.scanLineOrdering = DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE; // a rate is not valid without
    path.targetInfo.rotation = DISPLAYCONFIG_ROTATION_IDENTITY;
    path.targetInfo.scaling = DISPLAYCONFIG_SCALING_PREFERRED;

    return apply(wanted, SDC_APPLY | (allowChanges ? SDC_ALLOW_CHANGES : 0));
}

// Back to how the user has arranged the displays that are connected now.
void restoreArrangement()
{
    const LONG result = SetDisplayConfig(0, nullptr, 0, nullptr, SDC_APPLY | SDC_USE_DATABASE_CURRENT);
    if (result != ERROR_SUCCESS)
        qWarning() << "Windows did not go back to its own arrangement of the displays:" << result;
}

// The size of text and everything else, which Windows keeps for each display. It has no documented
// function for that; these two requests are what its own Settings app uses. They count in steps
// from the scale Windows recommends for the display.
void setScale(const Identity &display, int percent)
{
    struct GetScale
    {
        DISPLAYCONFIG_DEVICE_INFO_HEADER header;
        INT32 smallest; // relative to the recommended one, so 0 or less
        INT32 current;
        INT32 largest;
    };
    struct SetScale
    {
        DISPLAYCONFIG_DEVICE_INFO_HEADER header;
        INT32 step;
    };
    constexpr int kScales[] = { 100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500 };

    Layout active;
    if (!query(QDC_ONLY_ACTIVE_PATHS, active))
        return;
    const std::optional<DISPLAYCONFIG_PATH_INFO> path = activePath(active, display);
    if (!path)
        return;
    GetScale get = {};
    get.header.type = DISPLAYCONFIG_DEVICE_INFO_TYPE(-3);
    get.header.size = sizeof(get);
    get.header.adapterId = path->sourceInfo.adapterId;
    get.header.id = path->sourceInfo.id;
    if (DisplayConfigGetDeviceInfo(&get.header) != ERROR_SUCCESS)
        return;
    const auto nearest = std::min_element(std::begin(kScales), std::end(kScales),
                                          [percent](int a, int b) { return std::abs(a - percent) < std::abs(b - percent); });
    SetScale set = {};
    set.header = get.header;
    set.header.type = DISPLAYCONFIG_DEVICE_INFO_TYPE(-4);
    set.header.size = sizeof(set);
    set.step = std::clamp(get.smallest + INT32(nearest - std::begin(kScales)), get.smallest, std::max(get.smallest, get.largest));
    if (set.step == get.current)
        return;
    const LONG result = DisplayConfigSetDeviceInfo(&set.header);
    if (result != ERROR_SUCCESS)
        qWarning() << "The scale of the virtual display could not be set:" << result;
}

// The graphics card that Windows captures the main display from, see ScreenCapture. It can encode
// the picture, too. On a PC without a display: the one with the most memory. None when there are only
// Windows' own stand-ins for a card.
std::optional<LUID> graphicsCard()
{
    std::optional<LUID> best;
    SIZE_T memory = 0;
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return best;
    for (UINT a = 0; SUCCEEDED(factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf())); ++a) {
        DXGI_ADAPTER_DESC1 card = {};
        if (FAILED(adapter->GetDesc1(&card)) || (card.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
            continue;
        ComPtr<IDXGIOutput> output;
        for (UINT o = 0; SUCCEEDED(adapter->EnumOutputs(o, output.ReleaseAndGetAddressOf())); ++o) {
            DXGI_OUTPUT_DESC desc = {};
            if (SUCCEEDED(output->GetDesc(&desc)) && desc.AttachedToDesktop && desc.DesktopCoordinates.left == 0
                && desc.DesktopCoordinates.top == 0)
                return card.AdapterLuid;
        }
        if (card.DedicatedVideoMemory > memory) {
            best = card.AdapterLuid;
            memory = card.DedicatedVideoMemory;
        }
    }
    return best;
}

// The display that is shown, or none. Belongs to the thread.
class Display
{
public:
    ~Display() { hide(); }

    bool isShown() const { return m_current != nullptr; }
    bool isSettling() const { return m_settled.isValid() && m_settled.elapsed() < kSettleMs; }

    bool show(const ViewRequest &view)
    {
        QElapsedTimer timer;
        timer.start();
        if (!m_driver.isOpen()) {
            if (!m_driver.open())
                return false;
            for (const Identity &identity : kIdentities)
                m_driver.remove(identity); // left over from a process that has just ended
            if (const std::optional<LUID> card = graphicsCard())
                m_driver.setRenderAdapter(*card);
        }
        const char *how = "arranged";
        const bool sameMode = m_current && m_view.width == view.width && m_view.height == view.height && m_view.refresh == view.refresh;
        bool ok = false;
        if (sameMode) {
            ok = isArranged(*m_current, view) || settle(*m_current, view, kArrivalMs);
        } else if (m_current && m_refusals < kRefusals) {
            // Windows does not take every size like that, or none at all, depending on its version.
            how = "resized";
            ok = m_driver.resize(*m_current, view) && settle(*m_current, view, kArrivalMs, kInPlaceMs);
            m_refusals = ok ? 0 : m_refusals + 1;
        }
        if (!ok && !sameMode) {
            how = m_current ? "replaced" : "added";
            ok = replace(view);
        }
        if (ok) {
            setScale(*m_current, view.scale);
            m_view = view;
            m_settled.start();
        }
        qInfo().noquote() << QString("Virtual display %1x%2 at %3 Hz, %4 %: %5 %6 in %7 ms")
                                 .arg(view.width).arg(view.height).arg(view.refresh).arg(view.scale)
                                 .arg(how, ok ? QString() : QString("failed")).arg(timer.elapsed());
        return ok;
    }

    void hide()
    {
        if (!m_driver.isOpen())
            return;
        for (const Identity &identity : kIdentities)
            m_driver.remove(identity);
        if (m_touched) {
            const auto isGone = [](const Identity &identity) { return !connectedDisplays(identity).own; };
            waitUntil(kGoneMs, [&] { return std::all_of(std::begin(kIdentities), std::end(kIdentities), isGone); });
            if (connectedDisplays(kIdentities[0]).others)
                restoreArrangement();
        }
        m_current = nullptr;
        m_touched = false;
        m_driver.close();
    }

    // Every kPingMs, or kWatchMs while it settles. False when the display is gone.
    bool keep()
    {
        if (!m_driver.ping())
            return false; // and the driver with it
        Layout active;
        if (!query(QDC_ONLY_ACTIVE_PATHS, active))
            return true;
        if (!activePath(active, *m_current) && !connectedDisplays(*m_current).own) {
            qWarning().noquote() << "The virtual display is gone. There are:" << describeDisplays();
            return false;
        }
        // For a moment Windows may still put the displays back to what it remembers. Later on it is
        // the user who changes something.
        if (isSettling() && !isArranged(*m_current, m_view)) {
            qInfo().noquote() << "Windows has rearranged the displays:" << describeDisplays();
            settle(*m_current, m_view, kPingMs);
        }
        return true;
    }

private:
    template <class Condition> bool waitUntil(int timeoutMs, Condition condition)
    {
        QElapsedTimer timer;
        timer.start();
        while (!condition()) {
            if (timer.elapsed() > timeoutMs)
                return false;
            m_driver.ping();
            Sleep(kPollMs);
        }
        return true;
    }

    // Arranges the displays until they stay like that. Gives up early when they have not been like
    // that once after firstMs.
    bool settle(const Identity &display, const ViewRequest &view, int timeoutMs, int firstMs = INT_MAX)
    {
        LONG result = ERROR_SUCCESS;
        int attempts = 0;
        bool seen = false;
        QElapsedTimer timer, stable;
        timer.start();
        while (timer.elapsed() < (seen ? timeoutMs : std::min(timeoutMs, firstMs))) {
            if (isArranged(display, view)) {
                seen = true;
                if (!stable.isValid())
                    stable.start();
                if (stable.elapsed() >= kStableMs)
                    return true;
            } else {
                stable.invalidate();
                m_touched = true;
                // Exactly like that first. With changes allowed, Windows may take another size.
                result = arrange(display, view, ++attempts % 4 == 0);
            }
            m_driver.ping();
            Sleep(kPollMs);
        }
        qWarning().noquote() << "The displays could not be arranged:" << result << "with" << describeDisplays();
        return false;
    }

    // Another display with the new size takes over before the old one goes, so the windows move
    // from one to the other.
    bool replace(const ViewRequest &view)
    {
        const Identity &next = m_current == &kIdentities[0] ? kIdentities[1] : kIdentities[0];
        FloofyDisplay::Added added = {};
        if (!m_driver.add(next, view, added)) {
            qWarning() << "The driver could not add a display:" << GetLastError();
            return false;
        }
        qInfo().noquote() << QString("Added \"%1\" as output %2 of card %3").arg(QString(next.driverName)).arg(added.target)
                                 .arg(added.adapter.LowPart, 0, 16);
        const bool arrived = waitUntil(kArrivalMs, [&] { return connectedDisplays(next).own.has_value(); });
        if (!arrived)
            qWarning().noquote() << "Windows does not know the new display. The ones it knows:" << describeDisplays();
        if (!arrived || !settle(next, view, kArrivalMs)) {
            m_driver.remove(next);
            return false;
        }
        const Identity *previous = m_current;
        m_current = &next;
        if (previous) {
            m_driver.remove(*previous);
            waitUntil(kGoneMs, [&] { return !connectedDisplays(*previous).own; });
            // To Windows this is another set of displays, for which it may remember something.
            return settle(next, view, kArrivalMs);
        }
        return true;
    }

    Driver m_driver;
    const Identity *m_current = nullptr;
    ViewRequest m_view; // of the current one
    bool m_touched = false; // the displays are not arranged as the user has them
    int m_refusals = 0;
    QElapsedTimer m_settled;
};

} // namespace

VirtualDisplay::VirtualDisplay(QObject *parent)
    : QObject(parent)
{
}

VirtualDisplay::~VirtualDisplay()
{
    if (!m_thread.joinable())
        return;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_one();
    m_thread.join();
}

bool VirtualDisplay::isInstalled()
{
    return !devicePath().empty();
}

void VirtualDisplay::show(const ViewRequest &view)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_wanted = view;
        m_hideAt.reset();
        m_changed = true;
    }
    if (!m_thread.joinable())
        m_thread = std::thread([this] { run(); });
    m_wake.notify_one();
}

void VirtualDisplay::hide(int afterMs)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (afterMs > 0) {
            if (!m_wanted)
                return;
            m_hideAt = Clock::now() + std::chrono::milliseconds(afterMs);
        } else {
            m_wanted.reset();
            m_hideAt.reset();
            m_changed = true;
        }
    }
    if (!m_thread.joinable())
        m_thread = std::thread([this] { run(); });
    m_wake.notify_one();
}

void VirtualDisplay::run()
{
    InputDesktop desktop;
    Display display;
    std::optional<ViewRequest> wanted;
    int attempts = 0;     // left to show it
    bool missing = false; // it is wanted, but the driver is not installed
    for (;;) {
        bool changed = false;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            const auto awaited = [this] { return m_stop || m_changed || (m_hideAt && Clock::now() >= *m_hideAt); };
            // Without a display and without a plan there is nothing to do.
            if (display.isShown() || attempts > 0 || missing || m_hideAt) {
                Clock::time_point until = Clock::now() + std::chrono::milliseconds(display.isSettling() ? kWatchMs : kPingMs);
                if (m_hideAt)
                    until = std::min(until, *m_hideAt);
                m_wake.wait_until(lock, until, awaited);
            } else {
                m_wake.wait(lock, [this] { return m_stop || m_changed || m_hideAt; });
            }
            if (m_stop)
                break;
            if (m_hideAt && Clock::now() >= *m_hideAt) {
                m_wanted.reset();
                m_hideAt.reset();
                m_changed = true;
            }
            changed = m_changed;
            m_changed = false;
            wanted = m_wanted;
        }

        if (changed || (missing && isInstalled())) {
            attempts = wanted ? kAttempts : 0;
            missing = false;
        }
        if (!wanted) {
            if (!changed)
                continue;
            desktop.follow();
            display.hide();
            emit statusChanged(isInstalled() ? DisplayStatus::Off : DisplayStatus::NotInstalled);
            continue;
        }
        if (attempts > 0) {
            if (!isInstalled()) {
                attempts = 0;
                missing = true;
                emit statusChanged(DisplayStatus::NotInstalled);
                continue;
            }
            // While a UAC prompt or the lock screen is up, only the service may change displays.
            const bool ok = desktop.follow() && display.show(*wanted);
            attempts = ok ? 0 : attempts - 1;
            if (ok)
                emit statusChanged(DisplayStatus::On);
            else if (attempts == 0)
                emit statusChanged(DisplayStatus::Failed);
            continue;
        }
        if (display.isShown()) {
            desktop.follow();
            if (!display.keep()) {
                display.hide();
                attempts = kAttempts;
            }
        }
    }
    desktop.follow();
}
