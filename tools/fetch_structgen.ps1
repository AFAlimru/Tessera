# Gets the StructGen SDK (prebuilt library, headers, mapping data) that Tessera links, into
# third_party/StructGen (not in git). Fixed version, checked against its SHA-256.
#   powershell -ExecutionPolicy Bypass -File tools/fetch_structgen.ps1
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$tag    = 'v1.1.0-pre.2'
$file   = 'StructGen-v1.1.0-pre.2-windows-x64-62fc849.zip'
$sha256 = 'eddc93bbed56175c660d1ed436da4050269cdc7aa901f1a8a79eaecd6b5bad4c'

$root  = Join-Path (Split-Path $PSScriptRoot) 'third_party\StructGen'
$stamp = Join-Path $root 'sdk.sha256'
if ((Test-Path $stamp) -and ((Get-Content $stamp -Raw).Trim() -eq $sha256)) {
    "StructGen $tag is already in $root"
    exit 0
}
if (Test-Path $root) { throw "$root holds something else: move it away first" }

$zip = Join-Path ([IO.Path]::GetTempPath()) $file
if (-not (Test-Path $zip) -or (Get-FileHash $zip -Algorithm SHA256).Hash -ne $sha256) {
    Invoke-WebRequest -UseBasicParsing "https://github.com/Cascatelle/StructGen/releases/download/$tag/$file" -OutFile $zip
}
$got = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
if ($got -ne $sha256) { throw "SHA-256 of $file is $got, not $sha256" }
Expand-Archive $zip $root
Set-Content $stamp $sha256 -Encoding ascii
"StructGen $tag -> $root"
