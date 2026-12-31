param(
    [string]$Executable = "$PSScriptRoot\..\build\usbipdadm.exe",
    [int]$ExistingProcessId = 0,
    [string]$FakeExecutable = "",
    [string]$ResultPath = ""
)

$ErrorActionPreference = "Stop"
$principal = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "Run this GUI test from an administrator PowerShell."
}

Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class GuiSmoke {
    [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
    public struct LogFont {
        public int Height, Width, Escapement, Orientation, Weight;
        public byte Italic, Underline, StrikeOut, CharacterSet, OutPrecision, ClipPrecision, Quality, PitchAndFamily;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string FaceName;
    }
    [DllImport("gdi32.dll", EntryPoint="GetObjectW", CharSet=CharSet.Unicode)]
    public static extern int GetFontObject(IntPtr font, int size, out LogFont description);
    [DllImport("user32.dll")]
    public static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32.dll")]
    public static extern int ReleaseDC(IntPtr window, IntPtr dc);
    [DllImport("gdi32.dll")]
    public static extern int GetDeviceCaps(IntPtr dc, int index);
    [DllImport("user32.dll")]
    public static extern bool SetProcessDPIAware();
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")]
    public static extern bool GetClientRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")]
    public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int width, int height, uint flags);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string cls, IntPtr name);
    [DllImport("user32.dll")]
    public static extern IntPtr SendMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll", EntryPoint="SendMessageW", CharSet=CharSet.Unicode)]
    public static extern IntPtr GetText(IntPtr window, uint message, IntPtr count, StringBuilder text);
    [DllImport("user32.dll")]
    public static extern IntPtr GetDlgItem(IntPtr window, int id);
    [DllImport("user32.dll")]
    public static extern bool IsWindowEnabled(IntPtr window);
    [DllImport("kernel32.dll")]
    public static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll")]
    public static extern IntPtr VirtualAllocEx(IntPtr process, IntPtr address, UIntPtr size, uint type, uint protect);
    [DllImport("kernel32.dll")]
    public static extern bool WriteProcessMemory(IntPtr process, IntPtr address, byte[] data, UIntPtr size, out UIntPtr written);
    [DllImport("kernel32.dll")]
    public static extern bool ReadProcessMemory(IntPtr process, IntPtr address, byte[] data, UIntPtr size, out UIntPtr read);
    [DllImport("kernel32.dll")]
    public static extern bool VirtualFreeEx(IntPtr process, IntPtr address, UIntPtr size, uint type);
    [DllImport("kernel32.dll")]
    public static extern bool CloseHandle(IntPtr handle);
    public static void CheckRow(int pid, IntPtr list, int row, bool check) {
        IntPtr process = OpenProcess(0x28, false, pid);
        if (process == IntPtr.Zero) throw new Exception("OpenProcess failed.");
        IntPtr memory = IntPtr.Zero;
        try {
            byte[] item = new byte[88];
            Array.Copy(BitConverter.GetBytes(check ? 0x2000 : 0x1000), 0, item, 12, 4);
            Array.Copy(BitConverter.GetBytes(0xF000), 0, item, 16, 4);
            memory = VirtualAllocEx(process, IntPtr.Zero, (UIntPtr)88, 0x3000, 4);
            UIntPtr written;
            if (memory == IntPtr.Zero || !WriteProcessMemory(process, memory, item, (UIntPtr)88, out written))
                throw new Exception("Write checkbox state failed.");
            SendMessage(list, 0x102B, (IntPtr)row, memory);
        } finally {
            if (memory != IntPtr.Zero) VirtualFreeEx(process, memory, UIntPtr.Zero, 0x8000);
            CloseHandle(process);
        }
    }
    public static string ReadText(int pid, IntPtr list, int index, int subitem, bool column) {
        IntPtr process = OpenProcess(0x38, false, pid);
        if (process == IntPtr.Zero) throw new Exception("OpenProcess failed.");
        IntPtr memory = IntPtr.Zero;
        try {
            memory = VirtualAllocEx(process, IntPtr.Zero, (UIntPtr)2136, 0x3000, 4);
            if (memory == IntPtr.Zero) throw new Exception("Allocate text memory failed.");
            byte[] item = new byte[88];
            Array.Copy(BitConverter.GetBytes(column && subitem != -1 ? 4 : 1), 0, item, 0, 4);
            Array.Copy(BitConverter.GetBytes(subitem), 0, item, 8, 4);
            Array.Copy(BitConverter.GetBytes(IntPtr.Add(memory, 88).ToInt64()), 0, item, column ? 16 : 24, 8);
            Array.Copy(BitConverter.GetBytes(1024), 0, item, column ? 24 : 32, 4);
            UIntPtr transferred;
            if (!WriteProcessMemory(process, memory, item, (UIntPtr)88, out transferred))
                throw new Exception("Write text request failed.");
            SendMessage(list, column ? 0x105Fu : 0x1073u, (IntPtr)index, memory);
            if (column && subitem == -1) {
                if (!ReadProcessMemory(process, memory, item, (UIntPtr)88, out transferred))
                    throw new Exception("Read column format failed.");
                return BitConverter.ToInt32(item, 4).ToString();
            }
            byte[] text = new byte[2048];
            if (!ReadProcessMemory(process, IntPtr.Add(memory, 88), text, (UIntPtr)2048, out transferred))
                throw new Exception("Read text failed.");
            return Encoding.Unicode.GetString(text).Split('\0')[0];
        } finally {
            if (memory != IntPtr.Zero) VirtualFreeEx(process, memory, UIntPtr.Zero, 0x8000);
            CloseHandle(process);
        }
    }
}
'@
[void][GuiSmoke]::SetProcessDPIAware()

