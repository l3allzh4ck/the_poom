# Builds Jay's games for the POOM, one GAME SLOT .bin per game, into out\.
#
#   .\build_all.ps1                         all games
#   .\build_all.ps1 BalloonBabe,TireTester  only these (folder names in main\jay)
#
# Run it from an ESP-IDF PowerShell (after export.ps1), in this folder.
# A game that fails is listed at the end; the others still build.
param([string[]]$Games)

Set-Location $PSScriptRoot
$all = Get-ChildItem -Directory (Join-Path $PSScriptRoot "main\jay") | Sort-Object Name | ForEach-Object { $_.Name }
if (-not $Games -or $Games.Count -eq 0) { $Games = $all }

New-Item -ItemType Directory -Force -Path (Join-Path $PSScriptRoot "out") | Out-Null
$bin = Join-Path $PSScriptRoot "build\poom_jay_games.bin"
$results = @()

foreach ($g in $Games) {
    if ($all -notcontains $g) {
        $results += "UNKNOWN $g (no folder main\jay\$g)"
        continue
    }
    Write-Host ""
    Write-Host "=== Building $g ===" -ForegroundColor Cyan
    if (Test-Path $bin) { Remove-Item $bin -Force }
    idf.py "-DJAY_GAME=$g" build
    if (($LASTEXITCODE -eq 0) -and (Test-Path $bin)) {
        $dest = Join-Path $PSScriptRoot "out\$g.bin"
        Copy-Item $bin $dest -Force
        $results += "OK      $g  ->  out\$g.bin"
    } else {
        $results += "FAILED  $g"
    }
}

Write-Host ""
Write-Host "=== Results ===" -ForegroundColor Cyan
foreach ($r in $results) {
    if ($r.StartsWith("OK")) { Write-Host $r -ForegroundColor Green } else { Write-Host $r -ForegroundColor Red }
}
