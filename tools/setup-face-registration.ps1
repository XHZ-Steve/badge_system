param([Parameter(Mandatory)][string]$AppDirectory)

$ErrorActionPreference = "Stop"
$appPath = (Resolve-Path -LiteralPath $AppDirectory).Path
if (-not (Test-Path -LiteralPath (Join-Path $appPath 'tools/face_lookup.py'))) {
    throw 'Select the built application directory containing tools/face_lookup.py.'
}

$runtime = Join-Path $appPath 'face-runtime'
& python -m venv $runtime
if ($LASTEXITCODE -ne 0) { throw 'Python virtual environment creation failed.' }
& (Join-Path $runtime 'Scripts/python.exe') -m pip install 'opencv-python-headless==4.13.0.92'
if ($LASTEXITCODE -ne 0) { throw 'OpenCV installation failed.' }

$models = New-Item -Path (Join-Path $appPath 'face-models') -ItemType Directory -Force
$revision = '48b10fa505aeb51fbd127fc60a5c660040e823b7'
$files = @(
    @('face_detection_yunet', 'face_detection_yunet_2023mar.onnx',
      '8F2383E4DD3CFBB4553EA8718107FC0423210DC964F9F4280604804ED2552FA4'),
    @('face_recognition_sface', 'face_recognition_sface_2021dec.onnx',
      '0BA9FBFA01B5270C96627C4EF784DA859931E02F04419C829E83484087C34E79',
      'https://media.githubusercontent.com/media/opencv/opencv_zoo/48b10fa505aeb51fbd127fc60a5c660040e823b7/models/face_recognition_sface/face_recognition_sface_2021dec.onnx'),
    @('genderage', 'genderage.onnx',
      '4FDE69B1C810857B88C64A335084F1C3FE8F01246C9A191B48C7BB756D6652FB',
      'https://huggingface.co/lithiumice/insightface/resolve/main/models/buffalo_l/genderage.onnx')
)
foreach ($model in $files) {
    $target = Join-Path $models.FullName $model[1]
    if ((Test-Path -LiteralPath $target) -and (Get-FileHash -LiteralPath $target).Hash -eq $model[2]) {
        continue
    }
    $temporary = "$target.download"
    try {
        $url = $model[3]
        & curl.exe --fail --location --retry 2 --max-time 240 --output $temporary $url
        if ($LASTEXITCODE -ne 0) { throw "Download failed for $($model[1])." }
        if ((Get-FileHash -LiteralPath $temporary).Hash -ne $model[2]) {
            throw "SHA-256 mismatch for $($model[1])."
        }
        Move-Item -LiteralPath $temporary -Destination $target -Force
    } finally {
        if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary }
    }
}
Write-Host 'Face registration components installed.'
