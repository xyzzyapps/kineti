$ErrorActionPreference = "Stop"

$emsdkEnv = "C:\Users\manic\Documents\dev-apps\emsdk\emsdk_env.bat"
if (-not (Test-Path $emsdkEnv)) {
    throw "Emscripten SDK not found at $emsdkEnv"
}

$cmdLine = "call `"$emsdkEnv`" && emcmake cmake -B build-wasm -G Ninja -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_FULLY_DISCONNECTED=ON -Wno-dev && cmake --build build-wasm --parallel"
cmd /c $cmdLine
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

$required = @("web\index.html", "web\index.js", "web\index.wasm")
foreach ($file in $required) {
    if (-not (Test-Path $file)) {
        throw "Expected WASM artifact missing: $file"
    }
    $sizeKb = [math]::Round((Get-Item $file).Length / 1KB, 1)
    Write-Host "Built $file ($sizeKb KB)"
}
