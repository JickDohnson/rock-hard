# Works on the Windows version of Rock Hard, on Windows. In PowerShell, from this folder:
#   powershell -ExecutionPolicy Bypass -File dev.ps1 build
#   powershell -ExecutionPolicy Bypass -File dev.ps1 install -Mods "C:\...\mods"          the new rock-hard.dll, app and page, into a mod that is there already
#   powershell -ExecutionPolicy Bypass -File dev.ps1 install -Mods "C:\...\mods" -From "...\mod-to-install"      everything, the first time
#   powershell -ExecutionPolicy Bypass -File dev.ps1 test -Script phone -From "...\mod-to-install"               plays through the mod without GTA (test\win)
#   powershell -ExecutionPolicy Bypass -File dev.ps1 log -Mods "C:\...\mods"
# Needs git, and Python with zig: python -m pip install ziglang
param([Parameter(Mandatory = $true)][ValidateSet("build", "install", "test", "log")][string]$Do, [string]$Mods, [string]$From, [string]$Script = "phone", [int]$SettleMs = 20000, [switch]$StageOnly)
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
$cache = Join-Path $PSScriptRoot ".cache/win"

function Find-Python {
    foreach ($p in "python", "python3", "py") {
        if (Get-Command $p -ErrorAction SilentlyContinue) { & $p -c "import ziglang"; if ($LASTEXITCODE -eq 0) { return $p } }
    }
    throw "Python with zig isn't here. Install Python, then: python -m pip install ziglang"
}
function Get-Source($name, $repo, $commit) {
    $to = Join-Path $cache $name
    if (Test-Path $to) { return }
    git clone -q "https://github.com/$repo" $to
    if ($LASTEXITCODE -ne 0) { throw "could not get $repo" }
    git -C $to checkout -q $commit
    if ($LASTEXITCODE -ne 0) { throw "$repo has no $commit" }
}
function Invoke-Zig { & $script:py -m ziglang @args; if ($LASTEXITCODE -ne 0) { throw "it did not compile" } }
function Build-Hooks($out) {
    New-Item -ItemType Directory -Force $out | Out-Null
    Get-Source "minhook" "TsudaKageyu/minhook" "6c159f4"
    Get-Source "DirectX-Headers" "microsoft/DirectX-Headers" "364a2f4"
    foreach ($c in "buffer", "hook", "trampoline", "hde/hde64") {
        $o = Join-Path $out ((Split-Path $c -Leaf) + ".o")
        if (-not (Test-Path $o)) { Invoke-Zig cc -target x86_64-windows-gnu -O2 "-I$cache/minhook/include" -c "$cache/minhook/src/$c.c" -o $o }
    }
}
$flags = @("-target", "x86_64-windows-gnu", "-O2", "-DUNICODE", "-D_UNICODE", "-std=c++20", "-fms-extensions", "-isystem", "$cache/DirectX-Headers/include", "-isystem", "$cache/DirectX-Headers/include/directx", "-I$cache/minhook/include")
$hooks = "buffer", "hook", "trampoline", "hde64"

