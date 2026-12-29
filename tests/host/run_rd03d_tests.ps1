param([string]$Compiler = "gcc")
$ErrorActionPreference = "Stop"
$root = Resolve-Path "$PSScriptRoot\..\.."
$out = Join-Path $root "build\host-rd03d"
New-Item -ItemType Directory -Force -Path $out | Out-Null
& $Compiler -std=gnu17 -Wall -Wextra -Werror `
    -I "$root\components\rd03d_link\include" `
    "$root\tests\host\test_rd03d_proto.c" "$root\components\rd03d_link\rd03d_proto.c" `
    -o "$out\test_rd03d_proto.exe"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& "$out\test_rd03d_proto.exe"
exit $LASTEXITCODE
