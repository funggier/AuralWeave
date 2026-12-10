param([switch]$ListDevices, [switch]$CollectDeepFilterLicenses)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio Installer/vswhere.exe is unavailable.' }

$vs = (& $vswhere -all -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath |
    Select-Object -First 1)
if ([string]::IsNullOrWhiteSpace($vs)) { throw 'MSVC C++ toolchain is missing.' }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
if (!(Test-Path -LiteralPath $vcvars)) { throw "Missing MSVC environment script: $vcvars" }

$src = Join-Path $root 'src\AuralWeave.Native'
$include = Join-Path $src 'include'
$third = Join-Path $root 'third_party\rnnoise'
$rnSrc = Join-Path $third 'src'
$rnInc = Join-Path $third 'include'
if (!(Test-Path -LiteralPath (Join-Path $third 'COPYING'))) {
    throw 'Pinned RNNoise v0.1.1 source and COPYING file are mandatory; do not auto-download during builds.'
}

$out = Join-Path $root 'build\native'
New-Item -ItemType Directory -Force -Path $out | Out-Null
$rustTool = Join-Path $root 'build\deepfilter-toolchain'
$localCargo = Join-Path $rustTool 'cargo\bin\cargo.exe'
$rustEnvironment = 'set "CARGO_NET_GIT_FETCH_WITH_CLI=true" && set "RUSTFLAGS=-C target-feature=+crt-static" && '
if (Test-Path -LiteralPath $localCargo) {
    $cargo = $localCargo
    $rustEnvironment += 'set "CARGO_HOME=' + (Join-Path $rustTool 'cargo') + '" && ' +
        'set "RUSTUP_HOME=' + (Join-Path $rustTool 'rustup') + '" && '
} else {
    $cargoCommand = Get-Command cargo.exe -ErrorAction SilentlyContinue
    if (!$cargoCommand) { throw 'Rustup and Rust 1.93.0 are required to build the DeepFilterNet3 runtime.' }
    $cargo = $cargoCommand.Source
}
$rustTarget = 'x86_64-pc-windows-msvc'
$rustManifest = Join-Path $root 'src\AuralWeave.DeepFilter\Cargo.toml'
$rustOut = Join-Path $root 'build\deepfilter'
$rustArgs = ' --locked --manifest-path "' + $rustManifest + '"'
$compileDeepFilter = $rustEnvironment + '"' + $cargo + '" +1.93.0 build --release --target ' +
    $rustTarget + ' --target-dir "' + $rustOut + '"' + $rustArgs
$deepFilterOutput = Join-Path $rustOut "$rustTarget\release"
$deepFilterRuntime = Join-Path $deepFilterOutput 'auralweave_deepfilter.dll'
$deepFilterLib = ' "' + (Join-Path $deepFilterOutput 'auralweave_deepfilter.dll.lib') + '" '

$rnNames = @('denoise', 'rnn', 'rnn_data', 'rnn_reader', 'pitch', 'kiss_fft', 'celt_lpc')
$rnFiles = ($rnNames | ForEach-Object { '"' + (Join-Path $rnSrc ($_ + '.c')) + '"' }) -join ' '
$rnObjs = ($rnNames | ForEach-Object { '"' + (Join-Path $out ($_ + '.obj')) + '"' }) -join ' '
$compileRnnoise = 'cl /nologo /O2 /TC /D_USE_MATH_DEFINES /I"' + $rnSrc +
    '" /I"' + $rnInc + '" /c ' + $rnFiles

$vstSdk = Join-Path $root 'third_party\vst3'
$common = '/nologo /std:c++20 /EHsc /O2 /W4 /WX /utf-8 /I"' + $include +
    '" /I"' + $rnInc + '" /I"' + $rnSrc + '" /external:W0 /external:I"' + $vstSdk + '" '
$graph = '"' + (Join-Path $src 'src\route_graph.cpp') + '" '
$resampler = '"' + (Join-Path $src 'src\audio_resampler.cpp') + '" '
$noise = '"' + (Join-Path $src 'src\rnnoise_processor.cpp') + '" '
$deepFilter = '"' + (Join-Path $src 'src\deepfilter_processor.cpp') + '" '
$filterChain = '"' + (Join-Path $src 'src\filter_chain.cpp') + '" '
$voiceFilters = '"' + (Join-Path $src 'src\voice_filters.cpp') + '" '
$vst2 = '"' + (Join-Path $src 'src\vst2_plugin.cpp') + '" '
$vst3 = '"' + (Join-Path $src 'src\vst3_plugin.cpp') + '" '
$vstEditor = '"' + (Join-Path $src 'src\vst_editor_window.cpp') + '" '
$catalog = '"' + (Join-Path $src 'src\device_catalog.cpp') + '" '
$catalogApi = '"' + (Join-Path $src 'src\device_catalog_api.cpp') + '" '
$tests = '"' + (Join-Path $src 'tests\native_smoke.cpp') + '" '
$engine = '"' + (Join-Path $src 'src\audio_engine.cpp') + '" '
$exe = Join-Path $out 'AuralWeaveNativeSmoke.exe'
$dll = Join-Path $out 'AuralWeave.Native.dll'

