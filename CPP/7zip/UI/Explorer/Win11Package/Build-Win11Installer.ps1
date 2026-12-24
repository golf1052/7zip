[CmdletBinding()]
param(
    [string]$OutputDir = "",
    [string]$InstallerName = "7z2606-x64-win11.exe",
    [string]$CertPath = "",
    [string]$CertPassword = "",
    [switch]$CreateSelfSignedCert,
    [string]$ExportPfxPath = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$pkgSrcDir = $PSScriptRoot
$repoRoot = (Resolve-Path (Join-Path $pkgSrcDir "..\..\..\..\..")).Path

if (-not $OutputDir) {
    $OutputDir = Join-Path $env:TEMP "7zip-win11-release"
}
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null

function Find-VsBuildDir {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        throw "vswhere.exe not found. Please install Visual Studio with the Desktop development with C++ workload."
    }
    $vsPath = & $vswhere -prerelease -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) {
        throw "No Visual Studio installation with MSVC tools found."
    }
    return (Join-Path $vsPath "VC\Auxiliary\Build")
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

$vsBuildDir = Find-VsBuildDir
$vcvars64 = Join-Path $vsBuildDir "vcvars64.bat"
$vcvarsX86 = Join-Path $vsBuildDir "vcvarsamd64_x86.bat"
$makeappx = Find-SdkTool "makeappx.exe"
$signtool = Find-SdkTool "signtool.exe"

$workDir = Join-Path $env:TEMP ("7zip-installer-work-" + [DateTimeOffset]::UtcNow.ToUnixTimeSeconds())
$payloadDir = Join-Path $workDir "payload"
New-Item -ItemType Directory -Force -Path $payloadDir | Out-Null

