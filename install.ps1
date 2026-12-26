#Requires -Version 5.1
#Requires -RunAsAdministrator
<#
.SYNOPSIS
    Installs or upgrades keyboard-desktop-switch.

.DESCRIPTION
    Copies the program to "%ProgramFiles%\keyboard-desktop-switch", adds that folder to the system
    PATH, registers the Windows service and starts it. Turn off PowerToys Keyboard Manager first; the
    script checks for conflicting remaps but never changes PowerToys.

    Install a binary you built, from an elevated PowerShell:

        .\install.ps1 -BinaryPath .\build\release\keyboard-desktop-switch.exe

    Without -BinaryPath the script downloads a release and verifies its SHA-256 checksum. No release
    is published yet, so this needs KDS_REPO. Environment variables for this mode:

        KDS_REPO               GitHub "owner/repo" to download from (required)
        KDS_VERSION            release tag, e.g. v1.0.0 (default: latest)

    In both modes:

        KDS_REQUIRE_SIGNATURE  1 = refuse a binary without a valid Authenticode signature

.PARAMETER BinaryPath
    Path of a locally built keyboard-desktop-switch.exe.
#>
param([string]$BinaryPath)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3

# Rules in a PowerToys Keyboard Manager file that act on the same keys as this program.
function Get-PowerToysConflict([string]$Path) {
    Set-StrictMode -Off  # sections PowerToys left out read as empty
    $config = ConvertFrom-Json -InputObject (Get-Content -LiteralPath $Path -Raw -Encoding UTF8)
    foreach ($rule in $config.remapKeys.inProcess) {
        if ($rule.originalKeys -in '162', '163', '164', '165', '113') { "key $($rule.originalKeys)" }
    }
    foreach ($rule in $config.remapShortcuts.global) {
        if ($rule.originalKeys -in '164;37', '164;39', '165;37', '165;39') { "shortcut $($rule.originalKeys)" }
    }
}

function Assert-NoPowerToysConflict {
    if (-not (Get-Process -Name 'PowerToys.KeyboardManagerEngine' -ErrorAction SilentlyContinue)) { return }
    $file = Join-Path $env:LOCALAPPDATA 'Microsoft\PowerToys\Keyboard Manager\default.json'
    try {
        $conflicts = @(Get-PowerToysConflict $file)
    } catch {
        Write-Warning "PowerToys Keyboard Manager is running and its settings could not be read ($($_.Exception.Message)). If it swaps Ctrl and Alt or remaps F2 or Ctrl+Left/Right, turn it off."
        return
    }
    if ($conflicts) {
        throw "PowerToys Keyboard Manager is running and still remaps the same keys ($($conflicts -join ', ')). " +
            "Both programs together would swap Ctrl and Alt twice. Open PowerToys Settings > Keyboard Manager and turn it off " +
            "(or delete the Ctrl/Alt and F2 remaps and the four arrow shortcuts there), then run this script again. " +
            "Nothing has been changed."
    }
}

# Downloads a release into $Directory, verifies its checksum and returns the path of the executable.
function Get-ReleaseBinary([string]$Directory) {
    $repo = $env:KDS_REPO
    $version = if ($env:KDS_VERSION) { $env:KDS_VERSION } else { 'latest' }
    if (-not $repo) {
        throw "No release is published yet. Build the program and run '.\install.ps1 -BinaryPath <path to $program.exe>', or set KDS_REPO to the GitHub owner/repo to download from."
    }
    if ($repo -notmatch '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$') { throw "KDS_REPO must look like owner/repo" }
    if ($version -notmatch '^(latest|v[0-9A-Za-z.+-]+)$') { throw "KDS_VERSION must be 'latest' or a tag like v1.0.0" }
    $nativeArch = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
    $arch = switch ($nativeArch) {
        'AMD64' { 'x86_64' }
        'ARM64' { 'arm64' }
        default { throw "Unsupported CPU architecture: $nativeArch" }
    }

    $asset = "$program-windows-$arch.zip"
    $base = if ($version -eq 'latest') { "https://github.com/$repo/releases/latest/download" }
            else { "https://github.com/$repo/releases/download/$version" }
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

    Write-Host "Downloading $asset ($version) from github.com/$repo"
    $zip = Join-Path $Directory $asset
    $sums = Join-Path $Directory 'SHA256SUMS'
    Invoke-WebRequest -UseBasicParsing -Uri "$base/$asset" -OutFile $zip
    Invoke-WebRequest -UseBasicParsing -Uri "$base/SHA256SUMS" -OutFile $sums

    $expected = $null
    foreach ($line in Get-Content -LiteralPath $sums) {
        $parts = $line -split '\s+', 2
        if ($parts.Count -eq 2 -and $parts[1].TrimStart('*') -eq $asset) { $expected = $parts[0].ToLowerInvariant() }
    }
    if (-not $expected) { throw "$asset is not listed in SHA256SUMS" }
    $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash.ToLowerInvariant()
    if ($actual -ne $expected) { throw "Checksum mismatch for $asset (expected $expected, got $actual)" }
    Write-Host "Checksum verified (SHA-256 $actual)"

    $extract = Join-Path $Directory 'extract'
    Expand-Archive -LiteralPath $zip -DestinationPath $extract
    Join-Path $extract "$program.exe"
}

