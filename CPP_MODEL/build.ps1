param(
    [switch]$Test,
    [string]$Compiler = 'C:\msys64\mingw64\bin\gcc.exe'
)

$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath $Compiler)) {
    $compilerCommand = Get-Command gcc -ErrorAction Stop
    $Compiler = $compilerCommand.Source
}

$buildDirectory = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Path $buildDirectory -Force | Out-Null
$commonArguments = @('-std=gnu11', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-static')
$executable = Join-Path $buildDirectory 'vm.exe'
# Keep the original vm.cpp filename; compile its contents and the support files as C.
$sources = @('vm.cpp', 'serial_sim.c', 'ps2_sim.c', 'serial_monitor.c', 'desktop_app.c') | ForEach-Object { Join-Path $PSScriptRoot $_ }
& $Compiler @commonArguments '-x' 'c' @sources '-o' $executable '-mwindows' '-luser32' '-lgdi32'
if ($LASTEXITCODE -ne 0) { throw 'Model build failed. Use the MSYS2 MinGW-w64 GCC compiler.' }
Write-Output "Built $executable"

if ($Test) {
    $transportTests = Join-Path $buildDirectory 'serial_sim_tests.exe'
    & $Compiler @commonArguments (Join-Path $PSScriptRoot 'tests\serial_sim_tests.c') (Join-Path $PSScriptRoot 'serial_sim.c') '-o' $transportTests
    if ($LASTEXITCODE -ne 0) { throw 'Serial transport test build failed.' }
    & $transportTests
    if ($LASTEXITCODE -ne 0) { throw 'Serial transport tests failed.' }
    & python (Join-Path $PSScriptRoot 'tests\test_vm_serial.py') '--exe' $executable
    if ($LASTEXITCODE -ne 0) { throw 'VM integration tests failed.' }
    & python (Join-Path $PSScriptRoot 'tests\test_vm_stack.py') '--exe' $executable
    if ($LASTEXITCODE -ne 0) { throw 'VM stack instruction tests failed.' }
    & python (Join-Path $PSScriptRoot 'tests\test_c_compiler.py') '--exe' $executable
    if ($LASTEXITCODE -ne 0) { throw 'C compiler tests failed.' }
    & python (Join-Path $PSScriptRoot 'tests\test_firmware_on_pc.py')
    if ($LASTEXITCODE -ne 0) { throw 'Firmware tests failed.' }
}
