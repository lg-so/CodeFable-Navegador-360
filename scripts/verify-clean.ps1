param(
    [switch]$Offline
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("cf360-clean-" + [guid]::NewGuid().ToString("N").Substring(0, 8))

Write-Output "=== Validacao em diretorio temporario limpo (sem .work nem ZIP opcional) ==="
Write-Output "Origem: $root"
Write-Output "Destino limpo: $tmp"

New-Item -ItemType Directory -Force -Path $tmp | Out-Null
try {
    $itemsToCopy = @('README.md', '.gitignore', 'assets', 'src', 'apps', 'tools', 'scripts', 'tests', 'docs')
    foreach ($item in $itemsToCopy) {
        $srcPath = Join-Path $root $item
        if (Test-Path $srcPath) {
            Copy-Item -Recurse -Force $srcPath (Join-Path $tmp $item)
        }
    }

    if (Test-Path (Join-Path $tmp ".work")) {
        throw ".work nao deveria existir na copia limpa"
    }

    $argsList = @((Join-Path $tmp "tests\run_tests.mjs"))
    if ($Offline) { $argsList += "--offline" }

    & node @argsList
    if ($LASTEXITCODE -ne 0) {
        throw "run_tests.mjs falhou na copia limpa com codigo $LASTEXITCODE"
    }
    Write-Output "PASS: copia limpa validada com sucesso sem materiais facultativos."
}
finally {
    if (Test-Path $tmp) {
        Remove-Item -Recurse -Force $tmp
    }
}
