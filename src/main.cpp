#include "usbipd.h"
#include "resource.h"

#include <commctrl.h>
#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <thread>
#include <exception>

namespace {
constexpr UINT completedMessage = WM_APP + 1;
constexpr UINT_PTR refreshTimerId = 1;
constexpr UINT refreshIntervalMs = 3000;
constexpr int minimumWindowWidth = 720, minimumWindowHeight = 360;

struct BindingRequest {
    std::wstring instanceId;
    bool bind;
};

struct Completion {
    std::vector<usbipd::Device> devices;
    std::wstring message;
    std::wstring error;
    bool refreshed = false;
    bool unbound = false;
    bool automatic = false;
    std::wstring instanceId;
};

struct Application {
    HWND window = nullptr, list = nullptr, status = nullptr;
    HFONT font = nullptr, headerFont = nullptr;
    std::wstring executable;
    std::vector<usbipd::Device> devices;
    std::thread worker;
    std::deque<BindingRequest> pending;
    std::map<std::wstring, bool> desiredBindings;
    bool busy = false;
    bool dialogOpen = false;
    bool rebuilding = false;
    int scale = 96;

    ~Application() {
        if (worker.joinable()) worker.join();
        if (font) DeleteObject(font);
        if (headerFont) DeleteObject(headerFont);
    }

    int px(int value) const { return MulDiv(value, scale, 96); }

    const usbipd::Device* selected() const {
        const int index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (index < 0 || static_cast<size_t>(index) >= devices.size()) return nullptr;
        return &devices[index];
    }

    HWND control(const wchar_t* type, const wchar_t* text, DWORD style, int id = 0) {
        HWND child = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style,
                                     0, 0, 0, 0, window,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                     GetModuleHandleW(nullptr), nullptr);
        if (!child) throw std::runtime_error("Unable to create a window control.");
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return child;
    }

