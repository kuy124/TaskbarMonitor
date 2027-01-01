param(
    [string]$Executable,
    [int]$AppProcessId,
    [switch]$SelfTest,
    [switch]$Manual
)

$ErrorActionPreference = 'Stop'

function ConvertTo-ReleaseVersion([string]$Tag) {
    if ($Tag -notmatch '^v?(\d+)\.(\d+)\.(\d+)$') { throw 'Invalid release version' }
    return [version]($Tag.TrimStart('v') + '.0')
}

function Get-UpdateAsset($Release) {
    $version = ConvertTo-ReleaseVersion $Release.tag_name
    if ($Release.draft -or $Release.prerelease) { throw 'Not a stable release' }
    $name = 'TaskbarMonitor.' + $version.ToString(3) + '.zip'
    $assets = @($Release.assets | Where-Object { $_.name -ceq $name })
    if ($assets.Count -ne 1) { throw 'Expected one release ZIP' }
    $asset = $assets[0]
    $expectedUrl = 'https://github.com/kuy124/TaskbarMonitor/releases/download/' + $Release.tag_name + '/' + $name
    if ($asset.browser_download_url -cne $expectedUrl) { throw 'Unexpected download URL' }
    if ($asset.digest -cnotmatch '^sha256:[a-f0-9]{64}$') { throw 'Release has no SHA-256 digest' }
    if ($asset.size -le 0 -or $asset.size -gt 50MB) { throw 'Unexpected download size' }
    return $asset
}

function Expand-Update([string]$ZipPath, [string]$Destination, [version]$Version) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead($ZipPath)
    try {
        # Only extract the known executable, never arbitrary archive paths.
        $entries = @($zip.Entries | Where-Object { $_.FullName -ceq 'TaskbarMonitor/TaskbarMonitor.exe' })
        if ($entries.Count -ne 1 -or $entries[0].Length -le 0 -or $entries[0].Length -gt 50MB) {
            throw 'Invalid release archive'
        }
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entries[0], $Destination, $false)
    } finally { $zip.Dispose() }
    $actual = [Diagnostics.FileVersionInfo]::GetVersionInfo($Destination).FileVersion
    if ([version]$actual -ne $Version) { throw 'Executable version does not match release' }
}

function Test-UpdateDownload([string]$Path, $Asset) {
    if ((Get-Item -LiteralPath $Path).Length -ne $Asset.size) { throw 'Download size mismatch' }
    if ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ine $Asset.digest.Substring(7)) {
        throw 'Download checksum mismatch'
    }
}

function Replace-Executable([string]$Source, [string]$Destination, $Backup) {
    # PowerShell otherwise binds a null string argument as an empty filename.
    if (!$Backup) { $Backup = [NullString]::Value }
    [IO.File]::Replace($Source, $Destination, $Backup)
}

function Install-Update([string]$Replacement, [string]$Executable, [string]$Backup) {
    $replaced = $false
    $started = $null
    try {
        Replace-Executable $Replacement $Executable $Backup
        $replaced = $true
        $started = Start-Process -FilePath $Executable -ArgumentList '--autostart --update-restart' -PassThru
        if ($started.WaitForExit(3000)) { throw 'Updated app did not stay running' }
        return $started
    } catch {
        $failure = $_.Exception.Message
        if ($started) {
            try {
                if (!$started.HasExited) { $started.Kill(); $started.WaitForExit(5000) | Out-Null }
            } catch {} finally { $started.Dispose() }
        }
        if ($replaced) {
            try { Replace-Executable $Backup $Executable $null } catch {
                throw "$failure. Could not restore the original; it is preserved at $Backup. $($_.Exception.Message)"
            }
        }
        throw $failure
    }
}

function Test-UpdatesEnabled {
    if ($Manual) { return $true }
    $settings = Get-ItemProperty -LiteralPath 'HKCU:\Software\TaskbarMonitor' -ErrorAction SilentlyContinue
    return $null -eq $settings -or $null -eq $settings.AutoUpdate -or $settings.AutoUpdate -ne 0
}

