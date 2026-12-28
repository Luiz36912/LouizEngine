# Uso: scripts\build.ps1 [-Config debug|release|server] [-Run] [-Test]
param(
    [ValidateSet('debug', 'release', 'server')] [string]$Config = 'debug',
    [switch]$Run,
    [switch]$Test
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent

# Sem isto o CMake pode escolher outro compilador que esteja no PATH.
$env:CC = 'cl'
$env:CXX = 'cl'

if (-not $env:VSCMD_VER) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Compilador C++ do Visual Studio nao encontrado.' }
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>&1 && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
}
if (-not $env:VULKAN_SDK -and $Config -ne 'server') {
    $env:VULKAN_SDK = [Environment]::GetEnvironmentVariable('VULKAN_SDK', 'Machine')
    if (-not $env:VULKAN_SDK) { throw 'Vulkan SDK nao encontrado.' }
}

# O Ninja descobre os headers de cada arquivo pelo texto do compilador ("Observacao: incluindo
# arquivo"), que muda com a codificacao do console. Sem uma codificacao fixa, um header
# alterado deixaria de recompilar quem o usa.
chcp.com 65001 | Out-Null
$rules = "$root\build\$Config\CMakeFiles\rules.ninja"
$stale = (Test-Path $rules) -and
    ([IO.File]::ReadAllText($rules, [Text.Encoding]::UTF8) -match "msvc_deps_prefix = [^\r\n]*\uFFFD")

$program = if ($Config -eq 'server') { 'server' } else { 'client' }
Push-Location $root
try {
    if ($stale) { cmake --fresh --preset $Config } else { cmake --preset $Config }
    if ($LASTEXITCODE) { throw 'Falha na configuracao.' }
    if ($stale) { cmake --build --preset $Config --target clean }
    cmake --build --preset $Config
    if ($LASTEXITCODE) { throw 'Falha na compilacao.' }
    if ($Test) {
        ctest --preset $Config
        if ($LASTEXITCODE) { throw 'Falha nos testes.' }
    }
    if ($Run) { & "$root\build\$Config\bin\$program.exe" }
} finally {
    Pop-Location
}
