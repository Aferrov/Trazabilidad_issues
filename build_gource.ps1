# Recompila el Gource parcheado (GourceTrace) con MSYS2 y lo deja en
# Gource/src/release/gource.exe.
#
# Requisitos (una sola vez, desde una terminal MSYS2):
#   pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-boost \
#     mingw-w64-x86_64-sdl2-compat mingw-w64-x86_64-sdl2-image \
#     mingw-w64-x86_64-pcre2 mingw-w64-x86_64-freetype mingw-w64-x86_64-glew \
#     mingw-w64-x86_64-glm mingw-w64-x86_64-libpng mingw-w64-x86_64-mesa \
#     autoconf automake libtool pkgconf make autoconf-archive
#
# Uso:  .\build_gource.ps1

$ErrorActionPreference = "Stop"
$root = (Resolve-Path $PSScriptRoot).Path
$bash = "C:\msys64\usr\bin\bash.exe"

if (-not (Test-Path $bash)) {
    throw "No se encontró MSYS2 en C:\msys64. Instálalo para recompilar Gource."
}

$winRoot = $root -replace '\\', '/'
$msysRoot = (& $bash -lc "cygpath -u '$winRoot'").Trim()
if (-not $msysRoot) {
    throw "No se pudo convertir la ruta del proyecto a formato MSYS2."
}

$script = @"
export PATH=/usr/bin:/bin:/mingw64/bin
export PKG_CONFIG_PATH=/mingw64/lib/pkgconfig:/mingw64/share/pkgconfig
command -v g++ >/dev/null || { echo 'Falta el toolchain mingw-w64. Revisa los paquetes del encabezado.'; exit 1; }
cd '$msysRoot/Gource'
if [ ! -f configure ]; then
    autoreconf -f -i
fi
if [ ! -f Makefile ]; then
    ./configure --with-boost=/mingw64
fi
make -j4
strip gource.exe
"@

& $bash -lc $script
if ($LASTEXITCODE -ne 0) {
    throw "La compilación falló."
}

Copy-Item (Join-Path $root "Gource\gource.exe") `
          (Join-Path $root "Gource\src\release\gource.exe") -Force
Write-Host ""
Write-Host "OK: Gource parcheado actualizado en Gource\src\release\gource.exe" -ForegroundColor Green
