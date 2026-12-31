# USB/IP Device Manager

Native C++17 Win32 GUI for listing, binding, and unbinding devices with
[usbipd-win](https://github.com/dorssel/usbipd-win). No Qt or .NET GUI runtime.
Includes an original blue-and-white USB icon embedded in the executable.
The icon contains 16 through 256 pixel images for Explorer, the taskbar, and
the window title. Regenerate it with `resources\generate-icon.ps1`.

## Build with MSYS2 UCRT64

Install usbipd-win separately, then open the **MSYS2 UCRT64** terminal:

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-nlohmann-json
cd 'C:\DEV\usbipdadm'
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Launch `build\usbipdadm.exe` from Explorer and accept the administrator/UAC
prompt. The window opens at its minimum size: 720 x 360 pixels at 100% scaling,
scaled with display DPI. The MinGW build statically links its C++ runtime, so MSYS2 DLLs do not
need to accompany the executable. Windows system DLLs are still required.

## Usage

- Device state refreshes automatically every **3 seconds** using `usbipd state`.
  Each refresh replaces the table with the JSON array in its original order,
  without sorting. Devices absent from the new output are removed.
- The table columns are **BIND**, **DEVICE**, and **STATE**.
  Text uses Segoe UI at 12 pixels at 100% scaling, scaled with display DPI,
  with bold column headings.
  The STATE column's right divider cannot be dragged or double-clicked to
  resize it. DEVICE fills the available width so STATE stays flush with the
  table's right edge.
  Each row has a separate **BIND** checkbox column:
  checked means shared. **Check** to bind;
  **uncheck** to unbind. Changes execute immediately without confirmation.
  Mouse clicks and the Space key toggle the checkbox.
- Disconnected persisted devices are unbound by GUID. They disappear from the
  table on the next scheduled refresh if usbipd no longer includes them.
  Unbinding updates the checkbox and state in place without removing the row
  or issuing an immediate state query.

usbipd.exe is discovered automatically in the standard installation directory
or PATH; no file selection is required.

Unbinding an attached device immediately
disconnects its remote client and can interrupt transfers. Binding does not
attach a device to WSL or another client; use usbipd's attach command separately.
Force binding and attach/detach are intentionally not exposed.

The application requires administrator privileges at startup because bind and
unbind need elevation. Only use a trusted installed `usbipd.exe`: it will
run elevated. Commands use `CreateProcessW`, not a shell, and run on a worker
thread with captured diagnostics and a 30-second timeout per command.
Wait for a running operation before closing the window. A successful bind
is followed by a fresh device query; unbind waits for the next scheduled refresh.
A failed query clears the stale list.
Automatic refresh skips ticks while a command or dialog is active and preserves
the selected device. Automatic-refresh errors appear in the status bar without
repeated error dialogs.
There are no manual Refresh, Bind, or Unbind buttons and no "Refreshing" status
message. Checkbox requests during a call are queued, with the latest queued
choice per device taking precedence. A single worker runs commands serially,
so usbipd calls do not race. Refresh updates checkboxes without issuing commands.

Requires usbipd-win with the `state` JSON command (tested with 5.3.0).
The application does not start/install the usbipd service or change firewall
configuration.

Tests exercise JSON parsing, device eligibility, command selection, argument
quoting, stdout/stderr capture, failures, and timeouts without changing any USB
devices. For an additional read-only test against the installed usbipd:

```powershell
.\build\usbipd_tests.exe --live
```

An optional real GUI smoke test checks the device row count, checkbox states,
removed action buttons, 3-second automatic refresh, and clean shutdown without
mutating devices. Run it from an
**administrator PowerShell**:

```powershell
.\tests\gui_smoke.ps1
```

To exercise checkbox bind/unbind, rapid opposite toggles, removal of missing
devices, and command serialization without modifying real USB devices:

```powershell
.\tests\gui_smoke.ps1 -FakeExecutable .\build\fake_usbipd.exe
```

## License

MIT; see [LICENSE](LICENSE). The original icon is covered by the same license.
The bundled JSON library's MIT notice is in [THIRD_PARTY_LICENSES](THIRD_PARTY_LICENSES).

## GitHub releases

Release versions follow [Semantic Versioning 2.0.0](https://semver.org/).
Tags use `MAJOR.MINOR.PATCH` without a prefix, with
optional `-prerelease` and `+build.metadata` suffixes. Core numbers and purely
numeric prerelease identifiers cannot have leading zeroes; build metadata can.
Use PATCH for compatible fixes, MINOR for compatible additions, and MAJOR for
breaking changes.

After pushing this project to GitHub, push a version tag to build and publish:

```powershell
git tag 1.0.0
git push origin 1.0.0
```

The Release workflow builds Windows x64 with MSYS2 UCRT64, runs the unit tests,
and publishes a ZIP containing `usbipdadm.exe`, README, and license notices,
including the JSON and statically linked MinGW runtime licenses, plus a SHA-256
checksum. It does not bundle usbipd-win, which must be installed
on the destination computer. CI tests do not need usbipd-win or real USB devices.
Tags such as `1.0.0-rc.1` or `1.0.0-rc.1+build.7` create prereleases.
Build metadata alone, such as `1.0.0+build-7`, does not create a prerelease.

You can also run Release manually from the Actions tab with an existing version
tag. Published releases are not overwritten: use a new version tag for changed
contents, and do not move existing release tags. The build job has
read-only repository permission; only the publish job can write releases.