function Initialize-UpdateWindow {
    Add-Type -ReferencedAssemblies System.Windows.Forms,System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Forms;

public sealed class UpdateWindow : Form {
    public delegate bool Callback(IntPtr h, IntPtr p);
    [DllImport("user32.dll")] public static extern bool EnumWindows(Callback cb, IntPtr p);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] private static extern bool GetWindowRect(IntPtr h, out Rect rect);
    [DllImport("shell32.dll")] private static extern int SHQueryUserNotificationState(out int state);

    [StructLayout(LayoutKind.Sequential)]
    private struct Rect { public int Left, Top, Right, Bottom; }

    public static bool CanShowNotice(int state, bool fullscreen) {
        return state == 5 && !fullscreen; // QUNS_ACCEPTS_NOTIFICATIONS
    }

    private static bool ForegroundIsFullscreen() {
        IntPtr window = GetForegroundWindow();
        Rect rect;
        if (window == IntPtr.Zero || !GetWindowRect(window, out rect)) return false;
        var name = new StringBuilder(32);
        GetClassName(window, name, name.Capacity);
        if (name.ToString() == "Progman" || name.ToString() == "WorkerW") return false;
        Rectangle screen = Screen.FromHandle(window).Bounds;
        return rect.Left <= screen.Left && rect.Top <= screen.Top &&
               rect.Right >= screen.Right && rect.Bottom >= screen.Bottom;
    }

    protected override bool ShowWithoutActivation { get { return true; } }

    private UpdateWindow(string version) {
        Text = "TaskbarMonitor update";
        Font = SystemFonts.MessageBoxFont;
        AutoScaleMode = AutoScaleMode.Font;
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MaximizeBox = false;
        MinimizeBox = false;
        TopMost = true;
        StartPosition = FormStartPosition.Manual;
        AutoSize = true;
        AutoSizeMode = AutoSizeMode.GrowAndShrink;

        var layout = new FlowLayoutPanel { Dock = DockStyle.Fill, FlowDirection = FlowDirection.TopDown,
                                           AutoSize = true, WrapContents = false, Padding = new Padding(12) };
        layout.Controls.Add(new Label { Text = "TaskbarMonitor " + version + " is available.", AutoSize = true });
        var buttons = new FlowLayoutPanel { AutoSize = true, WrapContents = false };
        var install = new Button { Text = "Install and restart", AutoSize = true };
        var later = new Button { Text = "Not now", AutoSize = true };
        install.Click += delegate { DialogResult = DialogResult.Yes; Close(); };
        later.Click += delegate { Close(); };
        AcceptButton = install;
        CancelButton = later;
        buttons.Controls.Add(install);
        buttons.Controls.Add(later);
        layout.Controls.Add(buttons);
        Controls.Add(layout);
    }

    public static bool Offer(string version, Func<bool> keepWaiting) {
        using (var notice = new UpdateWindow(version))
        using (var timer = new Timer { Interval = 750 }) {
            timer.Tick += delegate {
                if (!keepWaiting()) { Application.ExitThread(); return; }
                int state;
                if (SHQueryUserNotificationState(out state) != 0 || !CanShowNotice(state, ForegroundIsFullscreen())) {
                    if (notice.Visible) notice.Hide();
                } else if (!notice.Visible) {
                    notice.PerformLayout();
                    Rectangle work = Screen.FromHandle(GetForegroundWindow()).WorkingArea;
                    notice.Location = new Point(work.Right - notice.Width - 16, work.Bottom - notice.Height - 16);
                    notice.Show();
                }
            };
            notice.FormClosed += delegate { Application.ExitThread(); };
            timer.Start();
            Application.Run();
            return notice.DialogResult == DialogResult.Yes;
        }
    }
}
'@
}

if ($SelfTest) {
    Initialize-UpdateWindow
    foreach ($state in @(1, 2, 3, 4, 7)) {
        if ([UpdateWindow]::CanShowNotice($state, $false)) { throw "Update notice allowed in shell state $state" }
    }
    if ([UpdateWindow]::CanShowNotice(5, $true) -or ![UpdateWindow]::CanShowNotice(5, $false)) {
        throw 'Update notice did not respect fullscreen window detection'
    }
    if ([UpdateWindow]::Offer('1.2.10', { $false })) { throw 'A cancelled update notice accepted installation' }
    if ((ConvertTo-ReleaseVersion 'v1.2.10') -le (ConvertTo-ReleaseVersion '1.2.9')) { throw 'Version comparison failed' }
    foreach ($tag in @('1.2', '1.2.3-beta', '../1.2.3', '1.2.3/evil')) {
        $rejected = $false
        try { ConvertTo-ReleaseVersion $tag | Out-Null } catch { $rejected = $true }
        if (!$rejected) { throw "Accepted unsafe tag: $tag" }
    }
    $release = [pscustomobject]@{
        tag_name = '1.2.5'; draft = $false; prerelease = $false
        assets = @([pscustomobject]@{
            name = 'TaskbarMonitor.1.2.5.zip'; size = 123
            digest = 'sha256:' + ('a' * 64)
            browser_download_url = 'https://github.com/kuy124/TaskbarMonitor/releases/download/1.2.5/TaskbarMonitor.1.2.5.zip'
        })
    }
    Get-UpdateAsset $release | Out-Null
    foreach ($field in @('digest', 'browser_download_url', 'name', 'size')) {
        $original = $release.assets[0].$field
        $release.assets[0].$field = 'invalid'
        $rejected = $false
        try { Get-UpdateAsset $release | Out-Null } catch { $rejected = $true }
        if (!$rejected) { throw "Accepted unsafe asset: $field" }
        $release.assets[0].$field = $original
    }
    . (Join-Path $PSScriptRoot '../tests/UpdaterInstallTest.ps1')
    Write-Output 'Updater validation passed'
    return
}