function Test-ColumnFit([IntPtr]$List) {
    $client = New-Object GuiSmoke+Rect
    if (-not [GuiSmoke]::GetClientRect($List, [ref]$client)) { throw "Cannot read table client width." }
    $total = 0
    $widths = @()
    for ($column = 0; $column -lt 3; $column++) {
        $columnWidth = [GuiSmoke]::SendMessage($List, 0x101D, [IntPtr]$column, [IntPtr]::Zero).ToInt32()
        $widths += $columnWidth
        $total += $columnWidth
    }
    if ($total -ne $client.Right - $client.Left) {
        throw "Last column ends at $total, not the table right edge $($client.Right - $client.Left) (widths: $widths)."
    }
}

$process = $null
$fixture = ""
$originalProgramFiles = $env:ProgramW6432
$originalState = $env:USBIPD_TEST_STATE
$result = @{ passed = $false; message = "" }
try {
    if ($FakeExecutable) {
        $fixture = Join-Path (Split-Path (Resolve-Path $Executable)) ("gui-fixture-" + [Guid]::NewGuid().ToString())
        New-Item -ItemType Directory -Path (Join-Path $fixture "usbipd-win") | Out-Null
        Copy-Item -LiteralPath $FakeExecutable -Destination (Join-Path $fixture "usbipd-win\usbipd.exe")
        $env:ProgramW6432 = $fixture
        $env:USBIPD_TEST_STATE = Join-Path $fixture "state.json"
        @'
{"Devices":[
{"BusId":"2-3","Description":"Unshared","InstanceId":"USB\\VID_1234&PID_5678\\A","PersistedGuid":null,"ClientIPAddress":null,"IsForced":false},
{"BusId":"2-1","Description":"Attached","InstanceId":"USB\\VID_1234&PID_5678\\B","PersistedGuid":"12345678-1234-1234-1234-123456789abc","ClientIPAddress":"127.0.0.1","IsForced":false},
{"BusId":null,"Description":"Offline","InstanceId":"USB\\VID_1234&PID_5678\\C","PersistedGuid":"87654321-1234-1234-1234-123456789abc","ClientIPAddress":null,"IsForced":false}
]}
'@ | Set-Content -LiteralPath $env:USBIPD_TEST_STATE -Encoding ASCII
    }
    $process = if ($ExistingProcessId) {
        Get-Process -Id $ExistingProcessId
    } else {
        Start-Process -FilePath $Executable -PassThru
    }
    $deadline = [DateTime]::UtcNow.AddSeconds(40)
    $text = ""
    do {
        Start-Sleep -Milliseconds 200
        $process.Refresh()
        if ($process.HasExited) { throw "GUI exited early." }
        $window = $process.MainWindowHandle
        if ($window -ne [IntPtr]::Zero) {
            $status = [GuiSmoke]::FindWindowEx($window, [IntPtr]::Zero, "Static", [IntPtr]::Zero)
            $buffer = New-Object Text.StringBuilder 1024
            [void][GuiSmoke]::GetText($status, 0x0D, [IntPtr]1024, $buffer)
            $text = $buffer.ToString()
        }
    } while ($text -notmatch 'device\(s\)\.' -and [DateTime]::UtcNow -lt $deadline)
    if ($text -notmatch 'device\(s\)\.') {
        throw "GUI did not finish listing: '$text' (PID $($process.Id), window $window, status $status)."
    }

    $list = [GuiSmoke]::FindWindowEx($window, [IntPtr]::Zero, "SysListView32", [IntPtr]::Zero)
    $count = [GuiSmoke]::SendMessage($list, 0x1004, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
    $stateExecutable = if ($FakeExecutable) { Join-Path $fixture "usbipd-win\usbipd.exe" } else { "usbipd" }
    $liveDevices = @((& $stateExecutable state | ConvertFrom-Json).Devices)
    $expected = $liveDevices.Count
    if ($LASTEXITCODE -ne 0) { throw "usbipd state failed." }
    if ($count -ne $expected) { throw "GUI has $count rows; usbipd reports $expected." }
    for ($id = 101; $id -le 104; $id++) {
        if ([GuiSmoke]::GetDlgItem($window, $id) -ne [IntPtr]::Zero) {
            throw "A removed action button is still present."
        }
    }
    $style = [GuiSmoke]::SendMessage($list, 0x1037, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
    if (($style -band 4) -eq 0) { throw "List does not have row checkboxes." }
    $header = [GuiSmoke]::SendMessage($list, 0x101F, [IntPtr]::Zero, [IntPtr]::Zero)
    $dc = [GuiSmoke]::GetDC($window)
    try { $dpi = [GuiSmoke]::GetDeviceCaps($dc, 88) }
    finally { [void][GuiSmoke]::ReleaseDC($window, $dc) }
    if (-not $ExistingProcessId) {
        $bounds = New-Object GuiSmoke+Rect
        if (-not [GuiSmoke]::GetWindowRect($window, [ref]$bounds)) {
            throw "Cannot inspect the initial window size."
        }
        if ($bounds.Right - $bounds.Left -ne [int][Math]::Round(720 * $dpi / 96) -or
            $bounds.Bottom - $bounds.Top -ne [int][Math]::Round(360 * $dpi / 96)) {
            throw "Initial window size does not match the DPI-scaled minimum."
        }
    }
    $expectedHeight = -[int][Math]::Round(12 * $dpi / 96)
    foreach ($control in @($list, $status, $header)) {
        $font = [GuiSmoke]::SendMessage($control, 0x31, [IntPtr]::Zero, [IntPtr]::Zero)
        $description = New-Object GuiSmoke+LogFont
        if ([GuiSmoke]::GetFontObject($font, 92, [ref]$description) -ne 92) {
            throw "Cannot inspect the control font."
        }
        $expectedWeight = if ($control -eq $header) { 700 } else { 400 }
        if ($description.Height -ne $expectedHeight -or $description.Weight -ne $expectedWeight -or
            $description.FaceName -cne "Segoe UI") {
            throw "Expected 12-pixel Segoe UI at 100% scaling with bold headings only."
        }
    }
    if ([GuiSmoke]::SendMessage($header, 0x1200, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32() -ne 3) {
        throw "Expected only BIND, DEVICE, and STATE columns."
    }
    $columnNames = @("BIND", "DEVICE", "STATE")
    for ($i = 0; $i -lt $columnNames.Count; $i++) {
        if ([GuiSmoke]::ReadText($process.Id, $list, $i, 0, $true) -cne $columnNames[$i]) {
            throw "Unexpected column heading at index $i."
        }
    }
    for ($i = 0; $i -lt 3; $i++) {
        $format = [int][GuiSmoke]::ReadText($process.Id, $list, $i, -1, $true)
        if ((($format -band 0x100) -ne 0) -ne ($i -eq 2)) {
            throw "Only the STATE column should have the native fixed-width lock."
        }
    }
    for ($i = 0; $i -lt $count; $i++) {
        if ([GuiSmoke]::ReadText($process.Id, $list, $i, 0, $false) -ne "" -or
            [GuiSmoke]::ReadText($process.Id, $list, $i, 1, $false) -cne $liveDevices[$i].Description) {
            throw "Checkbox and device description are not in separate columns at row $i."
        }
        $state = [GuiSmoke]::SendMessage($list, 0x102C, [IntPtr]$i, [IntPtr]0xF000).ToInt32()
        $expectedState = if ($liveDevices[$i].PersistedGuid) { 0x2000 } else { 0x1000 }
        if ($state -ne $expectedState) { throw "Checkbox state differs from JSON at row $i." }
    }
    Test-ColumnFit $list
    foreach ($size in @(@(860, 500), @(1050, 620))) {
        if (-not [GuiSmoke]::SetWindowPos($window, [IntPtr]::Zero, 0, 0, $size[0], $size[1], 0x16)) {
            throw "Cannot resize the window."
        }
        Start-Sleep -Milliseconds 100
        Test-ColumnFit $list
    }
    $starts = @()
    $baseline = if ($FakeExecutable) { @(Get-Content ($env:USBIPD_TEST_STATE + ".times")).Count } else { 0 }
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    do {
        $buffer.Clear() | Out-Null
        [void][GuiSmoke]::GetText($status, 0x0D, [IntPtr]1024, $buffer)
        if ($buffer.ToString() -match "Refreshing") { throw "Refresh changed the status to Refreshing." }
        if ($FakeExecutable) {
            $starts = @(Get-Content ($env:USBIPD_TEST_STATE + ".times") | Select-Object -Skip $baseline)
        }
        Start-Sleep -Milliseconds 50
    } while ((-not $FakeExecutable -or $starts.Count -lt 3) -and [DateTime]::UtcNow -lt $deadline)
    if ($FakeExecutable -and $starts.Count -lt 3) {
        throw "Did not observe three automatic refreshes."
    }
    if ($FakeExecutable) {
        Start-Sleep -Milliseconds 400
        $times = @(Get-Content -LiteralPath ($env:USBIPD_TEST_STATE + ".times") | Select-Object -Last 3)
        for ($i = 1; $i -lt 3; $i++) {
            $interval = ([long]$times[$i] - [long]$times[$i - 1]) / 1000.0
            if ($interval -lt 2.5 -or $interval -gt 3.5) {
                throw "Automatic refresh interval was $interval seconds, expected 3."
            }
        }
    }
    $buffer.Clear() | Out-Null
    [void][GuiSmoke]::GetText($status, 0x0D, [IntPtr]1024, $buffer)
    if ($buffer.ToString() -notmatch 'device\(s\)\.') { throw "Automatic refresh failed." }
    for ($i = 0; $i -lt $count; $i++) {
        $state = [GuiSmoke]::SendMessage($list, 0x102C, [IntPtr]$i, [IntPtr]0xF000).ToInt32()
        $expectedState = if ($liveDevices[$i].PersistedGuid) { 0x2000 } else { 0x1000 }
        if ($state -ne $expectedState) { throw "Automatic refresh changed checkbox state at row $i." }
    }
    if ($FakeExecutable) {
        # Rapid opposite choices must serialize, even while a state call is active.
        [GuiSmoke]::CheckRow($process.Id, $list, 0, $true)
        [GuiSmoke]::CheckRow($process.Id, $list, 0, $false)
        $deadline = [DateTime]::UtcNow.AddSeconds(5)
        do {
            Start-Sleep -Milliseconds 50
            $log = @(Get-Content -LiteralPath ($env:USBIPD_TEST_STATE + ".log"))
        } while (($log -notcontains "bind" -or $log -notcontains "unbind") -and [DateTime]::UtcNow -lt $deadline)
        if ($log -notcontains "bind" -or $log -notcontains "unbind") {
            throw "Checkbox toggles did not issue bind and unbind."
        }
        Start-Sleep -Milliseconds 500
        $state = [GuiSmoke]::SendMessage($list, 0x102C, [IntPtr]0, [IntPtr]0xF000).ToInt32()
        if ($state -ne 0x1000) { throw "Rapid unbind did not restore unchecked state." }
        $beforeTick = @(Get-Content ($env:USBIPD_TEST_STATE + ".times")).Count
        $deadline = [DateTime]::UtcNow.AddSeconds(5)
        do {
            Start-Sleep -Milliseconds 50
            $afterTick = @(Get-Content ($env:USBIPD_TEST_STATE + ".times")).Count
        } while ($afterTick -le $beforeTick -and [DateTime]::UtcNow -lt $deadline)
        if ($afterTick -le $beforeTick) { throw "Did not observe the next refresh before unbinding." }
        Start-Sleep -Milliseconds 300
        $stateCalls = @(Get-Content ($env:USBIPD_TEST_STATE + ".times")).Count
        [GuiSmoke]::CheckRow($process.Id, $list, 2, $false)
        $deadline = [DateTime]::UtcNow.AddSeconds(5)
        do {
            Start-Sleep -Milliseconds 50
            $log = @(Get-Content -LiteralPath ($env:USBIPD_TEST_STATE + ".log"))
        } while (@($log | Where-Object { $_ -eq "unbind" }).Count -lt 2 -and [DateTime]::UtcNow -lt $deadline)
        if (@($log | Where-Object { $_ -eq "unbind" }).Count -ne 2) { throw "Offline checkbox did not unbind." }
        Start-Sleep -Milliseconds 300
        $rows = [GuiSmoke]::SendMessage($list, 0x1004, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
        if ($rows -ne 3) { throw "Unbind removed the device before the scheduled refresh." }
        if (@(Get-Content ($env:USBIPD_TEST_STATE + ".times")).Count -ne $stateCalls) {
            throw "Unbind triggered an immediate state query."
        }
        $state = [GuiSmoke]::SendMessage($list, 0x102C, [IntPtr]2, [IntPtr]0xF000).ToInt32()
        if ($state -ne 0x1000 -or
            [GuiSmoke]::ReadText($process.Id, $list, 2, 2, $false) -cne "Disconnected (not shared)") {
            throw "Unbound row was not updated in place."
        }
        $deadline = [DateTime]::UtcNow.AddSeconds(5)
        do {
            Start-Sleep -Milliseconds 50
            $rows = [GuiSmoke]::SendMessage($list, 0x1004, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
        } while ($rows -ne 2 -and [DateTime]::UtcNow -lt $deadline)
        if ($rows -ne 2) { throw "Scheduled refresh did not remove the absent unbound device." }
        $fixtureState = Get-Content -LiteralPath $env:USBIPD_TEST_STATE -Raw | ConvertFrom-Json
        $fixtureState.Devices = @($fixtureState.Devices | Select-Object -First 1)
        $fixtureState | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $env:USBIPD_TEST_STATE -Encoding ASCII
        $deadline = [DateTime]::UtcNow.AddSeconds(5)
        do {
            Start-Sleep -Milliseconds 50
            $rows = [GuiSmoke]::SendMessage($list, 0x1004, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
        } while ($rows -ne 1 -and [DateTime]::UtcNow -lt $deadline)
        if ($rows -ne 1) { throw "Automatic refresh did not remove a device missing from state." }
        if ([GuiSmoke]::ReadText($process.Id, $list, 0, 1, $false) -cne "Unshared") {
            throw "Automatic refresh removed the wrong device."
        }
        $fixtureState.Devices = @()
        $fixtureState | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $env:USBIPD_TEST_STATE -Encoding ASCII
        $deadline = [DateTime]::UtcNow.AddSeconds(5)
        do {
            Start-Sleep -Milliseconds 50
            $rows = [GuiSmoke]::SendMessage($list, 0x1004, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
        } while ($rows -ne 0 -and [DateTime]::UtcNow -lt $deadline)
        if ($rows -ne 0) { throw "Empty state did not clear the table." }
        $fixtureState.Devices = @(1..40 | ForEach-Object {
            @{ BusId = "4-$_"; Description = "Sizing device $_"; InstanceId = "USB\SIZING\$_";
               PersistedGuid = $null; ClientIPAddress = $null; IsForced = $false }
        })
        $fixtureState | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $env:USBIPD_TEST_STATE -Encoding ASCII
        $deadline = [DateTime]::UtcNow.AddSeconds(5)
        do {
            Start-Sleep -Milliseconds 50
            $rows = [GuiSmoke]::SendMessage($list, 0x1004, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
        } while ($rows -ne 40 -and [DateTime]::UtcNow -lt $deadline)
        if ($rows -ne 40) { throw "Sizing fixture did not load." }
        Test-ColumnFit $list
        $active = 0
        foreach ($event in (Get-Content ($env:USBIPD_TEST_STATE + ".events"))) {
            if ($event -eq "start") { $active++ } else { $active-- }
            if ($active -lt 0 -or $active -gt 1) { throw "Fake usbipd calls overlapped." }
        }
        if ($active -ne 0) { throw "Fake usbipd call did not finish." }
    }
    [void][GuiSmoke]::SendMessage($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
    if (-not $process.WaitForExit(5000)) { throw "GUI did not close." }
    if ($null -ne $process.ExitCode -and $process.ExitCode -ne 0) {
        throw "GUI exit code: $($process.ExitCode)"
    }
    $result.passed = $true
    $result.message = "GUI smoke passed: initial window matches DPI-scaled minimum; 12-pixel Segoe UI with bold headers; STATE divider locked; columns fit the table right edge; checkboxes match sharing state; quiet status; clean close."
    if ($FakeExecutable) {
        $result.message += " Fake device tests passed: 3-second timer, unbind retains its row until scheduled refresh without an immediate state query, rapid toggles, removal of missing devices, empty-table refresh, and non-overlapping calls."
    }
} catch {
    $result.message = $_.Exception.Message
} finally {
    if ($process) {
        $process.Refresh()
        if (-not $process.HasExited) { Stop-Process -Id $process.Id }
    }
    $env:ProgramW6432 = $originalProgramFiles
    $env:USBIPD_TEST_STATE = $originalState
    if ($fixture) {
        Remove-Item -LiteralPath (Join-Path $fixture "usbipd-win\usbipd.exe")
        Remove-Item -LiteralPath (Join-Path $fixture "usbipd-win")
        Remove-Item -LiteralPath (Join-Path $fixture "state.json")
        if (Test-Path (Join-Path $fixture "state.json.log")) {
            Remove-Item -LiteralPath (Join-Path $fixture "state.json.log")
        }
        if (Test-Path (Join-Path $fixture "state.json.times")) {
            Remove-Item -LiteralPath (Join-Path $fixture "state.json.times")
        }
        if (Test-Path (Join-Path $fixture "state.json.events")) {
            Remove-Item -LiteralPath (Join-Path $fixture "state.json.events")
        }
        Remove-Item -LiteralPath $fixture
    }
    if ($ResultPath) { $result | ConvertTo-Json | Set-Content -LiteralPath $ResultPath }
}

$result.message
if (-not $result.passed) { exit 1 }
