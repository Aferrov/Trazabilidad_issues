# Gource-Trace — trazabilidad issue–commit visualizada con Gource

Pipeline que descarga issues y commits de un repositorio de GitHub, propone
enlaces issue–commit (explícitos, por Pull Request y heurísticos con TF-IDF/LSA)
y genera una visualización animada con Gource.

## Requisitos

- Python >= 3.11 y Git.
- **Windows:** el repositorio ya incluye el Gource parcheado y sus DLLs en
  `Gource/src/release/`. No hace falta instalar Gource ni MSYS2.
- **FFmpeg:** `requirements.txt` incluye `imageio-ffmpeg`, que trae un FFmpeg
  portátil. Si ya tienes FFmpeg en el `PATH`, se usa ese.
- Token de GitHub (solo para `fetch`). Se lee de `token.txt` o de la variable
  `GITHUB_TOKEN`.
- En Linux/macOS el `gource.exe` no sirve: compila el Gource parcheado desde
  `Gource/` o define `GOURCE_BIN` con tu build. El Gource estándar solo sirve
  para `--log combined` y `--log metodos`.

## Instalación desde cero (Windows)

```powershell
git clone <url-del-repositorio>
cd Trazabilidad_issues

# Crea .venv, instala dependencias y comprueba Gource/FFmpeg/token
.\setup.ps1

.\.venv\Scripts\Activate.ps1
```

Si prefieres hacerlo a mano:

```powershell
python -m venv .venv
.\.venv\Scripts\Activate.ps1
python -m pip install --upgrade pip
pip install -r requirements.txt
```

Después edita `token.txt` (o define `GITHUB_TOKEN`) y ejecuta el pipeline.

## Inicio rápido

```powershell
# 1) Añade un bloque [repos.<clave>] en repos.toml
# 2) Ejecuta todo el pipeline y abre la vista previa
python run.py all jetuml --preview
```

También puedes ejecutar cada etapa por separado:

```powershell
python run.py fetch jetuml        # issues y eventos  -> data/jetuml/issues.json
python run.py gitlog jetuml       # commits           -> data/jetuml/commits.json
python run.py link jetuml         # enlaces           -> out/jetuml/links.csv
python run.py transform jetuml    # logs y CSV        -> out/jetuml/
python run.py eval jetuml         # métricas          -> out/jetuml/eval.json
python run.py render jetuml --log paleta --preview
```

`transform` genera, además de los logs, los CSV que lee el Gource parcheado:
`issue_lifecycle.csv`, `trace_metadata.csv`, `issue_titles.csv` e
`issue_files.csv`. Por eso **hay que ejecutar `transform` antes de `render`**.

`--log` acepta `combined` (por defecto), `metodos` o `paleta`. Solo `paleta`
necesita el Gource parcheado (leyenda de colores con muestras rectangulares,
panel de issues y formas BUG/FEATURE/ISSUE). `render` detecta automáticamente el
ejecutable del repositorio.

`--refresh` ignora la caché y vuelve a descargar. `--preview` abre Gource en una
ventana; sin `--preview` se genera `out/<repo>/video.mp4`.

`seconds_per_day` controla la duración. Para JetUML está en `2`, así que el MP4
completo dura horas; usa `--preview` para explorar o baja el valor:

```powershell
python run.py render jetuml --log paleta --preview --set seconds_per_day=0.5
```

## Añadir un repositorio nuevo

Copia la plantilla del final de `repos.toml`, cambia la clave y el `full_name`:

```toml
[repos.mi_repo]
full_name = "owner/repo"
since     = "2020-01-01"   # opcional
```

Después ejecuta:

```bash
python run.py all mi_repo
```

Si el repositorio es muy grande, limita la ventana con `since`/`until` y
`max_issues`. Los datos y resultados de cada repositorio se guardan en
`data/<clave>/` y `out/<clave>/`, por lo que varios repositorios pueden convivir
sin mezclarse.

## Configuración

En `repos.toml`, sección `[defaults]`:

