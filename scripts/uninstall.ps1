#Requires -Version 5.1
#Requires -RunAsAdministrator
<#
.SYNOPSIS
    Removes keyboard-desktop-switch. Safe to run more than once.

.DESCRIPTION
    Run from an elevated PowerShell:
        .\uninstall.ps1           # keep the logs
        .\uninstall.ps1 -Purge    # also remove the logs

    Only files and settings this project creates are removed. PowerToys is not touched.
#>
param([switch]$Purge)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3

$program = 'keyboard-desktop-switch'
$installDir = Join-Path $env:ProgramW6432 $program  # the 64-bit folder, also from a 32-bit PowerShell
$exe = Join-Path $installDir "$program.exe"

if (Get-Service -Name $program -ErrorAction SilentlyContinue) {
    Stop-Service -Name $program -Force -ErrorAction SilentlyContinue
    try { (Get-Service -Name $program).WaitForStatus('Stopped', [TimeSpan]::FromSeconds(20)) } catch { }
    & sc.exe delete $program | Out-Null
    if ($LASTEXITCODE -notin 0, 1072) { throw "Removing the service failed (exit code $LASTEXITCODE)" }  # 1072: already marked for deletion
    Write-Host "Removed the '$program' service"
}

# Agents exit when the service stops; wait for them so the executable can be deleted.
for ($i = 0; $i -lt 20 -and (Get-Process -Name $program -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Milliseconds 250 }

if (Test-Path -LiteralPath $exe) {
    Remove-Item -LiteralPath $exe -Force
    Write-Host "Removed $exe"
}
if ((Test-Path -LiteralPath $installDir) -and -not (Get-ChildItem -LiteralPath $installDir -Force)) {
    Remove-Item -LiteralPath $installDir -Force
}

# Edited in the registry so that %SystemRoot% entries stay unexpanded, as in install.ps1.
$key = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey('SYSTEM\CurrentControlSet\Control\Session Manager\Environment', $true)
try {
    $entries = $key.GetValue('Path', '', 'DoNotExpandEnvironmentNames') -split ';'
    if ($entries -contains $installDir) {
        $key.SetValue('Path', (($entries -ne $installDir) -join ';'), $key.GetValueKind('Path'))
        # Deleting a variable that does not exist only announces the change to running programs.
        [Environment]::SetEnvironmentVariable('KDS_PATH_CHANGED', [NullString]::Value, 'Machine')
        Write-Host "Removed $installDir from the system PATH"
    }
} finally {
    $key.Dispose()
}

if ($Purge) {
    $dataDir = Join-Path $env:ProgramData $program
    $userLogDir = Join-Path $env:LOCALAPPDATA $program
    foreach ($file in @((Join-Path $dataDir 'logs\service.log'), (Join-Path $dataDir 'logs\service.log.1'),
                        (Join-Path $userLogDir 'agent.log'), (Join-Path $userLogDir 'agent.log.1'))) {
        if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file -Force; Write-Host "Removed $file" }
    }
    foreach ($dir in @((Join-Path $dataDir 'logs'), $dataDir, $userLogDir)) {
        if ((Test-Path -LiteralPath $dir) -and -not (Get-ChildItem -LiteralPath $dir -Force)) { Remove-Item -LiteralPath $dir -Force }
    }
}
Write-Host "Uninstalled."