$program = 'keyboard-desktop-switch'
$installDir = Join-Path $env:ProgramW6432 $program  # the 64-bit folder, also from a 32-bit PowerShell
$target = Join-Path $installDir "$program.exe"

Assert-NoPowerToysConflict

$temp = Join-Path ([IO.Path]::GetTempPath()) ("kds-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $temp | Out-Null
try {
    $exe = if ($BinaryPath) { $BinaryPath } else { Get-ReleaseBinary $temp }
    if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw "$exe does not exist" }
    $exe = (Resolve-Path -LiteralPath $exe).ProviderPath
    if ($exe -eq $target) { throw "$exe is the installed copy itself. Pass the binary you built." }

    $signature = Get-AuthenticodeSignature -LiteralPath $exe
    if ($signature.Status -eq 'Valid') {
        Write-Host "Authenticode signature valid: $($signature.SignerCertificate.Subject)"
    } elseif ($env:KDS_REQUIRE_SIGNATURE -eq '1') {
        throw "$exe has no valid Authenticode signature ($($signature.Status))"
    }

    # Catches another program, the wrong CPU and missing DLLs while the old version is still running.
    $versionText = "$(& $exe version)"
    if ($LASTEXITCODE -ne 0 -or $versionText -notlike "$program *") { throw "$exe does not run as $program (exit code $LASTEXITCODE)" }
    Write-Host "Installing $versionText"

    if (Get-Service -Name $program -ErrorAction SilentlyContinue) {
        Write-Host "Stopping the running service for the upgrade"
        Stop-Service -Name $program -Force -ErrorAction SilentlyContinue
        (Get-Service -Name $program).WaitForStatus('Stopped', [TimeSpan]::FromSeconds(20))
    }
    New-Item -ItemType Directory -Force -Path $installDir | Out-Null
    for ($attempt = 1; ; $attempt++) {
        try { Copy-Item -LiteralPath $exe -Destination $target -Force; break }
        catch { if ($attempt -ge 10) { throw }; Start-Sleep -Milliseconds 500 }  # agents may still be exiting
    }
    Write-Host "Installed $target"

    # [Environment]::SetEnvironmentVariable would write the expanded PATH back as REG_SZ and so replace
    # every %SystemRoot% in it for good.
    $key = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey('SYSTEM\CurrentControlSet\Control\Session Manager\Environment', $true)
    try {
        $path = $key.GetValue('Path', '', 'DoNotExpandEnvironmentNames')
        if (($path -split ';') -notcontains $installDir) {
            $key.SetValue('Path', ($path.TrimEnd(';') + ';' + $installDir), $key.GetValueKind('Path'))
            # Deleting a variable that does not exist only announces the change to running programs.
            [Environment]::SetEnvironmentVariable('KDS_PATH_CHANGED', [NullString]::Value, 'Machine')
            Write-Host "Added $installDir to the system PATH (new terminals)"
        }
    } finally {
        $key.Dispose()
    }

    & $target install
    if ($LASTEXITCODE -ne 0) { throw "Registering the service failed (exit code $LASTEXITCODE)" }
    Write-Host ""
    & $target status
    if ($LASTEXITCODE -ne 0) { Write-Warning "The service is installed, but the keyboard of this session is not being remapped. See the logs listed above." }
    Write-Host ""
    Write-Host "Useful commands (in a new terminal):"
    Write-Host "  $program status      show whether the remapper is running"
    Write-Host "  $program config      show the compiled-in mappings"
    Write-Host "  $program stop        give the keyboard back until the next boot (elevated terminal)"
}
finally {
    Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
}