try {
    $x64Targets = @(
        @{ Dir = "CPP\7zip\Bundles\Format7zF"; Out = "7z.dll";            Dest = "7z.dll" },
        @{ Dir = "CPP\7zip\UI\Console";        Out = "7z.exe";            Dest = "7z.exe" },
        @{ Dir = "CPP\7zip\UI\GUI";            Out = "7zG.exe";           Dest = "7zG.exe" },
        @{ Dir = "CPP\7zip\UI\FileManager";    Out = "7zFM.exe";          Dest = "7zFM.exe" },
        @{ Dir = "CPP\7zip\UI\Explorer";       Out = "7-zip.dll";         Dest = "7-zip.dll" },
        @{ Dir = "CPP\7zip\Bundles\SFXWin";    Out = "7z.sfx";            Dest = "7z.sfx" },
        @{ Dir = "CPP\7zip\Bundles\SFXCon";    Out = "7zCon.sfx";         Dest = "7zCon.sfx" },
        @{ Dir = "C\Util\7zipUninstall";       Out = "7zipUninstall.exe"; Dest = "Uninstall.exe" }
    )

    Write-Host "Building x64 components..."
    foreach ($t in $x64Targets) {
        $srcDir = Join-Path $repoRoot $t.Dir
        $objDir = Join-Path $workDir ("obj_x64_" + ($t.Out -replace '\.', '_'))
        Write-Host "  [x64] $($t.Out)"
        & $env:ComSpec /c "call `"$vcvars64`" >nul && cd /d `"$srcDir`" && nmake /nologo O=`"$objDir`""
        if ($LASTEXITCODE -ne 0) {
            throw "x64 build failed for $($t.Out) (exit code $LASTEXITCODE)"
        }
        Copy-Item -Force (Join-Path $objDir $t.Out) (Join-Path $payloadDir $t.Dest)
    }

    Write-Host "  [x64] 7zipInstall.exe"
    $instObjDir = Join-Path $workDir "obj_x64_7zipInstall"
    & $env:ComSpec /c "call `"$vcvars64`" >nul && cd /d `"$repoRoot\C\Util\7zipInstall`" && nmake /nologo O=`"$instObjDir`""
    if ($LASTEXITCODE -ne 0) {
        throw "Build failed for 7zipInstall.exe (exit code $LASTEXITCODE)"
    }
    $installerStub = Join-Path $instObjDir "7zipInstall.exe"

    if (Test-Path $vcvarsX86) {
        Write-Host "  [x86] 7-zip32.dll"
        $x86ObjDir = Join-Path $workDir "obj_x86_7zip32"
        & $env:ComSpec /c "call `"$vcvarsX86`" >nul && cd /d `"$repoRoot\CPP\7zip\UI\Explorer`" && nmake /nologo PLATFORM=x86 O=`"$x86ObjDir`""
        if ($LASTEXITCODE -ne 0) {
            throw "x86 build failed for 7-zip32.dll (exit code $LASTEXITCODE)"
        }
        Copy-Item -Force (Join-Path $x86ObjDir "7-zip.dll") (Join-Path $payloadDir "7-zip32.dll")
    }

    foreach ($doc in @("License.txt", "readme.txt")) {
        $docPath = Join-Path $repoRoot "DOC\$doc"
        if (Test-Path $docPath) {
            Copy-Item -Force $docPath (Join-Path $payloadDir $doc)
        }
    }

    # Pack Windows 11 sparse MSIX
    Write-Host "Packing 7-Zip.ShellExtension.msix..."
    $msixLayout = Join-Path $workDir "msix_layout"
    New-Item -ItemType Directory -Force -Path (Join-Path $msixLayout "Assets") | Out-Null
    Copy-Item -Force (Join-Path $pkgSrcDir "AppxManifest.xml") (Join-Path $msixLayout "AppxManifest.xml")
    Copy-Item -Force (Join-Path $pkgSrcDir "Assets\*") (Join-Path $msixLayout "Assets")

    $msixPath = Join-Path $payloadDir "7-Zip.ShellExtension.msix"
    & $makeappx pack /d $msixLayout /p $msixPath /nv /o
    if ($LASTEXITCODE -ne 0) {
        throw "makeappx pack failed with exit code $LASTEXITCODE"
    }

    # Sign MSIX (using provided .pfx or freshly created self-signed cert)
    $tempCert = $null
    try {
        if ($CertPath) {
            $signArgs = @("sign", "/fd", "SHA256", "/f", $CertPath)
            if ($CertPassword) { $signArgs += @("/p", $CertPassword) }
            $signArgs += $msixPath
            & $signtool @signArgs
            if ($LASTEXITCODE -ne 0) { throw "signtool failed with exit code $LASTEXITCODE" }
        } elseif ($CreateSelfSignedCert) {
            Write-Host "Creating self-signed code-signing certificate (CN=7-Zip)..."
            $tempCert = New-SelfSignedCertificate `
                -Type Custom `
                -Subject "CN=7-Zip" `
                -FriendlyName "7-Zip Windows 11 Context Menu (Self-Signed)" `
                -KeyUsage DigitalSignature `
                -KeyExportPolicy $(if ($ExportPfxPath) { "Exportable" } else { "NonExportable" }) `
                -CertStoreLocation "Cert:\CurrentUser\My" `
                -TextExtension @("2.5.29.37={text}1.3.6.1.5.5.7.3.3", "2.5.29.19={text}") `
                -NotAfter (Get-Date).AddYears(5)

            $cerPath = Join-Path $payloadDir "7-Zip.ShellExtension.cer"
            Export-Certificate -Cert $tempCert -FilePath $cerPath -Type CERT | Out-Null

            if ($ExportPfxPath) {
                $pfxPwd = if ($CertPassword) {
                    ConvertTo-SecureString -String $CertPassword -Force -AsPlainText
                } else {
                    ConvertTo-SecureString -String ([Guid]::NewGuid().ToString("N")) -Force -AsPlainText
                }
                Export-PfxCertificate -Cert $tempCert -FilePath $ExportPfxPath -Password $pfxPwd | Out-Null
            }

            Write-Host "Signing 7-Zip.ShellExtension.msix with SHA-256..."
            & $signtool sign /fd SHA256 /sha1 $tempCert.Thumbprint $msixPath
            if ($LASTEXITCODE -ne 0) {
                throw "signtool sign failed with exit code $LASTEXITCODE"
            }

            # Also copy standalone .msix and .cer into OutputDir for transparency/manual inspection
            Copy-Item -Force $msixPath (Join-Path $OutputDir "7-Zip.ShellExtension.msix")
            Copy-Item -Force $cerPath (Join-Path $OutputDir "7-Zip.ShellExtension.cer")
        }
    } finally {
        if ($tempCert) {
            # Removing a certificate leaves its private key on disk unless -DeleteKey is used.
            $keyName = [System.Security.Cryptography.X509Certificates.RSACertificateExtensions]::GetRSAPrivateKey($tempCert).Key.KeyName
            Remove-Item -Path ("Cert:\CurrentUser\My\" + $tempCert.Thumbprint) -DeleteKey -Force
            # New-SelfSignedCertificate also puts a public copy in the intermediate CA store.
            Remove-Item -Path ("Cert:\CurrentUser\CA\" + $tempCert.Thumbprint) -Force -ErrorAction SilentlyContinue
            if (-not $keyName -or [System.Security.Cryptography.CngKey]::Exists($keyName)) {
                throw "The private key for certificate $($tempCert.Thumbprint) could not be confirmed as deleted."
            }
            Write-Host "Deleted the signing key for certificate $($tempCert.Thumbprint)."
        }
    }

    # Compress payload with LZMA + BCJ2 (7zipInstall.exe uses -DZ7_NO_METHOD_LZMA2)
    Write-Host "Compressing installer payload with LZMA..."
    $sevenZipExe = Join-Path $payloadDir "7z.exe"
    $payload7z = Join-Path $workDir "payload.7z"
    & $sevenZipExe a -t7z -m0=BCJ2 -m1=LZMA:d24:fb128 -m2=LZMA:d19 -m3=LZMA:d19 -mb0:1 -mb0s1:2 -mb0s2:3 -mx=9 $payload7z "$payloadDir\*" | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "7z.exe failed to create payload.7z (exit code $LASTEXITCODE)"
    }

    # Concatenate 7zipInstall.exe + payload.7z into final single-file installer
    $outputExe = Join-Path $OutputDir $InstallerName
    $stubBytes = [System.IO.File]::ReadAllBytes($installerStub)
    $arcBytes = [System.IO.File]::ReadAllBytes($payload7z)
    $fs = [System.IO.File]::Create($outputExe)
    try {
        $fs.Write($stubBytes, 0, $stubBytes.Length)
        $fs.Write($arcBytes, 0, $arcBytes.Length)
    } finally {
        $fs.Dispose()
    }

    # Verify the resulting self-extracting archive integrity
    & $sevenZipExe t $outputExe | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "Archive verification failed on $outputExe"
    }

    $hash = (Get-FileHash -Path $outputExe -Algorithm SHA256).Hash
    $size = (Get-Item $outputExe).Length
    Write-Host ""
    Write-Host "Built installer: $outputExe"
    Write-Host "Size:            $size bytes"
    Write-Host "SHA-256:         $hash"
} finally {
    if (Test-Path $workDir) {
        Remove-Item -Recurse -Force $workDir -ErrorAction SilentlyContinue
    }
}