    void create() {
        HDC dc = GetDC(window);
        scale = GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(window, dc);
        const int fontHeight = -px(12);
        font = CreateFontW(fontHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        headerFont = CreateFontW(fontHeight, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        if (!font || !headerFont) throw std::runtime_error("Unable to create window fonts.");
        list = control(WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL |
                       LVS_SHOWSELALWAYS | WS_TABSTOP | WS_BORDER);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER |
                                         LVS_EX_CHECKBOXES);
        const wchar_t* names[] = {L"BIND", L"DEVICE", L"STATE"};
        const int widths[] = {60, 420, 180};
        for (int i = 0; i < 3; ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            column.fmt = i == 2 ? LVCFMT_FIXED_WIDTH : LVCFMT_LEFT;
            column.pszText = const_cast<wchar_t*>(names[i]);
            column.cx = px(widths[i]);
            ListView_InsertColumn(list, i, &column);
        }
        SendMessageW(ListView_GetHeader(list), WM_SETFONT,
                     reinterpret_cast<WPARAM>(headerFont), TRUE);
        status = control(L"STATIC", L"Ready", SS_LEFT);
        if (!SetTimer(window, refreshTimerId, refreshIntervalMs, nullptr))
            throw std::runtime_error("Unable to start the refresh timer.");
        executable = usbipd::findExecutable();
        if (executable.empty())
            SetWindowTextW(status, L"usbipd.exe not found. Install usbipd-win or add it to PATH, then restart.");
        else
            start({});
    }

    void layout(int width, int height) {
        const int margin = px(12);
        MoveWindow(list, margin, margin, width - 2 * margin, height - px(54), TRUE);
        MoveWindow(status, margin, height - px(32), width - 2 * margin, px(24), TRUE);
        fitColumns();
    }

    void fitColumns() {
        for (int pass = 0; pass < 2; ++pass) {
            RECT client{};
            GetClientRect(list, &client);
            const int available = client.right - client.left -
                                  ListView_GetColumnWidth(list, 0) -
                                  ListView_GetColumnWidth(list, 2);
            ListView_SetColumnWidth(list, 1, std::max(px(180), available));
        }
    }

    void start(std::vector<std::wstring> action, bool automatic = false,
               std::wstring instanceId = {}) {
        if (executable.empty()) return;
        if (busy) return;
        if (worker.joinable()) worker.join();
        busy = true;
        if (!action.empty()) SetWindowTextW(status, L"Updating device...");
        const auto exe = executable;
        const HWND target = window;
        try {
            worker = std::thread([exe, target, automatic, action = std::move(action),
                                  instanceId = std::move(instanceId)] {
                auto result = std::make_unique<Completion>();
                result->automatic = automatic;
                result->instanceId = instanceId;
                try {
                    if (!action.empty()) {
                        auto command = usbipd::run(exe, action);
                        if (command.exitCode != 0)
                            throw std::runtime_error("usbipd exited with code " +
                                std::to_string(command.exitCode) + ":\n" + command.output);
                        result->message = action[0] == L"bind" ? L"Device bound." : L"Device unbound.";
                        result->unbound = action[0] == L"unbind";
                    }
                    if (!result->unbound) {
                        auto state = usbipd::run(exe, {L"state"});
                        if (state.exitCode != 0)
                            throw std::runtime_error("usbipd state failed:\n" + state.output);
                        result->devices = usbipd::parseState(state.output);
                        result->refreshed = true;
                    }
                } catch (const std::exception& error) {
                    try { result->error = usbipd::fromUtf8(error.what()); }
                    catch (...) { result->error = L"usbipd failed (invalid diagnostic encoding)."; }
                }
                if (PostMessageW(target, completedMessage, 0,
                                 reinterpret_cast<LPARAM>(result.get())))
                    result.release();
            });
        } catch (const std::exception&) {
            busy = false;
            pending.clear();
            desiredBindings.clear();
            restoreChecks();
            SetWindowTextW(status, L"Unable to start the command worker.");
        }
    }

    void complete(std::unique_ptr<Completion> result) {
        if (worker.joinable()) worker.join();
        std::wstring selection;
        if (const auto* device = selected()) selection = device->instanceId;
        if (!result->instanceId.empty()) {
            const bool queued = std::any_of(pending.begin(), pending.end(), [&](const BindingRequest& request) {
                return request.instanceId == result->instanceId;
            });
            if (!queued) desiredBindings.erase(result->instanceId);
        }
        rebuilding = true;
        if (result->unbound) {
            for (size_t i = 0; i < devices.size(); ++i) {
                auto& device = devices[i];
                if (device.instanceId != result->instanceId) continue;
                device.persistedGuid.clear();
                device.clientIp.clear();
                device.forced = false;
                const auto desired = desiredBindings.find(device.instanceId);
                ListView_SetCheckState(list, static_cast<int>(i),
                                       desired != desiredBindings.end() && desired->second);
                auto state = device.state();
                ListView_SetItemText(list, static_cast<int>(i), 2, state.data());
                break;
            }
        } else if (result->refreshed) {
            devices = std::move(result->devices);
            ListView_DeleteAllItems(list);
            for (size_t i = 0; i < devices.size(); ++i) {
                const auto& device = devices[i];
                LVITEMW item{};
                item.mask = LVIF_TEXT;
                item.iItem = static_cast<int>(i);
                item.pszText = const_cast<wchar_t*>(L"");
                const int row = ListView_InsertItem(list, &item);
                const auto desired = desiredBindings.find(device.instanceId);
                ListView_SetCheckState(list, row, desired == desiredBindings.end() ?
                                       device.canUnbind() : desired->second);
                const std::wstring values[] = {device.description, device.state()};
                for (int col = 1; col < 3; ++col)
                    ListView_SetItemText(list, row, col,
                                        const_cast<wchar_t*>(values[col - 1].c_str()));
                if (!selection.empty() && selection == device.instanceId)
                    ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED,
                                         LVIS_SELECTED | LVIS_FOCUSED);
            }
        } else {
            // Do not allow a second mutation against an out-of-date snapshot.
            devices.clear();
            ListView_DeleteAllItems(list);
            pending.clear();
            desiredBindings.clear();
        }
        fitColumns();
        rebuilding = false;
        busy = false;
        if (!result->error.empty()) {
            const auto text = result->message.empty() ? result->error :
                              result->message + L"\nRefresh failed:\n" + result->error;
            if (result->automatic) {
                SetWindowTextW(status, (L"Auto-refresh failed: " + text).c_str());
            } else {
                SetWindowTextW(status, L"Command failed. Refresh before retrying.");
                dialogOpen = true;
                MessageBoxW(window, text.c_str(), L"usbipd error", MB_OK | MB_ICONERROR);
                dialogOpen = false;
            }
        } else {
            const auto text = result->message + (result->message.empty() ? L"" : L" ") +
                              std::to_wstring(devices.size()) + L" device(s).";
            SetWindowTextW(status, text.c_str());
        }
        nextBinding();
    }