$compileTests = 'cl ' + $common + $graph + $resampler + $noise + $deepFilter + $filterChain + $voiceFilters + $vst2 + $vst3 + $vstEditor + $catalog +
    $tests + $rnObjs + ' /link ' + $deepFilterLib + 'ole32.lib propsys.lib user32.lib gdi32.lib comctl32.lib /OUT:"' + $exe + '"'
$compileEngine = 'cl ' + $common + '/LD ' + $engine + $resampler + $noise + $deepFilter + $filterChain + $voiceFilters + $vst2 + $vst3 + $vstEditor +
    $catalog + $catalogApi + $rnObjs + ' /link ' + $deepFilterLib + 'ole32.lib propsys.lib user32.lib gdi32.lib comctl32.lib uuid.lib mmdevapi.lib /OUT:"' + $dll + '"'

Push-Location $out
try {
    & cmd.exe /d /s /c ('call "' + $vcvars + '" >nul && ' +
        $compileDeepFilter + ' && ' + $compileRnnoise + ' && ' + $compileTests + ' && ' + $compileEngine)
    if ($LASTEXITCODE -ne 0) { throw "Native compile/link failed ($LASTEXITCODE)" }
    Copy-Item -LiteralPath $deepFilterRuntime -Destination $out -Force
    $metadataCommand = $rustEnvironment + '"' + $cargo + '" +1.93.0 metadata --format-version 1 --offline --filter-platform ' +
        $rustTarget + $rustArgs
    $metadata = & cmd.exe /d /s /c ('call "' + $vcvars + '" >nul && ' + $metadataCommand)
    if ($LASTEXITCODE -ne 0) { throw "DeepFilterNet3 dependency metadata failed ($LASTEXITCODE)" }
    $resolved = ($metadata -join [Environment]::NewLine) | ConvertFrom-Json
    $deepFilterPackage = @($resolved.packages | Where-Object { $_.name -eq 'deep_filter' })
    if ($deepFilterPackage.Count -ne 1) { throw 'Expected the pinned libDF Cargo dependency.' }
    $upstream = Split-Path (Split-Path $deepFilterPackage[0].manifest_path -Parent) -Parent
    $modelFolder = Join-Path $out 'models\deepfilter'
    New-Item -ItemType Directory -Path $modelFolder -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $upstream 'models\DeepFilterNet3_ll_onnx.tar.gz') -Destination $modelFolder -Force
    if ($ListDevices) { & $exe --devices } else { & $exe }
    if ($LASTEXITCODE -ne 0) { throw "Native smoke test failed ($LASTEXITCODE)" }
    if (!(Test-Path -LiteralPath $dll)) { throw 'Native WASAPI DLL was not generated' }
    if ($CollectDeepFilterLicenses) {
        $licenseRoot = Join-Path $out 'deepfilter-licenses'
        New-Item -ItemType Directory -Path $licenseRoot -Force | Out-Null
        foreach ($package in $resolved.packages | Where-Object { $_.source }) {
            $directory = Split-Path $package.manifest_path -Parent
            if ($package.name -eq 'deep_filter') { $directory = Split-Path $directory -Parent }
            $files = Get-ChildItem -LiteralPath $directory -File |
                Where-Object { $_.Name -match '^(LICENSE|LICENCE|COPYING|NOTICE|UNLICENSE)([-._].*)?$' }
            $destination = Join-Path $licenseRoot ($package.name + '-' + $package.version)
            New-Item -ItemType Directory -Path $destination -Force | Out-Null
            foreach ($file in $files) {
                Copy-Item -LiteralPath $file.FullName -Destination $destination -Force
            }
            if ($package.license_file) {
                $declaredLicense = Join-Path (Split-Path $package.manifest_path -Parent) $package.license_file
                Copy-Item -LiteralPath $declaredLicense -Destination $destination -Force
            }
            Set-Content -LiteralPath (Join-Path $destination 'PACKAGE.txt') -Encoding UTF8 -Value @(
                "$($package.name) $($package.version)"
                "License: $($package.license)"
                "Source: $($package.repository)"
            )
        }
    }
    Write-Output "Native WASAPI, RNNoise and DeepFilterNet3 library: $dll"
}
finally { Pop-Location }