function Build-Mod($out, $settle) {
    Build-Hooks $out
    $version = ([regex]'(?m)^version = "(.*)"').Match((Get-Content -Raw "mod/mod.toml")).Groups[1].Value
    Set-Content -Encoding ascii (Join-Path $out "version.h") "#define RH_VERSION `"$version`""
    $o = $hooks | ForEach-Object { Join-Path $out "$_.o" }
    Invoke-Zig c++ @flags -Wall -Wextra -Wno-unused-parameter -Wno-microsoft -Wno-missing-field-initializers -Wno-unknown-attributes -Wno-ignored-attributes -Wno-cast-function-type -include "$out/version.h" "-DRH_SETTLE_MS=$settle" -shared -s mod/src/win/host.cpp mod/src/rock_hard.cpp @o -o "$out/rock-hard.dll" -luser32 -lpsapi -lbcrypt
    Write-Host "built: $out/rock-hard.dll"
}
# The app's own files and the page. The engine (_framework), the art and Electron stay as they are.
function Copy-App($mod) {
    $app = Join-Path $mod "app/resources/app"
    if (-not (Test-Path $app)) { throw "$mod isn't Rock Hard's folder" }
    Copy-Item app/*.js, app/glass.html, app/package.json $app -Force
    Copy-Item game/Bridge/wwwroot/* (Join-Path $app "game") -Recurse -Force
    Copy-Item mod/icon.rgba, mod/label.rgba $mod -Force
}

switch ($Do) {
    "build" { $py = Find-Python; Build-Mod (Join-Path $cache "out") $SettleMs }
    "install" {
        if (-not $Mods -or -not (Test-Path $Mods)) { throw "-Mods: which folder?" }
        $py = Find-Python
        Build-Mod (Join-Path $cache "out") $SettleMs
        if ($From) { Copy-Item (Join-Path $From "rock-hard") $Mods -Recurse -Force }
        try { Copy-Item (Join-Path $cache "out/rock-hard.dll") $Mods -Force } catch { throw "rock-hard.dll can't be replaced. Close GTA and the port first." }
        Copy-App (Join-Path $Mods "rock-hard")
        Write-Host "installed in $Mods"
    }
    "log" { Get-Content (Join-Path $Mods "rock-hard.log") }
    "test" {
        if (-not $From) { throw "-From: the folder with a finished mod (rock-hard and its app)" }
        $py = Find-Python
        $steps = Join-Path $PSScriptRoot "test/win/$Script.txt"
        if (-not (Test-Path $steps)) { throw "no test/win/$Script.txt" }
        $t = Join-Path $cache "test"
        Build-Mod (Join-Path $cache "test-out") 3000
        New-Item -ItemType Directory -Force (Join-Path $t "mods") | Out-Null
        if (-not (Test-Path (Join-Path $t "mods/rock-hard"))) { Copy-Item (Join-Path $From "rock-hard") (Join-Path $t "mods") -Recurse }
        Copy-Item (Join-Path $cache "test-out/rock-hard.dll") (Join-Path $t "mods") -Force
        Copy-App (Join-Path $t "mods/rock-hard")
        $page = Join-Path $t "mods/rock-hard/app/resources/app/game"      # the test song, whatever game is packed in
        Copy-Item demo/* $page -Recurse -Force
        Copy-Item test/hooks.js $page -Force
        $index = Join-Path $page "index.html"
        $html = [IO.File]::ReadAllText($index)
        [IO.File]::WriteAllText($index, $html.Replace('<script type="module" src="main.js">', '<script type="module" src="hooks.js"></script><script type="module" src="main.js">'))
        $over = "off"
        if ($Script -like "over*" -or $Script -like "mouse*" -or $Script -like "*-over") { $over = "on" }
        Set-Content -Encoding ascii (Join-Path $t "mods/rock-hard.ini") "window = $over", "console_window = $over"
        foreach ($d in @("GAMEINPUT", "gameinput"), @("VICEHOOK", "ViceHook"), @("VISE", "vise_core")) {
            Invoke-Zig c++ @flags -w -shared "-D$($d[0])" test/win/fake_dlls.cpp -o "$t/$($d[1]).dll"
            if ($d[0] -eq "GAMEINPUT") { Copy-Item (Join-Path $t "fake_dlls.lib") (Join-Path $t "gameinput.lib") -Force }
        }
        $o = $hooks | ForEach-Object { Join-Path $cache "test-out/$_.o" }
        Invoke-Zig c++ @flags -w test/win/fake_port.cpp @o "$t/gameinput.lib" -o "$t/fake_port.exe" -ld3d12 -ldxgi -luser32 -ld3dcompiler_47
        Copy-Item $steps (Join-Path $t "script.txt") -Force
        Write-Host "ready: $t"
        if (-not $StageOnly) { Push-Location $t; try { & "./fake_port.exe" script.txt } finally { Pop-Location } }
    }
}