```toml
method = "lsa"          # tfidf | lsa | hybrid
alpha = 0.50            # peso de TF-IDF; peso LSA = 1 - alpha
lsa_components = 100    # k de SVD truncada
tau = 0.20              # umbral; requiere calibración por método
top_k = 3
grace_days = 3
holdout_reference = "auto"   # fuerte | explicito | referencias | pr | explicito+pr
min_holdout_issues = 30      # en auto: mínimo para preferir fuerte o explicito
```

Cualquier valor se puede sobrescribir en la línea de comandos:

```bash
python run.py link flask --set method='"hybrid"' --set alpha=0.5 --set tau=0.2
```

## Estructura

```
.
├── run.py              # orquestador de etapas
├── common.py           # configuración y utilidades compartidas
├── fetch_issues.py     # paso 1: API de GitHub
├── git_log.py          # paso 2: historial Git
├── link.py             # paso 3: enlaces explícitos, PR y heurísticos
├── transformer.py      # paso 4: eventos virtuales para Gource
├── evaluate.py         # paso 5: TRR y holdout
├── render.py           # paso 6: Gource / vídeo
├── setup.ps1           # prepara .venv y comprueba Gource/FFmpeg (Windows)
├── Gource/src/release/ # Gource parcheado + DLLs necesarias (Windows)
├── repos.toml          # configuración por repositorio
├── data/               # instantáneas descargadas (ignoradas por git)
└── out/                # logs, CSV y vídeo (ignorados por git)
```

`data/` y `out/` son regenerables: se pueden borrar en cualquier momento y
volver a crear ejecutando el pipeline.

## Solución de problemas

- **Solo aparece la línea de tiempo (Gource normal).** `render` debe usar
  `Gource/src/release/gource.exe`. Al empezar imprime
  `[render] Gource: ...`; si apunta a otro binario, revisa `GOURCE_BIN`.
- **`0xC0000135` al abrir Gource.** Faltan DLLs junto a `gource.exe`. Deben estar
  las DLLs de `Gource/src/release/` (se versionan en el repositorio).
- **`0xC0000139`.** Mezcla de DLLs de versiones distintas (típico Boost). Usa las
  DLLs incluidas en el repositorio, no las de otra instalación.
- **`No se pudo abrir: trace_metadata.csv`.** Falta ejecutar `transform` o Gource
  se lanzó desde otro directorio. `render.py` ya lo ejecuta con
  `cwd=out/<repo>`.
- **`No se encontró ffmpeg`.** Ejecuta `pip install -r requirements.txt` o
  instala FFmpeg y define `FFMPEG_BIN`.
- **`No se encontró Gource`.** Comprueba que existe
  `Gource/src/release/gource.exe` o define `GOURCE_BIN`.
- **PowerShell interpreta texto como comando (`Set-Item ... 'del'`).** Es porque
  se pegó texto explicativo en la consola; ejecuta solo las líneas de comando.

## Recompilar el Gource parcheado

El ejecutable de `Gource/src/release/` ya está compilado. Solo hay que
recompilarlo si se modifica el código C++ (por ejemplo, la leyenda o los
paneles). En Windows, con MSYS2 instalado en `C:\msys64`:

```powershell
.\build_gource.ps1
```

El script ejecuta `configure`/`make`, aplica `strip` y copia el nuevo
`gource.exe` a `Gource/src/release/`. En Linux/macOS se puede compilar desde
`Gource/` con `autogen.sh`, `./configure` y `make`.

## Cómo funciona

1. `fetch_issues.py`: obtiene issues y eventos desde la API de GitHub.
2. `git_log.py`: extrae commits y archivos modificados con un clon bare parcial.
3. `link.py`: obtiene enlaces explícitos y por PR; para los issues restantes
   calcula TF-IDF, opcionalmente aplica SVD truncada y combina cosenos según
   `alpha`. Conserva la ventana temporal, el umbral y el top-k.
4. `transformer.py`: genera eventos virtuales de issues en el formato de Gource,
   incluidos los logs combinados con color por método (`combined_metodos.log` y
   `combined_metodos_paleta.log`).
5. `evaluate.py`: calcula TRR, ranking de recuperación y comparación de métodos.
6. `render.py`: fusiona los logs y genera la visualización.

