# GTA SA DS para Wii U — instalación

Necesitas una Wii U con **Aroma**, una tarjeta SD y **tu propia copia de
GTA San Andreas para PC**. El repositorio no contiene archivos del juego.

## 1. El programa (WUHB)

1. Abre https://github.com/DJCHAMBA/gtasanwiiu/actions y entra en la
   ejecución **Wii U** más reciente con la palomita verde.
2. En **Artifacts**, descarga `gtasads_wiiu` y descomprímelo.
3. Copia `gtasads_wiiu.wuhb` a `sd:/wiiu/apps/`.

## 2. Los archivos del juego en formato Wii U

El juego lee sus datos de `sd:/wiiu/apps/gtasads/`. Tienen que estar en el
formato de Wii U (la consola usa el orden de bytes contrario al de la DS);
si no lo están, el programa lo dice en pantalla y no arranca el juego.

### Opción más fácil: convertir en la propia Wii U

Si en `sd:/wiiu/apps/gtasads/` ya tienes los archivos de la versión de
Nintendo DS (carpetas `models/`, `data/`, `audio/`, `text/`…), abre el juego:
mostrará «Assets en formato DS». Pulsa **A** y la consola los convierte
(tarda unos minutos; se ve el porcentaje). Al terminar arranca el juego.
Si pulsas HOME a la mitad, la próxima vez continúa donde se quedó.

### En el PC

Necesitas [Node.js 22](https://nodejs.org) en el PC y este repositorio
(rama `wiiu-port`).

### Opción A: ya tienes los archivos de la versión DS

Si ya convertiste el juego para la versión de Nintendo DS (la carpeta
`gtasads` con `models/`, `data/`, `audio/`, `text/`…), solo hay que pasarla
al formato Wii U:

```
node tools/wiiu/wiiu_assets.mjs RUTA/gtasads_DS RUTA/gtasads_wiiu
```

### Opción B: desde la instalación de GTA San Andreas para PC

```
node tools/assets.mjs build --target wiiu --source "C:/Juegos/GTA San Andreas"
```

El resultado queda en `build/wiiu/gtasads` (o en la carpeta que indiques
con `--output`). Esta opción necesita además lo mismo que la versión DS
para convertir (el módulo WebAssembly `web/assets.mjs`; ver `AGENTS.md`).

### Copiar a la SD

Copia **el contenido** de la carpeta convertida a `sd:/wiiu/apps/gtasads/`
(debe quedar `sd:/wiiu/apps/gtasads/models/gta3.dspk` y
`sd:/wiiu/apps/gtasads/wiiu_assets.txt`).

El conversor comprueba cada archivo byte a byte; si algo no cuadra se
detiene con un error y no escribe archivos a medias.

## 3. Jugar

Abre **GTA SA DS (Wii U)** desde el menú de Wii U.

| Mando | Acción |
|---|---|
| Stick izquierdo | caminar / correr |
| Stick derecho | cámara |
| A | saltar |
| B | golpear / acción |
| X | entrar / salir del vehículo |
| Y | correr |
| L / ZL | apuntar (fijar objetivo) |
| R / ZR | disparar |
| Cruceta derecha | siguiente arma |
| Clic del stick izquierdo | claxon (en vehículo) |
| En vehículo: ZR / A, ZL / B, R | acelerar, frenar / reversa, freno de mano |
| + | pausa |
| − | GamePad: HUD ↔ pantalla de depuración |

El GamePad y el Pro Controller usan el mismo esquema.

## 4. Si algo falla

El programa escribe `sd:/wiiu/apps/gtasads/gtasads_wiiu.log`: cada paso del
arranque, la memoria, los archivos que abre y, si se queda parado más de 5
segundos, una línea `BLOQUEO` con el paso en el que se detuvo. Envía ese
archivo junto con una foto de la pantalla.