$stage = $null
$lock = $null
$closed = $false
$backup = $null
$accepted = $false
try {
    if (!(Test-UpdatesEnabled)) { return }
    $app = Get-Process -Id $AppProcessId -ErrorAction Stop
    if ($app.Path -ine $Executable) { return }
    $current = [version][Diagnostics.FileVersionInfo]::GetVersionInfo($Executable).FileVersion
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    # Public releases API: no GitHub token, credentials, or private repository access.
    $release = Invoke-RestMethod 'https://api.github.com/repos/kuy124/TaskbarMonitor/releases/latest' -Headers @{'User-Agent'='TaskbarMonitor-Updater'; 'Accept'='application/vnd.github+json'} -TimeoutSec 30
    $version = ConvertTo-ReleaseVersion $release.tag_name
    if ($version -le $current) {
        if ($Manual) {
            Add-Type -AssemblyName System.Windows.Forms
            [Windows.Forms.MessageBox]::Show("You're up to date. Installed version: $($current.ToString(3)).", 'TaskbarMonitor update') | Out-Null
        }
        return
    }
    $asset = Get-UpdateAsset $release
    if (!(Test-UpdatesEnabled) -or $app.HasExited) { return }
    Initialize-UpdateWindow
    $install = [UpdateWindow]::Offer($version.ToString(3), { !$app.HasExited -and (Test-UpdatesEnabled) })
    if (!$install -or !(Test-UpdatesEnabled) -or $app.HasExited) { return }
    $accepted = $true

    # Stage beside the executable so replacement is an atomic same-volume operation.
    $directory = [IO.Path]::GetDirectoryName($Executable)
    $lock = [IO.File]::Open((Join-Path $directory '.taskbarmonitor-update.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
    $stage = Join-Path $directory ('.taskbarmonitor-update-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $stage | Out-Null
    $archive = Join-Path $stage 'update.zip'
    Invoke-WebRequest -UseBasicParsing -Uri $asset.browser_download_url -OutFile $archive -TimeoutSec 120
    Test-UpdateDownload $archive $asset
    $replacement = Join-Path $stage 'TaskbarMonitor.exe'
    Expand-Update $archive $replacement $version
    if (!(Test-UpdatesEnabled) -or $app.HasExited) { return }
    [UpdateWindow]::EnumWindows({ param($window, $unused)
        $ownerId = 0
        [UpdateWindow]::GetWindowThreadProcessId($window, [ref]$ownerId) | Out-Null
        $name = New-Object Text.StringBuilder 256
        [UpdateWindow]::GetClassName($window, $name, 256) | Out-Null
        if ($ownerId -eq $AppProcessId -and $name.ToString() -eq 'TaskbarMonitorHost') {
            [UpdateWindow]::PostMessage($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        }
        return $true
    }, [IntPtr]::Zero) | Out-Null
    if (!$app.WaitForExit(15000)) { throw 'App did not close; update cancelled' }
    $app.Dispose()
    $closed = $true
    $backup = Join-Path $stage 'previous.exe'
    Install-Update $replacement $Executable $backup | Out-Null
    $closed = $false
} catch {
    $failure = $_.Exception.Message
    if ($closed) {
        $restartPath = $Executable
        if ($backup -and (Test-Path -LiteralPath $backup)) {
            # Failed rollback: preserve and restart the old copy, not the failed update.
            $restartPath = $backup
            $stage = $null
        }
        Start-Process -FilePath $restartPath -ArgumentList '--autostart --update-restart' -ErrorAction SilentlyContinue
    }
    # Offline, API rate limits, and unwritable folders must not disrupt the monitor.
    if ($accepted) {
        [Windows.Forms.MessageBox]::Show("Update could not be installed: $failure`n`nYou can download the release manually from GitHub.", 'TaskbarMonitor update', 'OK', 'Warning') | Out-Null
    } elseif ($Manual) {
        Add-Type -AssemblyName System.Windows.Forms
        [Windows.Forms.MessageBox]::Show('Could not check for updates. Check your connection or open Releases on GitHub.', 'TaskbarMonitor update', 'OK', 'Warning') | Out-Null
    }
} finally {
    if ($stage) { Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue }
    if ($lock) { $lock.Dispose() }
    Remove-Item -LiteralPath $PSCommandPath -Force -ErrorAction SilentlyContinue
}
