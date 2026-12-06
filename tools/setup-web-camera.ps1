param(
    [Parameter(Mandatory)][string]$DatabaseDirectory,
    [Parameter(Mandatory)][System.Net.IPAddress]$LanAddress
)

$ErrorActionPreference = 'Stop'
if ($LanAddress.AddressFamily -ne [System.Net.Sockets.AddressFamily]::InterNetwork) {
    throw 'Use the management computer IPv4 address.'
}
$dataPath = (Resolve-Path -LiteralPath $DatabaseDirectory).Path
$tlsPath = Join-Path $dataPath 'web-tls'
if (Test-Path -LiteralPath $tlsPath) {
    throw "Certificate directory already exists: $tlsPath. Back it up before replacing certificates."
}
$openssl = (Get-Command openssl.exe -ErrorAction Stop).Source
$staging = Join-Path $dataPath ('web-tls-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $staging | Out-Null
Push-Location $staging
try {
    & $openssl req -x509 -newkey rsa:3072 -nodes -sha256 -days 3650 -subj '/CN=Badge Registration Local CA' -addext 'basicConstraints=critical,CA:TRUE' -addext 'keyUsage=critical,keyCertSign,cRLSign' -keyout ca-key.pem -out ca.pem
    if ($LASTEXITCODE -ne 0) { throw 'CA generation failed.' }
    & $openssl req -new -newkey rsa:2048 -nodes -subj "/CN=$LanAddress" -keyout key.pem -out request.pem
    if ($LASTEXITCODE -ne 0) { throw 'Server key generation failed.' }
    @("subjectAltName=IP:$LanAddress,IP:127.0.0.1", 'extendedKeyUsage=serverAuth',
      'basicConstraints=critical,CA:FALSE', 'keyUsage=critical,digitalSignature,keyEncipherment') |
        Set-Content -Encoding Ascii options.cnf
    & $openssl x509 -req -in request.pem -CA ca.pem -CAkey ca-key.pem -CAcreateserial -days 365 -sha256 -extfile options.cnf -out certificate.pem
    if ($LASTEXITCODE -ne 0) { throw 'Server certificate signing failed.' }
    & $openssl x509 -in ca.pem -outform der -out BadgeRegistrationCA.cer
    if ($LASTEXITCODE -ne 0) { throw 'CA export failed.' }
    Remove-Item -LiteralPath ca-key.pem,request.pem,options.cnf,ca.srl,ca.pem
} finally {
    Pop-Location
}
Move-Item -LiteralPath $staging -Destination $tlsPath
Write-Host "Trust only $tlsPath\BadgeRegistrationCA.cer on client devices."
Write-Host "Restart management listening and open https://${LanAddress}:17894/"
