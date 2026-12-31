# Repository instructions

## Build, test, and lint

This is a Windows-only C++17 Win32 application. Use MSYS2 **UCRT64** with
CMake 3.24+ and Ninja. Install the build dependencies in the UCRT64 terminal:

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-nlohmann-json
```

Run commands from the repository root. In PowerShell with the standard MSYS2
installation:

```powershell
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The same CMake/CTest commands work in the UCRT64 terminal. The output is
`build\usbipdadm.exe`. Close a running instance before rebuilding: its elevated
process locks the executable and otherwise causes a linker permission error.

Run the single named CTest test, or its executable directly:

```powershell
ctest --test-dir build -R '^client$' --output-on-failure
ctest --test-dir build -R '^release_tags$' --output-on-failure
.\build\usbipd_tests.exe
```

`client` covers parsing, eligibility, command selection, quoting, subprocess
output/exit codes, and timeouts. It needs neither usbipd-win nor USB hardware.
`release_tags` runs `tests\release_tests.ps1` to check strict SemVer tag syntax
and prerelease classification using the shared release validator.
For an additional read-only check against an installed usbipd-win:

```powershell
.\build\usbipd_tests.exe --live
```

Run GUI checks from an **administrator PowerShell**:

```powershell
.\tests\gui_smoke.ps1 -FakeExecutable .\build\fake_usbipd.exe
.\tests\gui_smoke.ps1
```

Prefer the fake-device command for testing mutations. It redirects executable
discovery through a temporary `ProgramW6432` directory, stores fixture state in
`USBIPD_TEST_STATE`, and tests actual checkbox operations without touching real
devices. The second command checks the real device display without mutations.
The GUI harness uses x64 Win32 structure layouts and makes itself DPI-aware.

CMake enables `-Wall -Wextra -Wpedantic -Werror` for GNU/Clang; compilation is
the C++ warning check. For workflow changes, with actionlint installed:

```powershell
actionlint -shellcheck= -pyflakes= .github\workflows\release.yml
```

## Architecture

- `usbipd_client` is the static library implemented by `src\usbipd.cpp` and
  exposed through `src\usbipd.h`. It owns the device model, JSON decoding via
  nlohmann/json, executable discovery, argument validation/quoting, and Win32
  process execution. Errors propagate as exceptions to the GUI worker.
- `src\main.cpp` owns the native window and `Application` state. Windows
  messages drive the UI; a worker returns a `Completion` through `WM_APP + 1`.
  Only the UI thread changes controls, the device snapshot, and request queues.
  `pending` and `desiredBindings` track the latest queued checkbox choice per
  device. One joined worker serializes usbipd calls; timer ticks skip busy work.
- Resources embed the original icon and a manifest requiring administrator
  privileges, Common Controls v6, and system-DPI awareness. The application
  controls sharing through the separately installed usbipd-win executable.
- `tests\client_tests.cpp` also launches itself to exercise subprocess behavior.
  `tests\fake_usbipd.cpp` implements file-backed state/bind/unbind commands,
  recording calls and timing for the PowerShell GUI integration harness.

## Behavior and code conventions

- Use `usbipd state` JSON, not formatted `usbipd list` output. Preserve the
  `Devices` array order. Each successful refresh replaces the entire snapshot:
  missing devices disappear and an empty array clears the table.
- Refresh runs every **3000 ms**. Successful **bind** queries state immediately.
  Successful **unbind** updates the existing row's sharing fields and checkbox
  in place, without querying state or removing the row; the next scheduled
  refresh reconciles it with JSON. Keep these two completion paths distinct.
- Identify devices and queued requests by `InstanceId`, not a row index or
  BUSID. Selection is restored by that identity after replacing the table.
  Resolve queued actions against the latest snapshot before executing them.
- The BIND checkbox represents shared state, including attached devices.
  Validate eligibility using `Device::canBind()` / `canUnbind()` and construct
  commands with `actionArguments()`. Connected devices use `--busid`;
  disconnected persisted devices use `unbind --guid`. BUSID, GUID, and client IP
  remain model fields even though they are not separate visible columns.
- Guard programmatic checkbox changes with `rebuilding`; list-view
  `LVN_ITEMCHANGED` notifications must not turn refreshes into bind/unbind calls.
  Rapid choices are coalesced per queued device, while calls remain serialized.
- The UI has only **BIND**, **DEVICE**, and **STATE** columns. Checkbox changes
  execute without confirmation; retain automatic-only refresh and quiet refresh
  status. Automatic-refresh errors go to the status text; failed operations
  clear stale state/queued choices before allowing further mutations.
- Use Unicode Win32 `W` APIs and `std::wstring` for the UI/arguments; decode
  usbipd UTF-8 through `fromUtf8()`. `run()` passes an explicit executable to
  `CreateProcessW`, captures both streams, caps output at 4 MiB, and uses a
  kill-on-close job with a 30-second default timeout. Preserve these boundaries
  when changing command execution.
- `Application::px()` scales pixel values from 96 DPI. Segoe UI is **12 pixels
  at 100% scaling**, not 12 points; headings use a separate bold font. Initial
  and minimum outer window sizes both use DPI-scaled **720 x 360**. STATE uses
  `LVCFMT_FIXED_WIDTH`; DEVICE fills the remaining client width through
  `fitColumns()`, including after scrollbar changes.

## Resources and releases

Regenerate the committed multi-resolution icon with
`.\resources\generate-icon.ps1`; `resources\app.rc` embeds it using the ID from
`resources\resource.h`. Keep the manifest's elevation and DPI settings consistent
with the GUI and its tests.

MinGW links the application and test C++ runtimes statically. The distributable
application is the single EXE, with Windows system DLLs and installed usbipd-win
as runtime requirements. Preserve static linking when changing CMake targets.

`.github\workflows\release.yml` builds/tests with UCRT64 for existing unprefixed
SemVer 2.0.0 tags (such as `1.0.0`) and supports manual runs for an existing tag. The shared
validator in `.github\scripts\validate-release-tag.ps1` supports prerelease and
build metadata, rejects invalid leading zeroes, and determines prerelease status
from the prerelease component rather than hyphens in metadata.
It publishes an x64 ZIP plus SHA-256 checksum; published releases and their tags
must not be overwritten. Build permissions are read-only; publishing alone has `contents: write`.
Release archives include README, the project's MIT license, third-party notices,
and license files collected from the installed JSON/MinGW runtime packages.
Generated `build`, `dist`, and local IDE outputs are excluded by `.gitignore`.
