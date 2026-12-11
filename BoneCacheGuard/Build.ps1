param([string]$GameDirectory = 'D:\SteamLibrary\steamapps\common\Left 4 Dead 2')

$ErrorActionPreference = 'Stop'
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$visualStudio = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $visualStudio) { throw 'MSVC x86 is required.' }
$setup = Join-Path $visualStudio 'VC\Auxiliary\Build\vcvars32.bat'
$sdk = Join-Path $GameDirectory 'bin\neko\plugins'
$imports = Join-Path (Split-Path $PSScriptRoot) 'L4NModelSelect'
$objects = (New-Item -ItemType Directory -Path (Join-Path $env:TEMP ('bone-cache-guard-' + [guid]::NewGuid()))).FullName

# The available compiler has no Windows SDK libs. Build the same minimal
# kernel32 and bcrypt import libraries used by L4NModelSelect.
function Resolve-UndecoratedImports([string]$Library, [int]$Expected) {
    $data = [IO.File]::ReadAllBytes($Library)
    $count = 0
    for ($member = 8; $member + 60 -le $data.Length; $member = $offset + $length + ($length % 2)) {
        $length = [int][Text.Encoding]::ASCII.GetString($data, $member + 48, 10).Trim()
        $offset = $member + 60
        if ($length -lt 20 -or $offset + $length -gt $data.Length) { continue }
        if ([BitConverter]::ToUInt16($data, $offset) -ne 0 -or
            [BitConverter]::ToUInt16($data, $offset + 2) -ne 65535 -or
            [BitConverter]::ToUInt16($data, $offset + 6) -ne 0x14c) { continue }
        $data[$offset + 18] = ($data[$offset + 18] -band 3) -bor (3 -shl 2)
        $count++
    }
    if ($count -ne $Expected) { throw "Unexpected import layout in $Library." }
    [IO.File]::WriteAllBytes($Library, $data)
}

try {
    $command = 'call "{0}" && lib /nologo /machine:x86 /def:"{1}\kernel32.def" /out:"{2}\kernel32.lib" && lib /nologo /machine:x86 /def:"{1}\bcrypt.def" /out:"{2}\bcrypt.lib"' -f $setup, $imports, $objects
    & cmd.exe /d /c $command
    if ($LASTEXITCODE) { throw 'Import library generation failed.' }
    Resolve-UndecoratedImports (Join-Path $objects 'kernel32.lib') 21
    Resolve-UndecoratedImports (Join-Path $objects 'bcrypt.lib') 6

    $command = 'call "{0}" && cl /nologo /std:c++20 /utf-8 /O2 /W4 /GR- /GS- /Zl /Zc:threadSafeInit- /LD /I"{3}" "{1}\BoneCacheGuard.cpp" /Fo"{2}\guard.obj" /link /NODEFAULTLIB /NOENTRY /IMPLIB:"{2}\guard.lib" /OUT:"{2}\BoneCacheGuard.dll" "{2}\kernel32.lib" "{2}\bcrypt.lib"' -f $setup, $PSScriptRoot, $objects, $sdk
    & cmd.exe /d /c $command
    if ($LASTEXITCODE) { throw 'Plugin build failed.' }
    $command = 'call "{0}" && cl /nologo /std:c++20 /utf-8 /O2 /W4 /GR- /GS- /Zl /Zc:threadSafeInit- /I"{3}" "{1}\Test.cpp" /Fo"{2}\test.obj" /link /NODEFAULTLIB /ENTRY:TestMain /SUBSYSTEM:CONSOLE /OUT:"{2}\BoneCacheGuardTest.exe" "{2}\kernel32.lib" "{2}\bcrypt.lib"' -f $setup, $PSScriptRoot, $objects, $sdk
    & cmd.exe /d /c $command
    if ($LASTEXITCODE) { throw 'Test build failed.' }
    $env:L4D2_GUARD_TEST_SERVER = Join-Path $GameDirectory 'left4dead2\bin\server.dll'
    $env:L4D2_GUARD_TEST_DLL = Join-Path $objects 'BoneCacheGuard.dll'
    try {
        & (Join-Path $objects 'BoneCacheGuardTest.exe')
        if ($LASTEXITCODE) { throw "Bone cache guard check $LASTEXITCODE failed." }
    } finally {
        Remove-Item Env:L4D2_GUARD_TEST_SERVER -ErrorAction SilentlyContinue
        Remove-Item Env:L4D2_GUARD_TEST_DLL -ErrorAction SilentlyContinue
    }
    Copy-Item -LiteralPath (Join-Path $objects 'BoneCacheGuard.dll') -Destination $PSScriptRoot
    Write-Output 'Verified the shipped DLL callback on the installed server image, plus guarded and normal branches on fixture slots.'
} finally {
    Get-ChildItem -LiteralPath $objects -File | ForEach-Object { Remove-Item -LiteralPath $_.FullName }
    Remove-Item -LiteralPath $objects
}
