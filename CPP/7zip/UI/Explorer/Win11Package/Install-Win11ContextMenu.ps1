[CmdletBinding()]
param(
    [string]$InstallDir = "C:\Program Files\7-Zip",
    [string]$StageDir = "",
    [switch]$Build,
    [ValidateSet("Loose", "Msix")]
    [string]$RegisterMode = "Loose",
    [string]$CertPath = "",
    [string]$CertPassword = "",
    [switch]$RegisterClassic,
    [switch]$SkipCopy,
    [switch]$SkipRegister,
    [switch]$RestartExplorer
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$pkgSrcDir = $PSScriptRoot
$repoRoot = (Resolve-Path (Join-Path $pkgSrcDir "..\..\..\..\..")).Path
$clsid = "{23170F69-40C1-278A-1000-000100020000}"

function Find-VcVars64 {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        throw "vswhere.exe not found. Please install Visual Studio with the Desktop development with C++ workload."
    }
    $vsPath = & $vswhere -prerelease -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) {
        throw "No Visual Studio installation with MSVC x64 tools found."
    }
    $vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
    if (-not (Test-Path $vcvars)) {
        throw "vcvars64.bat not found at $vcvars"
    }
    return $vcvars
}

function Find-SdkTool([string]$ToolName) {
    $kitsRoot = "${env:ProgramFiles(x86)}\Windows Kits\10\bin"
    if (Test-Path $kitsRoot) {
        $found = Get-ChildItem $kitsRoot -Directory | Sort-Object Name -Descending | ForEach-Object {
            $p = Join-Path $_.FullName "x64\$ToolName"
            if (Test-Path $p) { $p }
        } | Select-Object -First 1
        if ($found) { return $found }
    }
    $cmd = Get-Command $ToolName -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    throw "$ToolName not found in Windows SDK."
}

$buildTargets = @(
    @{ Dir = "CPP\7zip\Bundles\Format7zF"; Out = "7z.dll" },
    @{ Dir = "CPP\7zip\UI\Console";        Out = "7z.exe" },
    @{ Dir = "CPP\7zip\UI\GUI";            Out = "7zG.exe" },
    @{ Dir = "CPP\7zip\UI\FileManager";    Out = "7zFM.exe" },
    @{ Dir = "CPP\7zip\UI\Explorer";       Out = "7-zip.dll" },
    @{ Dir = "CPP\7zip\Bundles\SFXWin";    Out = "7z.sfx" },
    @{ Dir = "CPP\7zip\Bundles\SFXCon";    Out = "7zCon.sfx" }
)

if (-not $StageDir) {
    $StageDir = Join-Path $env:TEMP "7zip-win11-stage"
}

if ($Build) {
    $vcvars = Find-VcVars64
    Write-Host "Building x64 7-Zip binaries using: $vcvars"
    New-Item -ItemType Directory -Force -Path $StageDir | Out-Null

    foreach ($t in $buildTargets) {
        $srcDir = Join-Path $repoRoot $t.Dir
        $objDir = Join-Path $StageDir ("obj_" + ($t.Out -replace '\.', '_'))
        Write-Host "  Building $($t.Out)..."
        & $env:ComSpec /c "call `"$vcvars`" >nul && cd /d `"$srcDir`" && nmake /nologo O=`"$objDir`""
        if ($LASTEXITCODE -ne 0) {
            throw "Build failed for $($t.Out) (exit code $LASTEXITCODE)"
        }
        Copy-Item -Force (Join-Path $objDir $t.Out) (Join-Path $StageDir $t.Out)
    }

    Copy-Item -Force (Join-Path $pkgSrcDir "AppxManifest.xml") (Join-Path $StageDir "AppxManifest.xml")
    $stageAssets = Join-Path $StageDir "Assets"
    New-Item -ItemType Directory -Force -Path $stageAssets | Out-Null
    Copy-Item -Force (Join-Path $pkgSrcDir "Assets\*") $stageAssets
    Write-Host "Staged binaries and sparse package assets in: $StageDir"
}