    void restoreChecks() {
        rebuilding = true;
        for (size_t i = 0; i < devices.size(); ++i) {
            const auto desired = desiredBindings.find(devices[i].instanceId);
            ListView_SetCheckState(list, static_cast<int>(i), desired == desiredBindings.end() ?
                                   devices[i].canUnbind() : desired->second);
        }
        rebuilding = false;
    }

    void nextBinding() {
        if (busy) return;
        while (!pending.empty()) {
            const auto request = pending.front();
            pending.pop_front();
            const auto device = std::find_if(devices.begin(), devices.end(), [&](const usbipd::Device& item) {
                return item.instanceId == request.instanceId;
            });
            if (device != devices.end() && (request.bind ? device->canBind() : device->canUnbind())) {
                start(usbipd::actionArguments(*device, request.bind), false, request.instanceId);
                return;
            }
            desiredBindings.erase(request.instanceId);
        }
        restoreChecks();
    }

    void checkboxChanged(const NMLISTVIEW& change) {
        if (rebuilding || !(change.uChanged & LVIF_STATE) ||
            (change.uOldState & LVIS_STATEIMAGEMASK) == (change.uNewState & LVIS_STATEIMAGEMASK) ||
            change.iItem < 0 || static_cast<size_t>(change.iItem) >= devices.size()) return;
        const auto& device = devices[change.iItem];
        const bool checked = (change.uNewState & LVIS_STATEIMAGEMASK) == INDEXTOSTATEIMAGEMASK(2);
        if (executable.empty() || device.instanceId.empty() ||
            (!device.canBind() && !device.canUnbind())) {
            restoreChecks();
            SetWindowTextW(status, L"This disconnected device cannot be bound.");
            return;
        }
        desiredBindings[device.instanceId] = checked;
        const auto queued = std::find_if(pending.begin(), pending.end(), [&](const BindingRequest& request) {
            return request.instanceId == device.instanceId;
        });
        if (queued == pending.end()) pending.push_back({device.instanceId, checked});
        else queued->bind = checked;
        nextBinding();
    }
};

LRESULT CALLBACK windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<Application*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        app->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
    case WM_CREATE:
        try { app->create(); }
        catch (...) { return -1; }
        return 0;
    case WM_SIZE:
        app->layout(LOWORD(lParam), HIWORD(lParam));
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize = {app->px(minimumWindowWidth), app->px(minimumWindowHeight)};
        return 0;
    }
    case WM_TIMER:
        if (wParam == refreshTimerId && !app->busy && !app->dialogOpen &&
            !app->executable.empty())
            app->start({}, true);
        return 0;
    case WM_NOTIFY:
        if (reinterpret_cast<NMHDR*>(lParam)->hwndFrom == app->list &&
            reinterpret_cast<NMHDR*>(lParam)->code == LVN_ITEMCHANGED)
            app->checkboxChanged(*reinterpret_cast<NMLISTVIEW*>(lParam));
        return 0;
    case completedMessage:
        app->complete(std::unique_ptr<Completion>(reinterpret_cast<Completion*>(lParam)));
        return 0;
    case WM_CLOSE:
        if (app->busy) {
            SetWindowTextW(app->status, L"Please wait for the current command (30 second timeout).");
            return 0;
        }
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        KillTimer(window, refreshTimerId);
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 1;
    Application app;
    HDC dc = GetDC(nullptr);
    app.scale = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = windowProcedure;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = L"UsbipdAdminWindow";
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_USBIPDADM));
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    if (!RegisterClassW(&windowClass)) return 1;
    HWND window = CreateWindowExW(0, windowClass.lpszClassName, L"USB/IP Device Manager",
                                  WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                  app.px(minimumWindowWidth), app.px(minimumWindowHeight),
                                  nullptr, nullptr, instance, &app);
    if (!window) {
        MessageBoxW(nullptr, L"Unable to create USB/IP Device Manager.", L"Error", MB_ICONERROR);
        return 1;
    }
    ShowWindow(window, show);
    MSG message{};
    int status;
    while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return status == -1 ? 1 : static_cast<int>(message.wParam);
}
