param(
    [string]$GameDirectory = 'D:\SteamLibrary\steamapps\common\Left 4 Dead 2',
    [switch]$Verify
)

$ErrorActionPreference = 'Stop'
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $installation) { throw 'MSVC x86 is required.' }
$setup = Join-Path $installation 'VC\Auxiliary\Build\vcvars32.bat'
$sdk = Join-Path $GameDirectory 'bin\neko\plugins'
if (-not (Test-Path -LiteralPath (Join-Path $sdk 'l4n_plugin.h') -PathType Leaf)) {
    throw 'The L4N SDK header is missing from the game directory.'
}

$objects = (New-Item -ItemType Directory -Path (Join-Path $env:TEMP ('l4n-select-' + [guid]::NewGuid()))).FullName
# MSVC links these x86 functions by their stdcall symbols. The Windows DLLs
# export plain names, which is indicated by IMPORT_OBJECT_NAME_UNDECORATE.
function Set-UndecoratedImports([string]$Path, [int]$ExpectedCount) {
    $data = [IO.File]::ReadAllBytes($Path)
    $changed = 0
    for ($member = 8; $member + 60 -le $data.Length; $member = $start + $size + ($size % 2)) {
        $size = [int][Text.Encoding]::ASCII.GetString($data, $member + 48, 10).Trim()
        $start = $member + 60
        if ($size -lt 20 -or $start + $size -gt $data.Length) { continue }
        if ([BitConverter]::ToUInt16($data, $start) -ne 0 -or [BitConverter]::ToUInt16($data, $start + 2) -ne 65535 -or
            [BitConverter]::ToUInt16($data, $start + 6) -ne 0x14c) { continue }
        $data[$start + 18] = ($data[$start + 18] -band 3) -bor (3 -shl 2)
        $changed++
    }
    if ($changed -ne $ExpectedCount) { throw "Unexpected number of short imports in $Path" }
    [IO.File]::WriteAllBytes($Path, $data)
}

try {
    $command = 'call "{0}" && lib /nologo /machine:x86 /def:"{1}\kernel32.def" /out:"{2}\kernel32.lib" && lib /nologo /machine:x86 /def:"{1}\bcrypt.def" /out:"{2}\bcrypt.lib"' -f $setup, $PSScriptRoot, $objects
    & cmd.exe /d /c $command
    if ($LASTEXITCODE -ne 0) { throw 'Import library creation failed.' }
    Set-UndecoratedImports (Join-Path $objects 'kernel32.lib') 21
    Set-UndecoratedImports (Join-Path $objects 'bcrypt.lib') 6
    $command = 'call "{0}" && cl /nologo /std:c++20 /utf-8 /O2 /W4 /GR- /GS- /Zl /Zc:threadSafeInit- /LD /I"{3}" "{1}\L4NModelSelect.cpp" /Fo"{2}\plugin.obj" /link /NODEFAULTLIB /NOENTRY /IMPLIB:"{2}\L4NModelSelect.lib" /OUT:"{1}\L4NModelSelect.dll" "{2}\kernel32.lib" "{2}\bcrypt.lib"' -f $setup, $PSScriptRoot, $objects, $sdk
    & cmd.exe /d /c $command
    if ($LASTEXITCODE -ne 0) { throw 'L4NModelSelect compilation failed.' }
    if ($Verify) {
        $command = 'call "{0}" && cl /nologo /std:c++20 /utf-8 /O2 /W4 /GR- /GS- /Zl /Zc:threadSafeInit- /I"{3}" "{1}\Test.cpp" /Fo"{2}\test.obj" /link /NODEFAULTLIB /ENTRY:TestMain /SUBSYSTEM:CONSOLE /OUT:"{2}\L4NModelSelectTest.exe" "{2}\kernel32.lib" "{2}\bcrypt.lib"' -f $setup, $PSScriptRoot, $objects, $sdk
        & cmd.exe /d /c $command
        if ($LASTEXITCODE -ne 0) { throw 'Test build failed.' }
        $env:L4N_MODEL_SELECT_TEST_NATIVE = Join-Path $GameDirectory 'bin\left4neko.dll'
        $env:L4N_MODEL_SELECT_TEST_DLL = Join-Path $PSScriptRoot 'L4NModelSelect.dll'
        $env:L4N_MODEL_SELECT_TEST_EVO = Join-Path $GameDirectory 'bin\neko\plugins\L4d2evomodel.dll'
        try {
            & (Join-Path $objects 'L4NModelSelectTest.exe')
            if ($LASTEXITCODE -ne 0) { throw "L4N Model Select test failed at check $LASTEXITCODE." }
            Write-Output 'DLL loading, native build checks, name lookup, paired assets, and fallback tests passed.'
        } finally {
            Remove-Item Env:L4N_MODEL_SELECT_TEST_NATIVE
            Remove-Item Env:L4N_MODEL_SELECT_TEST_DLL
            Remove-Item Env:L4N_MODEL_SELECT_TEST_EVO
        }
    }
} finally {
    Get-ChildItem -LiteralPath $objects -File | ForEach-Object { Remove-Item -LiteralPath $_.FullName }
    Remove-Item -LiteralPath $objects
}