## Evaluación

`python run.py eval <repo>` produce `out/<repo>/eval.json` con:

- `TRR`: cobertura por nivel acumulado (`explicit`, `explicit+pr`, `explicit+pr+heuristic`).
- `holdout_reference`: conjunto de referencia elegido.
- `holdout_sets`: resultados de los tres métodos para **cada** conjunto de referencia:
  - `fuerte`: `event:closed` + `msg:closing` (máxima confianza).
  - `explicito`: todos los enlaces explícitos, incluidos `event:referenced` y `msg:mention`.
  - `referencias`: solo las referencias explícitas débiles.
  - `pr`: enlaces derivados de Pull Requests.
  - `explicito+pr`: unión de explícitos y PR (estándar "plateado" para repos grandes).
- `comparison`: comparación `tfidf` / `lsa` / `hybrid` sobre el conjunto principal.
- `holdout`: resultado del método configurado sobre el conjunto principal.

El conjunto principal se elige con `holdout_reference`:

```toml
holdout_reference = "auto"   # auto | fuerte | explicito | referencias | pr | explicito+pr
min_holdout_issues = 30      # en auto: mínimo para preferir fuerte o explicito
```

Con `auto` se usa el conjunto más limpio que tenga al menos `min_holdout_issues`
issues; si ninguno llega, se usa `explicito+pr`. Esto evita que el holdout quede
vacío en repos donde GitHub ya no rellena `event:closed` con `commit_id`.

Para forzar el estándar estricto en una ejecución concreta:

```bash
python run.py eval flask --set holdout_reference='"fuerte"'
```

Además de Hit@K, MRR y Recall@K, se reportan MAP, nDCG@K y la cobertura del
holdout (`n_issues`, `n_truth_links`). Cada conjunto se evalúa con la misma
ventana temporal y el mismo corpus, por lo que las diferencias son comparables.

Para resumir todos los repositorios:

```bash
python tools/eval_summary.py
```

Genera `out/eval_summary.json`, `out/eval_summary.csv` y `out/eval_summary.md`.

`TRR` se calcula sobre el `links.csv` del método ejecutado: para comparar
cobertura, ejecuta `link` + `eval` por cada método y guarda los resultados antes
de sobrescribirlos.

Además se genera `out/<repo>/explicit_links.csv` con una fila por par
issue–commit explícito. Incluye título, estado, fechas, SHA, asunto del commit,
motivo y un indicador `strong_reference` que distingue `event:closed` y
`msg:closing` de simples menciones. La sección `explicit_details` de `eval.json`
contiene los conteos y el inventario agrupado por issue. Este reporte se calcula
desde `issues.json` y `commits.json` y no depende de los niveles seleccionados
para `links.csv`.

## Advertencias metodológicas

- LSA no garantiza mejoras: contrasta Hit@K, MRR, Recall@K y coste frente a
  TF-IDF.
- El `tau` de TF-IDF no es transferible automáticamente a LSA o al híbrido.
  Calibra `alpha`, `k` y `tau` en repositorios o periodos separados de la prueba
  final.
- `tokens()` elimina referencias `#123` y palabras de cierre comunes, pero puede
  quedar otra información identificativa en mensajes y rutas. Revisa posible
  fuga de etiquetas.
- El holdout solo cubre issues con algún enlace de referencia; no es una verdad
  exhaustiva y un enlace no etiquetado puede ser correcto. Los conjuntos
  `explicito`, `referencias` y `pr` son estándares "plateados": amplían la
  cobertura, pero incluyen referencias que no necesariamente cierran el issue.
  Reporta siempre el conjunto usado (`holdout_reference`).
- La SVD se ajusta a los commits del corpus completo. Para predicción histórica
  estricta, ajusta el modelo solo con datos disponibles hasta el instante
  evaluado.
- La métrica `precision` del holdout se promedia sobre issues con propuesta,
  mientras que `recall` se promedia sobre todos los issues evaluables.
- En `repos.toml`, `since` para issues limita por fecha de creación y Git usa
  fecha de commit. No son necesariamente la misma ventana de eventos.
