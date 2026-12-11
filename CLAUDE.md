# EstacionCE — contexto del proyecto

Responde siempre en español. El usuario es Javier (agricultor en Almudévar, Huesca); no es programador profesional: explica claro y sin jerga.

## Qué es
App nativa Win32 en C (`app/estacion.c`, un solo fichero) que muestra a pantalla completa los datos de su estación meteorológica de Weather Underground **IALMUDVA4** (Almudévar) en la radio de su **Hyundai Tucson 2015**.

## La radio (confirmado con fotos)
- **Windows Embedded Compact 7**, logo de arranque "FSL Pre-release" → procesador **Freescale i.MX (ARM)**.
- Tiene escritorio, explorador de archivos y deja ejecutar .exe. La app se copia en `\SDMemory\APPS\ESTACION\`.
- Pantalla probablemente 800x480 (el dibujo escala a cualquier resolución).
- Ojo: un .exe de PC da el error "is not a valid Windows Embedded Compact application". Hay que usar el compilado ARM (`EstacionCE.exe`).
- Pendiente de comprobar: cómo tiene internet la radio (WiFi del móvil, 3G…) y si WinCE consigue conectar por HTTP / HTTPS.

## Datos
- `worker/worker.js` es el **Cloudflare Worker** `https://estacion.cocute.workers.dev` (el usuario lo despliega a mano en el panel de Cloudflare).
  - `/` → JSON de IALMUDVA4 (formato `observations` de api.weather.com v2/pws, unidades métricas)
  - `/?id=XXXX` → cualquier estación
  - `/` añade el bloque `resumen`: `maxHoy`, `minHoy` (de observations/all/1day), `lluviaMes`, `lluviaAno` (suma de history/daily: primero prueba `startDate/endDate`, si no día a día, máx. 20 consultas por petición; `calculando:1` mientras falta). Meses guardados en memoria y en KV `DATOS` si está enlazado.
  - `/cerca?lat=..&lon=..[&formato=texto]` → estaciones cercanas (v3/location/near, product=pws)
  - Clave de la API en la variable secreta `WU_KEY` (nunca en el código ni en la radio). Cache 90 s.
  - Límite de la API gratuita de dueños de PWS: 1500 consultas/día, 30/minuto.
  - IMPORTANTE: puede que el usuario aún tenga desplegado el worker antiguo (que ignora `?id=`). Pregúntale antes de dar por hecho que `/cerca` funciona.
- La app lee la URL de `estacion.txt` (primera línea) junto al .exe; por defecto prueba `http://` y luego `https://` (WinCE 7 tiene TLS antiguo).

## Código
- Cierzo = viento de 260–350° y bochorno = 95–175°, con al menos 5 km/h (`vientoLocal`). Valores del resumen que no llegan = `NADA` (-9999), y no se pintan.
- Capa de dibujo propia (`d_rect`, `d_rrect`, `d_ellipse`, `d_poly`, `d_line`, `d_ring`, `d_text`) con dos implementaciones:
  GDI (Windows/WinCE, solo primitivas que existen en CE: nada de Arc/Pie/GradientFill/MoveToEx) y cairo (`-DPREVIEW`, para generar capturas PNG en Linux con el mismo código).
- Iconos dibujados por código (sol, nubes, lluvia, luna, gota, termómetro con nivel, barómetro, paraguas, rosa de los vientos). Sin ficheros de imagen.
- Nada de `swprintf`/`%s` en formatos (wsprintf de CE es limitado): se usan `catInt`/`catDec1`/`wcscat`.
- Icono: `app/estacion.ico` (generado con `herramientas/icono.py`, Pillow; solo BMP 32/24 bits, nada de PNG dentro del .ico, por WinCE). Se enlaza con `windres app/estacion.rc`.
- Defines: `UNDER_CE` (radio), `PREVIEW` (capturas), ninguno = Windows de PC (ventana 800x480).

## Compilación
- **GitHub Actions** (`.github/workflows/compilar.yml`): compila cegcc (arm-mingw32ce, repo MaxKellermann/cegcc-build, commit fijado) la primera vez y lo guarda en cache; luego genera `EstacionCE.exe`, `EstacionPC.exe` y capturas. Todo se publica en la release **`ultima`** y como artefacto.
- Al compilar cegcc hay que desactivar gdb (`--disable-gdb --disable-gdbserver --disable-sim --without-python`), si no falla con Python moderno.
- Captura local: `gcc -DPREVIEW app/estacion.c -o preview $(pkg-config --cflags --libs cairo) -lm && ./preview 800 480 captura.png`

## Siguiente paso pedido por el usuario
1. Probar `EstacionCE.exe` en la radio (conexión a internet, que se vea bien).
2. Pantalla de **estaciones cercanas**: lista (desde `/cerca?...&formato=texto`, posición fija de Almudévar 42.0438, -0.5836 o GPS si se puede leer) → tocar una → pantalla de datos actual con `?id=`. Botón para volver a la lista y para volver a IALMUDVA4.
