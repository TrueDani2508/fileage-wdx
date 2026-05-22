[CmdletBinding()]
param(
    [ValidateSet('x64', 'x86')]
    [string]$Platform = 'x64',

    [ValidateSet('Release', 'Debug')]
    [string]$Configuration = 'Release',

    [switch]$NoPackage
)

$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Source = Join-Path $Root 'src\age_wdx.cpp'
$DefinitionName = if ($Platform -eq 'x64') { 'age_wdx64.def' } else { 'age_wdx32.def' }
$Definition = Join-Path $Root "src\$DefinitionName"
$Dist = Join-Path $Root 'dist'
$OutputName = if ($Platform -eq 'x64') { 'FileAge.wdx64' } else { 'FileAge.wdx' }
$Output = Join-Path $Dist $OutputName
$Object = Join-Path $Dist 'age_wdx.obj'
$ImportLibrary = Join-Path $Dist 'age_wdx.lib'
$Machine = if ($Platform -eq 'x64') { '/MACHINE:X64' } else { '/MACHINE:X86' }

function Find-VcVarsAll {
    $VsWhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $VsWhere) {
        $InstallPath = & $VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($InstallPath) {
            $Candidate = Join-Path $InstallPath 'VC\Auxiliary\Build\vcvarsall.bat'
            if (Test-Path $Candidate) {
                return $Candidate
            }
        }
    }

    $Roots = @(
        'C:\Program Files\Microsoft Visual Studio',
        'C:\Program Files (x86)\Microsoft Visual Studio'
    )

    foreach ($SearchRoot in $Roots) {
        if (-not (Test-Path $SearchRoot)) {
            continue
        }

        $Candidate = Get-ChildItem $SearchRoot -Recurse -Filter vcvarsall.bat -ErrorAction SilentlyContinue |
            Select-Object -First 1 -ExpandProperty FullName
        if ($Candidate) {
            return $Candidate
        }
    }

    return $null
}

function Quote-CmdArgument([string]$Value) {
    return '"' + ($Value -replace '"', '\"') + '"'
}

New-Item -ItemType Directory -Force -Path $Dist | Out-Null

$CompileArgs = @('/nologo', '/EHsc', '/LD', '/W4', '/MT')
if ($Configuration -eq 'Release') {
    $CompileArgs += @('/O2', '/DNDEBUG')
} else {
    $CompileArgs += @('/Od', '/Zi', '/DDEBUG')
}

$CompileArgs += @(
    "/Fo:$Object",
    $Source,
    '/link',
    "/DEF:$Definition",
    "/OUT:$Output",
    "/IMPLIB:$ImportLibrary",
    $Machine,
    '/SUBSYSTEM:WINDOWS'
)

$Cl = Get-Command cl.exe -ErrorAction SilentlyContinue
if ($Cl) {
    & $Cl.Source @CompileArgs
} else {
    $VcVarsAll = Find-VcVarsAll
    if (-not $VcVarsAll) {
        throw 'MSVC cl.exe was not found. Install Visual Studio Build Tools with the C++ workload, then run .\build.ps1 again.'
    }

    $Command = (Quote-CmdArgument $VcVarsAll) + " $Platform >nul && cl " + (($CompileArgs | ForEach-Object { Quote-CmdArgument $_ }) -join ' ')
    cmd.exe /d /s /c $Command
}

if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE."
}

Remove-Item (Join-Path $Dist 'Age.exp') -Force -ErrorAction SilentlyContinue
Remove-Item (Join-Path $Dist 'Age.lib') -Force -ErrorAction SilentlyContinue
Remove-Item (Join-Path $Dist 'age_wdx.exp') -Force -ErrorAction SilentlyContinue
Remove-Item (Join-Path $Dist 'age_wdx.lib') -Force -ErrorAction SilentlyContinue
Remove-Item (Join-Path $Root 'age_wdx.exp') -Force -ErrorAction SilentlyContinue
Remove-Item (Join-Path $Root 'age_wdx.lib') -Force -ErrorAction SilentlyContinue
Remove-Item $Object -Force -ErrorAction SilentlyContinue

$PluginInstall = Join-Path $Dist 'pluginst.inf'
@"
[plugininstall]
description=FileAge WDX - age column content plugin
type=wdx
file=$OutputName
defaultdir=FileAge
defaultextension=wdx
"@ | Set-Content -Path $PluginInstall -Encoding ASCII

if (-not $NoPackage) {
    $Package = Join-Path $Dist "FileAgeWdx-$Platform.zip"
    Remove-Item $Package -Force -ErrorAction SilentlyContinue
    Compress-Archive -Path $Output, $PluginInstall -DestinationPath $Package
    Write-Host "Built $Output"
    Write-Host "Packaged $Package"
} else {
    Write-Host "Built $Output"
}
