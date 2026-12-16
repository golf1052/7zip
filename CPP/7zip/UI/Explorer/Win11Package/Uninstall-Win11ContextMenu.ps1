[CmdletBinding()]
param(
    [switch]$UnregisterClassic,
    [switch]$RestartExplorer
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$clsid = "{23170F69-40C1-278A-1000-000100020000}"

$pkgs = Get-AppxPackage -Name "7-Zip.ShellExtension" -ErrorAction SilentlyContinue
if ($pkgs) {
    foreach ($p in $pkgs) {
        Write-Host "Removing package: $($p.PackageFullName)"
        Remove-AppxPackage -Package $p.PackageFullName
    }
} else {
    Write-Host "Package 7-Zip.ShellExtension is not installed."
}

$userPkgDir = Join-Path $env:LOCALAPPDATA "7-Zip\Win11Package"
if (Test-Path $userPkgDir) {
    Remove-Item -Recurse -Force $userPkgDir -ErrorAction SilentlyContinue
}

if ($UnregisterClassic) {
    $hklm = [Microsoft.Win32.Registry]::LocalMachine
    $subKeys = @(
        "Software\Classes\CLSID\$clsid\InprocServer32",
        "Software\Classes\CLSID\$clsid",
        "Software\Classes\*\shellex\ContextMenuHandlers\7-Zip",
        "Software\Classes\Directory\shellex\ContextMenuHandlers\7-Zip",
        "Software\Classes\Folder\shellex\ContextMenuHandlers\7-Zip",
        "Software\Classes\Directory\shellex\DragDropHandlers\7-Zip",
        "Software\Classes\Drive\shellex\DragDropHandlers\7-Zip"
    )
    foreach ($subKey in $subKeys) {
        $hklm.DeleteSubKey($subKey, $false)
    }
    $approvedKey = $hklm.OpenSubKey("Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved", $true)
    if ($approvedKey) {
        $approvedKey.DeleteValue($clsid, $false)
        $approvedKey.Close()
    }
    Write-Host "Removed classic shell extension registry entries."
}

if ($RestartExplorer) {
    Write-Host "Restarting Windows Explorer..."
    Get-Process explorer -ErrorAction SilentlyContinue | ForEach-Object { Stop-Process -Id $_.Id -Force }
    Start-Sleep -Seconds 1
    if (-not (Get-Process explorer -ErrorAction SilentlyContinue)) {
        Start-Process explorer.exe
    }
}
