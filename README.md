# Gource-Trace — trazabilidad issue–commit visualizada con Gource

Pipeline que descarga issues y commits de un repositorio de GitHub, propone
enlaces issue–commit (explícitos, por Pull Request y heurísticos con TF-IDF/LSA)
y genera una visualización animada con Gource.

## Requisitos

- Python >= 3.11 y Git.
- Para generar vídeo: [Gource](https://gource.io/) y FFmpeg.
- Token de GitHub (solo para `fetch`). Se lee de `token.txt` o de la variable
  `GITHUB_TOKEN`.

```bash
pip install -r requirements.txt
```

## Inicio rápido

```bash
# 1) Añade un bloque [repos.<clave>] en repos.toml
# 2) Ejecuta todo el pipeline
python run.py all flask
```

También puedes ejecutar cada etapa por separado:

```bash
python run.py fetch flask        # issues y eventos  -> data/flask/issues.json
python run.py gitlog flask       # commits           -> data/flask/commits.json
python run.py link flask         # enlaces           -> out/flask/links.csv
python run.py transform flask    # logs de Gource    -> out/flask/*.log
python run.py eval flask         # métricas          -> out/flask/eval.json
python run.py render flask --preview
```

`transform` genera además `combined_metodos.log` (colores por método para Gource
estándar) y `combined_metodos_paleta.log` (paleta del Gource modificado).

`--log` acepta `combined` (por defecto), `metodos` o `paleta`.

`--refresh` ignora la caché y vuelve a descargar. `--preview` abre Gource en una
ventana; sin `--preview` se genera `out/<repo>/video.mp4`.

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
├── repos.toml          # configuración por repositorio
├── data/               # instantáneas descargadas (ignoradas por git)
└── out/                # logs, CSV y vídeo (ignorados por git)
```

`data/` y `out/` son regenerables: se pueden borrar en cualquier momento y
volver a crear ejecutando el pipeline.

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

`python run.py eval flask` produce `out/flask/eval.json` con
`comparison.tfidf`, `comparison.lsa` y `comparison.hybrid`. La comparación usa
los enlaces explícitos fuertes como referencia, incluso si `links.csv` se generó
con otro método. `TRR` sí se calcula sobre el `links.csv` del método ejecutado:
para comparar cobertura, ejecuta `link` + `eval` por cada método y guarda los
resultados antes de sobrescribirlos.

Además se genera `out/flask/explicit_links.csv` con una fila por par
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
- El holdout solo cubre issues con enlaces explícitos fuertes y no es una verdad
  exhaustiva; un enlace no etiquetado puede ser correcto.
- La SVD se ajusta a los commits del corpus completo. Para predicción histórica
  estricta, ajusta el modelo solo con datos disponibles hasta el instante
  evaluado.
- La métrica `precision` del holdout se promedia sobre issues con propuesta,
  mientras que `recall` se promedia sobre todos los issues evaluables.
- En `repos.toml`, `since` para issues limita por fecha de creación y Git usa
  fecha de commit. No son necesariamente la misma ventana de eventos.
