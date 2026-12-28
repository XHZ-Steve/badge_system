$ErrorActionPreference = 'Stop'

$projectDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$sdkCandidates = @(
    $env:ANDROID_HOME,
    (Join-Path $env:LOCALAPPDATA 'Android\Sdk'),
    (Join-Path $env:USERPROFILE '.codex\visualizations\2026\10\31\01a1904b-1b72-7012-ad03-83452617bc42\AgentPaw\sdk')
) | Where-Object { $_ -and (Test-Path -LiteralPath $_) }
$sdkDir = $sdkCandidates | Select-Object -First 1
if (-not $sdkDir) { throw 'Android SDK directory not found.' }
$buildToolsDir = Get-ChildItem -Path (Join-Path $sdkDir 'build-tools') -Directory |
    Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty FullName
$androidJar = Join-Path $sdkDir 'platforms\android-36\android.jar'
$workDir = Join-Path $projectDir 'manual-build'
$resolvedProject = [IO.Path]::GetFullPath($projectDir)
$resolvedWork = [IO.Path]::GetFullPath($workDir)
if (-not $resolvedWork.StartsWith($resolvedProject, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Refusing to clean a build directory outside the Android project.'
}
if (Test-Path -LiteralPath $resolvedWork) { Remove-Item -LiteralPath $resolvedWork -Recurse -Force }
New-Item -ItemType Directory -Path $resolvedWork | Out-Null
New-Item -ItemType Directory -Path (Join-Path $resolvedWork 'classes') | Out-Null
New-Item -ItemType Directory -Path (Join-Path $resolvedWork 'generated') | Out-Null
New-Item -ItemType Directory -Path (Join-Path $resolvedWork 'dex') | Out-Null

$aapt2 = Join-Path $buildToolsDir 'aapt2.exe'
$aapt = Join-Path $buildToolsDir 'aapt.exe'
$d8 = Join-Path $buildToolsDir 'd8.bat'
$zipalign = Join-Path $buildToolsDir 'zipalign.exe'
$apksigner = Join-Path $buildToolsDir 'apksigner.bat'
$javac = 'C:\Program Files\Java\jdk-17\bin\javac.exe'
$jar = 'C:\Program Files\Java\jdk-17\bin\jar.exe'
$manifest = Join-Path $projectDir 'app\src\main\AndroidManifest.xml'
$resources = Join-Path $projectDir 'app\src\main\res'
$javaDir = Join-Path $projectDir 'app\src\main\java\com\badgesystem\proofuploader'
$sources = Get-ChildItem -Path $javaDir -Filter '*.java' | ForEach-Object { $_.FullName }
$compiledResources = Join-Path $resolvedWork 'resources.zip'
$unsignedApk = Join-Path $resolvedWork 'unsigned.apk'
$alignedApk = Join-Path $resolvedWork 'aligned.apk'
$classesJar = Join-Path $resolvedWork 'classes.jar'

foreach ($required in @($aapt2, $aapt, $d8, $zipalign, $apksigner, $javac, $jar, $androidJar)) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Missing Android build dependency: $required" }
}

& $aapt2 compile --dir $resources -o $compiledResources
if ($LASTEXITCODE -ne 0) { throw 'aapt2 compile failed' }
& $aapt2 link -I $androidJar --manifest $manifest --java (Join-Path $resolvedWork 'generated') `
    --min-sdk-version 29 --target-sdk-version 36 --version-code 1 --version-name 1.0 `
    -o $unsignedApk $compiledResources
if ($LASTEXITCODE -ne 0) { throw 'aapt2 link failed' }

$generatedR = Join-Path $resolvedWork 'generated\com\badgesystem\proofuploader\R.java'
& $javac -encoding UTF-8 -source 17 -target 17 -cp $androidJar `
    -d (Join-Path $resolvedWork 'classes') $generatedR @sources
if ($LASTEXITCODE -ne 0) { throw 'javac failed' }
& $jar cf $classesJar -C (Join-Path $resolvedWork 'classes') .
if ($LASTEXITCODE -ne 0) { throw 'jar failed' }
& $d8 --lib $androidJar --min-api 29 --output (Join-Path $resolvedWork 'dex') $classesJar
if ($LASTEXITCODE -ne 0) { throw 'd8 failed' }
Copy-Item -LiteralPath (Join-Path $resolvedWork 'dex\classes.dex') -Destination (Join-Path $resolvedWork 'classes.dex')
Push-Location $resolvedWork
try { & $aapt add $unsignedApk classes.dex } finally { Pop-Location }
if ($LASTEXITCODE -ne 0) { throw 'adding classes.dex failed' }
& $zipalign -f 4 $unsignedApk $alignedApk
if ($LASTEXITCODE -ne 0) { throw 'zipalign failed' }

$debugKeystore = Join-Path $env:USERPROFILE '.android\debug.keystore'
if (-not (Test-Path -LiteralPath $debugKeystore)) { throw "Debug keystore not found: $debugKeystore" }
$outputDir = Join-Path $projectDir 'app\build\outputs\apk\debug'
New-Item -ItemType Directory -Force -Path $outputDir | Out-Null
$outputApk = Join-Path $outputDir 'badge-proof-uploader-debug.apk'
& $apksigner sign --ks $debugKeystore --ks-key-alias androiddebugkey `
    --ks-pass pass:android --key-pass pass:android --out $outputApk $alignedApk
if ($LASTEXITCODE -ne 0) { throw 'APK signing failed' }
& $apksigner verify --verbose $outputApk
if ($LASTEXITCODE -ne 0) { throw 'APK verification failed' }
Write-Host "APK ready: $outputApk"
