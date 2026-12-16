# 7-Zip on GitHub (Windows 11 Context Menu Fork)

Upstream 7-Zip website: [7-zip.org](https://7-zip.org) | Upstream repository: [ip7z/7zip](https://github.com/ip7z/7zip)

## Why This Fork Exists

Upstream 7-Zip uses a legacy `IContextMenu` shell extension, which Windows 11 hides behind **Show more options** (`Shift+F10`) in File Explorer. Although upstream `CPP\7zip\UI\Explorer\ContextMenu.cpp` contains an unfinished `IExplorerCommand` implementation, Windows 11 requires both a complete `IExplorerCommand` handler and MSIX/sparse package identity (`windows.fileExplorerContextMenus`) to appear in the top-level modern context menu.

This fork adds native **Windows 11 top-level File Explorer context menu** support as a single cascaded **7-Zip** submenu (with `Open archive >` and `CRC SHA >` nested inside according to your 7-Zip Options).

## Quick Install (Prebuilt Installer)

Download **`7z2606-x64-win11.exe`** from the [Releases](https://github.com/golf1052/7zip/releases) page and run it.

- Installs 7-Zip x64 (`7zFM.exe`, `7zG.exe`, `7z.exe`, `7z.dll`, `7-zip.dll`, `7-zip32.dll`, SFX modules, and `Uninstall.exe`).
- Automatically registers both the **Windows 11 top-level context menu** (via native WinRT `PackageManager` + sparse `.msix`) and the classic shell extension (**Show more options** and Drag-and-Drop).
- **Certificate note:** Because Windows 11 requires MSIX sparse packages to be signed, the prebuilt `.msix` is signed with a self-signed code-signing certificate (`CN=7-Zip`) and the installer imports only the public `.cer` into `LocalMachine\TrustedPeople` so it works without enabling Developer Mode. `Uninstall.exe` removes both the Windows 11 sparse package and that exact certificate from `LocalMachine\TrustedPeople` automatically.

## What Changed

- **`CPP\7zip\UI\Explorer\ContextMenu.h` & `ContextMenu.cpp`**:
  - Fixed `IExplorerCommand` lazy item loading (`EnsureItemsLoaded`) regardless of the order Windows 11 calls `GetState`, `GetTitle`, `GetIcon`, or `EnumSubCommands`, and returns `ECS_HIDDEN` for virtual/non-filesystem items.
  - Added an independent `IEnumExplorerCommand` enumerator (`CZipEnumExplorerCommand`) supporting repeated enumeration, `Skip`, and `Clone`.
  - Populated folder detection from `IShellItem::GetAttributes` (`SFGAO_FOLDER | SFGAO_STREAM`) so folders suppress Extract actions while `.zip` compressed folders keep them.
  - Propagated user settings (`ElimDup`, `WriteZone`, `MenuIcons`, reduced-item state) to child commands, enabled the `Open archive >` submenu, added the separator before `SHA-256 -> *.sha256`, and avoided Win32 `&&` ampersand escaping in modern menu titles.
- **`CPP\7zip\UI\Explorer\resource.rc`**: Included `resourceGui.h` so `IDI_ICON` compiles with numeric resource ID `1` (`7-zip.dll,-1`).
- **`C\Util\7zipInstall\` & `C\Util\7zipUninstall\`**:
  - Added `Win11SparsePkg.h` / `Win11SparsePkg.cpp` to natively trust `7-Zip.ShellExtension.cer` in `LocalMachine\TrustedPeople` and register/remove `7-Zip.ShellExtension.msix` via WinRT `PackageManager` on Windows 11 (Build 22000+), with no PowerShell dependency.
- **`CPP\7zip\UI\Explorer\Win11Package\`**:
  - `AppxManifest.xml` — Sparse package manifest (`uap10:AllowExternalContent`) declaring `windows.comServer` (`com:SurrogateServer`) and `windows.fileExplorerContextMenus` for `*` and `Directory`.
  - `Assets\` — PNG package logos generated from `FM.ico`.
  - `Build-Win11Installer.ps1` — Builds all x64/x86 binaries, packs & signs `7-Zip.ShellExtension.msix`, and assembles the single-file `7z2606-x64-win11.exe` installer.
  - `Install-Win11ContextMenu.ps1` & `Uninstall-Win11ContextMenu.ps1` — PowerShell 7+ (`pwsh`) scripts for local builds and Developer Mode registration.

## Prerequisites

- **Windows 11** (21H2 / Build 22000 or later, x64)
- **Visual Studio** with the **Desktop development with C++** workload (MSVC x64, `ml64`, Windows 10/11 SDK)
- **PowerShell 7+** (`pwsh`)
- **Developer Mode** enabled (*Windows Settings → System → For developers*) for loose sparse package registration (no code-signing certificate required), or a trusted code-signing certificate when using `-RegisterMode Msix -CertPath`

## How to Build & Install

### Option A: Install to `C:\Program Files\7-Zip` (recommended)

1. In an **Administrator** `pwsh` terminal, build all x64 binaries, copy them to `C:\Program Files\7-Zip`, and optionally register the classic shell extension (for **Show more options** and Drag-and-Drop):

   ```powershell
   pwsh -File .\CPP\7zip\UI\Explorer\Win11Package\Install-Win11ContextMenu.ps1 -Build -RegisterClassic -SkipRegister
   ```

2. In a normal (non-elevated) `pwsh` terminal, register the Windows 11 sparse package for your user account and restart File Explorer:

   ```powershell
   pwsh -File .\CPP\7zip\UI\Explorer\Win11Package\Install-Win11ContextMenu.ps1 -SkipCopy -RestartExplorer
   ```

### Option B: User-local install (no Administrator privileges required)

```powershell
pwsh -File .\CPP\7zip\UI\Explorer\Win11Package\Install-Win11ContextMenu.ps1 -Build -InstallDir "$env:LOCALAPPDATA\7-Zip" -RestartExplorer
```

### Packaging as a Signed `.msix` Sparse Package

```powershell
pwsh -File .\CPP\7zip\UI\Explorer\Win11Package\Install-Win11ContextMenu.ps1 -SkipCopy -RegisterMode Msix -CertPath .\mycert.pfx -CertPassword "<password>" -RestartExplorer
```

## How to Uninstall

Remove the Windows 11 sparse package and restart Explorer:

```powershell
pwsh -File .\CPP\7zip\UI\Explorer\Win11Package\Uninstall-Win11ContextMenu.ps1 -RestartExplorer
```

To also remove the classic shell extension registry entries, add `-UnregisterClassic` in an **Administrator** `pwsh` terminal.

