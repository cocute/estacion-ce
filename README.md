# EstacionCE

Datos de la estación meteorológica **IALMUDVA4** (Almudévar) en la radio del coche con **Windows Embedded Compact 7** (ARM).

![Captura](herramientas/captura.png)

## Descargar
En **Releases → "Última versión"** (o en la pestaña **Actions**, último run, artefacto *EstacionCE*):

- `EstacionCE.exe` + `estacion.txt` → copiar a `\SDMemory\APPS\ESTACION\` en la radio y ejecutar.
- `EstacionPC.exe` → la misma app para probar en Windows 10/11.

La primera compilación tarda 1–2 horas (hay que compilar el compilador para Windows CE). Las siguientes, unos minutos.

## Qué muestra
- Temperatura actual, **máxima y mínima de hoy**, sensación y rocío.
- Viento con rosa de los vientos, racha y si es **cierzo** (del noroeste) o **bochorno** (del sureste).
- Humedad, presión, sol/UV y lluvia de hoy, del **mes** y del **año**.

## Uso
- Tocar la pantalla: actualizar. Botón **X**: salir. Se actualiza sola cada 60 s.
- La radio necesita internet. La dirección de los datos está en `estacion.txt`.

## Worker: lluvia del mes y del año
Para la lluvia del año el worker suma los totales de cada día. La primera vez tarda unos minutos
(la radio muestra "Año calculando...") y después solo pide el día nuevo.
Para que no lo tenga que recalcular cada vez que Cloudflare reinicia el worker, conviene darle un almacén **KV**:
1. Cloudflare → **Storage & Databases → KV → Create**, nombre `estacion-datos`.
2. Workers → tu worker → **Settings → Bindings → Add → KV namespace**: nombre de la variable `DATOS`, namespace `estacion-datos`.
Sin KV también funciona, pero recalcula más a menudo.

## Carpetas
- `app/` — código de la app (C, Win32) y su icono (`estacion.ico`, metido en el .exe con `estacion.rc`).
- `herramientas/icono.py` — dibuja el icono; si se cambia, ejecutar `python3 herramientas/icono.py` y subir el nuevo `app/estacion.ico`.
- `worker/` — Cloudflare Worker que sirve los datos (`estacion.cocute.workers.dev`). La clave de Weather Underground va en la variable secreta `WU_KEY`.
- `.github/workflows/` — compilación automática.