if (-not $SkipCopy) {
    if (-not (Test-Path (Join-Path $StageDir "7-zip.dll"))) {
        throw "Staged binaries not found in '$StageDir'. Pass -Build or specify -StageDir with built x64 binaries."
    }

    New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null

    # If an old 7-zip.dll is locked by Explorer, rename it out of the way so the new DLL can be copied.
    $destDll = Join-Path $InstallDir "7-zip.dll"
    if (Test-Path $destDll) {
        try {
            $fs = [System.IO.File]::Open($destDll, 'Open', 'ReadWrite', 'None')
            $fs.Close()
        } catch {
            $oldBackup = Join-Path $InstallDir ("7-zip.dll.old." + [DateTimeOffset]::UtcNow.ToUnixTimeSeconds())
            Write-Host "Existing 7-zip.dll is in use; moving it to $oldBackup"
            Move-Item -Force $destDll $oldBackup
        }
    }

    foreach ($t in $buildTargets) {
        $srcFile = Join-Path $StageDir $t.Out
        if (Test-Path $srcFile) {
            Copy-Item -Force $srcFile (Join-Path $InstallDir $t.Out)
        }
    }

    Copy-Item -Force (Join-Path $pkgSrcDir "AppxManifest.xml") (Join-Path $InstallDir "AppxManifest.xml")
    $destAssets = Join-Path $InstallDir "Assets"
    New-Item -ItemType Directory -Force -Path $destAssets | Out-Null
    Copy-Item -Force (Join-Path $pkgSrcDir "Assets\*") $destAssets

    $pathWithSlash = $InstallDir.TrimEnd('\') + '\'
    foreach ($root in @("HKCU:\Software\7-Zip", "HKLM:\Software\7-Zip")) {
        try {
            New-Item -Path $root -Force | Out-Null
            Set-ItemProperty -Path $root -Name "Path" -Value $pathWithSlash
            Set-ItemProperty -Path $root -Name "Path64" -Value $pathWithSlash
        } catch {
            if ($root -like "HKLM:*") {
                Write-Warning "Skipping HKLM\Software\7-Zip update (requires Administrator privileges)."
            } else {
                throw
            }
        }
    }

    if ($RegisterClassic) {
        Write-Host "Registering classic 7-Zip shell extension (Show more options / Drag-and-Drop)..."
        $dllPath = Join-Path $InstallDir "7-zip.dll"
        $hklm = [Microsoft.Win32.Registry]::LocalMachine

        $clsidKey = $hklm.CreateSubKey("Software\Classes\CLSID\$clsid")
        $clsidKey.SetValue("", "7-Zip Shell Extension")
        $clsidKey.Close()

        $inprocKey = $hklm.CreateSubKey("Software\Classes\CLSID\$clsid\InprocServer32")
        $inprocKey.SetValue("", $dllPath)
        $inprocKey.SetValue("ThreadingModel", "Apartment")
        $inprocKey.Close()

        # Use .NET Registry APIs so '*' is treated literally rather than as a PowerShell wildcard.
        $handlerSubKeys = @(
            "Software\Classes\*\shellex\ContextMenuHandlers\7-Zip",
            "Software\Classes\Directory\shellex\ContextMenuHandlers\7-Zip",
            "Software\Classes\Folder\shellex\ContextMenuHandlers\7-Zip",
            "Software\Classes\Directory\shellex\DragDropHandlers\7-Zip",
            "Software\Classes\Drive\shellex\DragDropHandlers\7-Zip"
        )
        foreach ($subKey in $handlerSubKeys) {
            $k = $hklm.CreateSubKey($subKey)
            $k.SetValue("", $clsid)
            $k.Close()
        }

        $approvedKey = $hklm.CreateSubKey("Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved")
        $approvedKey.SetValue($clsid, "7-Zip Shell Extension")
        $approvedKey.Close()
    }

    Write-Host "Installed 7-Zip files to: $InstallDir"
}

if (-not $SkipRegister) {
    $resolvedInstallDir = (Resolve-Path $InstallDir).Path
    $srcManifest = Join-Path $pkgSrcDir "AppxManifest.xml"
    if (-not (Test-Path $srcManifest)) {
        $srcManifest = Join-Path $resolvedInstallDir "AppxManifest.xml"
    }
    if (-not (Test-Path $srcManifest)) {
        throw "AppxManifest.xml not found."
    }
    $srcAssets = Join-Path (Split-Path $srcManifest -Parent) "Assets"

    $existing = Get-AppxPackage -Name "7-Zip.ShellExtension" -ErrorAction SilentlyContinue
    if ($existing) {
        Write-Host "Removing previous 7-Zip.ShellExtension package..."
        $existing | Remove-AppxPackage
    }

    if ($RegisterMode -eq "Loose") {
        # Stage manifest + Assets in a user-writable folder so Windows can create
        # microsoft.system.package.metadata even when InstallDir is Program Files.
        $userPkgDir = Join-Path $env:LOCALAPPDATA "7-Zip\Win11Package"
        New-Item -ItemType Directory -Force -Path (Join-Path $userPkgDir "Assets") | Out-Null
        Copy-Item -Force $srcManifest (Join-Path $userPkgDir "AppxManifest.xml")
        Copy-Item -Force (Join-Path $srcAssets "*") (Join-Path $userPkgDir "Assets")

        Write-Host "Registering Windows 11 sparse package (Developer Mode loose registration)..."
        Add-AppxPackage -Register (Join-Path $userPkgDir "AppxManifest.xml") -ExternalLocation $resolvedInstallDir
    } else {
        $makeappx = Find-SdkTool "makeappx.exe"
        $msixStage = Join-Path $env:TEMP "7zip-msix-layout"
        if (Test-Path $msixStage) { Remove-Item -Recurse -Force $msixStage }
        New-Item -ItemType Directory -Force -Path (Join-Path $msixStage "Assets") | Out-Null
        Copy-Item -Force $srcManifest (Join-Path $msixStage "AppxManifest.xml")
        Copy-Item -Force (Join-Path $srcAssets "*") (Join-Path $msixStage "Assets")

        $msixOutDir = Join-Path $env:LOCALAPPDATA "7-Zip\Win11Package"
        New-Item -ItemType Directory -Force -Path $msixOutDir | Out-Null
        $msixPath = Join-Path $msixOutDir "7-Zip.ShellExtension.msix"
        & $makeappx pack /d $msixStage /p $msixPath /nv /o
        if ($LASTEXITCODE -ne 0) {
            throw "makeappx pack failed with exit code $LASTEXITCODE"
        }
        Remove-Item -Recurse -Force $msixStage

        if ($CertPath) {
            $signtool = Find-SdkTool "signtool.exe"
            $signArgs = @("sign", "/fd", "SHA256", "/f", $CertPath)
            if ($CertPassword) { $signArgs += @("/p", $CertPassword) }
            $signArgs += $msixPath
            & $signtool @signArgs
            if ($LASTEXITCODE -ne 0) {
                throw "signtool failed with exit code $LASTEXITCODE"
            }
            Add-AppxPackage -Path $msixPath -ExternalLocation $resolvedInstallDir
        } else {
            Write-Host "No -CertPath provided; registering unsigned MSIX with -AllowUnsigned (requires Developer Mode)."
            Add-AppxPackage -Path $msixPath -ExternalLocation $resolvedInstallDir -AllowUnsigned
        }
    }

    $pkg = Get-AppxPackage -Name "7-Zip.ShellExtension"
    Write-Host "Registered package: $($pkg.PackageFullName)"
}

if ($RestartExplorer) {
    Write-Host "Restarting Windows Explorer so the new context menu loads immediately..."
    Get-Process explorer -ErrorAction SilentlyContinue | ForEach-Object { Stop-Process -Id $_.Id -Force }
    Start-Sleep -Seconds 1
    if (-not (Get-Process explorer -ErrorAction SilentlyContinue)) {
        Start-Process explorer.exe
    }
}
