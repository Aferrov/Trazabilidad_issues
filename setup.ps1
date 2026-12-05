# Prepara el entorno del proyecto en Windows.
# Uso:  .\setup.ps1
# Deja listo .venv, comprueba el Gource parcheado y FFmpeg, y crea token.txt.

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

function Paso($n, $titulo) {
    Write-Host ""
    Write-Host "[$n/4] $titulo" -ForegroundColor Cyan
}

Paso 1 "Python y dependencias"
$python = Get-Command python -ErrorAction SilentlyContinue
if (-not $python) {
    $py = Get-Command py -ErrorAction SilentlyContinue
    if (-not $py) {
        throw "No se encontró Python. Instala Python 3.11+ y vuelve a ejecutar setup.ps1."
    }
    & py -3 -m venv .venv
} else {
    & python -m venv .venv
}
$venvPy = Join-Path $PSScriptRoot ".venv\Scripts\python.exe"
if (-not (Test-Path $venvPy)) {
    throw "No se pudo crear .venv. Comprueba la instalación de Python."
}
& $venvPy -m pip install --upgrade pip --quiet
& $venvPy -m pip install -r requirements.txt --quiet
Write-Host "  OK: .venv listo"

Paso 2 "Gource parcheado (leyenda, issues y formas)"
$release = Join-Path $PSScriptRoot "Gource\src\release"
$gource = Join-Path $release "gource.exe"
if (-not (Test-Path $gource)) {
    throw "Falta $gource. El repositorio debe incluir el Gource parcheado."
}
$dlls = @(Get-ChildItem $release -Filter *.dll)
if ($dlls.Count -eq 0) {
    throw "Faltan las DLLs en $release. Sin ellas el ejecutable no arranca (0xC0000135)."
}
$help = & $gource --help 2>&1 | Out-String
if ($help -notmatch "Gource v") {
    throw "El Gource parcheado no arranca. Revisa que las DLLs estén junto a gource.exe."
}
Write-Host "  OK: $gource ($($dlls.Count) DLLs)"

Paso 3 "FFmpeg"
& $venvPy -c "from render import ffmpeg_bin; print('  OK:', ffmpeg_bin())"

Paso 4 "Token de GitHub (solo para fetch)"
if (-not (Test-Path "token.txt")) {
    Set-Content -Path "token.txt" -Value "ghp_TuToken" -Encoding ascii
    Write-Host "  Creado token.txt: edítalo con tu token o define GITHUB_TOKEN."
} else {
    Write-Host "  token.txt ya existe"
}

Write-Host ""
Write-Host "Entorno listo. Siguiente paso:" -ForegroundColor Green
Write-Host "  .\.venv\Scripts\Activate.ps1"
Write-Host "  python run.py all jetuml --preview"
Write-Host ""
Write-Host "Para generar el MP4 completo (puede tardar mucho):" -ForegroundColor Green
Write-Host "  python run.py render jetuml --log paleta"
