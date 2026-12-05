# Port de gtasads (GTA San Andreas DS) a Nintendo Wii U — Plan técnico

Rama: `wiiu-port`. Documento de la **Fase 1** (análisis). Se actualiza al terminar cada fase.

> Regla del proyecto: nada se declara «funciona» hasta compilarlo y verlo funcionar
> (PC, emulador o consola, y se dice cuál). Ningún asset comercial de GTA San Andreas
> entra en el repositorio ni en la distribución: los convierte cada usuario desde su
> propia copia del juego con la herramienta de assets que ya trae el proyecto.

## 1. Qué es el proyecto original

- C++17 para el ARM9 de Nintendo DS/DSi con BlocksDS (libnds + picolibc), ~30 000 líneas
  en `src/` (más el pipeline de assets en `tools/`).
- Es un port de **gta-reversed** (la decompilación de GTA SA): mismas clases y funciones
  (`CTimeCycle`, `CWeather`, `CPad`, `CPopulation`, `CMenuManager`, `CHud`, `CRadar`…)
  con RenderWare sustituido por la GPU de DS y formatos propios.
- Los assets se generan **desde la instalación de PC del usuario** (`tools/assets.mjs`,
  núcleo en C portable `tools/portable/`, también en versión navegador `web/`) hacia
  formatos DS: DSPK (paquetes), DTEX/DTXD (texturas), DMDL (modelos), DANM (animaciones),
  DWLD (mundo por sectores + colisión), DSND/ADPCM (audio), DVID (vídeo).

## 2. Arquitectura (resumen del análisis)

### 2.1 Bucle principal (`src/main.cpp`)

```
boot: mem::init → video::init → hud::init → timing::init → renderer::init → fs::init
      → intro (DVID) → GXT → sfx → título
cada fotograma:
  timing::frameStart; input::poll
  máquina de estados TITLE → MENU → LOADING → INGAME (START pausa, SELECT pantalla inferior)
  video::beginFrame
  menú | pantalla de carga | renderer::draw (+cinemática)           (SEC_3D)
  INGAME: cutscene, colisión, player (pasos fijos de 60 Hz), weather,
          timecycle, world, vehículos, peatones                       (SEC_SIM)
  hud::draw (framebuffer de CPU de la pantalla inferior)              (SEC_HUD)
  video::endFrame (flush + vblank) ; subidas de texturas en vblank ; hud::present
```

La simulación es de paso fijo a 60 Hz (hasta 4 pasos por fotograma): **no depende de la
GPU** y se conserva tal cual.

### 2.2 Dependencias de Nintendo DS (medido en el código)

| Módulo | Líneas | Uso de hardware DS | Decisión |
|---|---|---|---|
| `platform/` (video, input, fs, timing) | 543 | total (libnds) | **Reescribir** → `platform/wiiu/` |
| `render/` (renderer, sky, gxlist, sprite2d, overlay) | 1 123 | GX de DS (inmediato + listas) | **Adaptar** sobre el backend GX2 |
| `game/world.cpp` | 1 518 | listas GX, VRAM, subidas en vblank | Lógica de streaming se conserva; compilación de listas → buffers GX2 |
| `game/cj.cpp`, `pedmodel`, `vehiclemodel` | 2 100 | listas GX con matrices por hueso (slots de la pila) | Skinning → paleta de matrices en shader |
| `assets/texture.cpp` | 102 | VRAM y paletas DS | **Reescribir**: decodificar formatos DS → texturas GX2 |
| `audio/aehardware.cpp` (+4) | 184 | canales de sonido libnds | **Reescribir** → mezclador sobre AX (`sndcore2`) |
| `game/hud/subfb.cpp`, `hud/` | ~2 000 | BG del motor 2D inferior | Se conserva el dibujo por CPU; se presenta en el GamePad |
| `mem/` | 761 | solo el reparto de RAM | Se conserva (TLSF portable); nuevos presupuestos |
| Resto de `game/` (física, IA, misiones, timecycle, weather, menú, texto, colisión) | ~15 000 | ninguno o casi | **Se conserva** |

API de DS usada (≈60 identificadores, medido): `glBegin/glEnd`, `glVertex3v16` (45 usos),
`glTexCoord2t16`, `glColor`, `glPolyFmt` + `POLY_*`, `glBindTexture/glTexImage2D/glColorTableEXT`,
pila de matrices (`glMatrixMode`, `glPush/PopMatrix`, `glStoreMatrix/glRestoreMatrix`,
`glMultMatrix4x3`, `glLoadMatrix4x4`, `glRotatef/glTranslatef/glScalef`), `glLight`,
niebla (`glFogShift/Offset`, `GFX_FOG_TABLE/COLOR`), listas empaquetadas (`gx::ListBuilder`,
`glCallList`), VRAM (`vramSetBank*`), sonido (`soundPlaySample*`), teclas/táctil
(`keysHeld/Down/Up`, `touchRead`), temporizadores/IRQ y el BG de la pantalla inferior.

### 2.3 Renderizador 3D

- Todo se dibuja en **espacio local del jugador** con matrices s20.12 y vértices 4.12
  (`v16`, ±8 m): límite de precisión de DS que en Wii U deja de existir.
- Presupuesto DS: 2048 polígonos / 6144 vértices por fotograma; el mundo usa ~1800.
- Translucidez con reglas de hardware DS (alpha 1..30, IDs de polígono, orden manual),
  niebla por tabla de profundidad de 15 bits, sin blending aditivo (convertido en el pipeline).
- Display lists GX precompiladas por modelo (CJ, mapa, vehículos, peatones): en cada
  vértice se cambia la matriz (`MTX_RESTORE` → hueso).

### 2.4 Controles y cámara

- `game/pad.*` (CPad-lite): cruceta → `dx/dy`, A golpe, B sprint, X salto, Y entrar/salir,
  L/R apuntar/objetivo, START pausa, SELECT pantalla inferior.
- La locomoción ya trabaja con magnitud analógica (`blend = |stick|/60`).
- Cámara de persecución: en DS se orbita arrastrando en la pantalla táctil; `followCam`
  la coloca detrás de CJ; colisión de cámara con el mapa ya implementada (`col::`).

### 2.5 Audio

CAudioEngine portado (`audio/`): gestor de sonidos virtuales (32), caché de bancos, canales
de hardware de DS, ambiente, radio por SD, entidades de peatón/arma/clima/vehículo.
Solo `aehardware.cpp` toca el hardware.

### 2.6 Memoria

Regiones fijas (`mem/budget.h`): SYS, SCRATCH (pila), PERM (bump), STREAM (TLSF), con
etiquetas por categoría y `Pool<T>`; cachés LRU de modelos, texturas, animaciones,
colisión y audio con presupuestos en bytes. Todo se conserva; en Wii U solo cambian los
números (ver §4.6).

### 2.7 Sistema de archivos

Dispositivo `game:` (NitroFS / SD / DLDI) con lectura por rangos: los paquetes nunca se
leen enteros. En Wii U: `fs:/vol/external01/wiiu/apps/gtasads/` (devoptab de WUT).

## 3. Problemas de fondo detectados

1. **Endianness.** DS es little-endian y la CPU Espresso big-endian. Los formatos DS se
   leen copiando estructuras del archivo a memoria (14 `static_assert` de tamaño en
   `ds_formats.h`). Sin tratarlo, cada número leído sería incorrecto.
   **Decisión:** el pipeline de assets (C portable) gana una opción `--target wiiu` que
   escribe los mismos formatos en big-endian (y los datos de GPU en formato GX2). El código
   del juego no cambia sus lecturas; una cabecera `ds_formats.h` con `version`/marca de
   plataforma rechaza assets de la plataforma equivocada con un mensaje claro.
2. **Formatos de textura DS** (paleta 4/16/256, 4x4 comprimido, A3I5/A5I3, RGB15): GX2 no
   los entiende. Se convierten a RGBA8/RGB5A1 de GX2 en el pipeline (preferido) o al cargar.
3. **Display lists de DS**: son comandos del motor geométrico de DS, no geometría. Se
   sustituyen por buffers de vértices de GX2 construidos al cargar cada modelo.
4. **Dos pantallas → TV + GamePad**: la inferior (HUD, radar, menús táctiles) pasa al
   GamePad; la superior (3D) a la TV en 16:9 sin deformar (se amplía el FOV horizontal).
5. **Entorno de compilación**: esta sesión no tiene devkitPro (el servidor de paquetes de
   devkitPro y Docker Hub están bloqueados aquí). Ver §6.

## 4. Diseño del port

### 4.1 Estructura

```
src/platform/wiiu/   init de ProcUI/OS, temporizadores, registro (log a SD), HOME
src/render/gx2/      contexto GX2, framebuffers TV/DRC, shaders, buffers, texturas
src/input/wiiu/      VPAD (GamePad) + KPAD (Pro Controller / Wii Remote), estados
src/audio/wiiu/      voces AX + mezclador para el gestor de sonido original
src/filesystem/wiiu/ dispositivo game: sobre la SD
```

Selección por `#if defined(__WIIU__)`; el código de DS sigue compilando con BlocksDS.

### 4.2 Gráficos GX2 (concepto adaptado, no traducción de registros)

- **Backend `gfx::`** con la misma semántica que usa el motor (pila de matrices, material,
  textura, niebla, translucidez), implementado de verdad en GX2:
  - Inmediato (`glBegin/glVertex…`, usado por cielo, sprites, overlays): lotes en un buffer
    de vértices dinámico por fotograma, flotantes, un draw por cambio de estado.
  - Modelos (mapa, CJ, peatones, vehículos): al cargar, la lista GX se recorre **una vez** y
    se convierte en buffer de vértices + índices GX2; cada vértice guarda su índice de hueso
    y el shader aplica la paleta de matrices (skinning en GPU).
  - Shaders GX2 (vertex + pixel) compilados como `.gsh`: transformación, luz direccional +
    ambiente como en DS, niebla por distancia equivalente a la tabla de DS, alpha test,
    blending normal y aditivo real.
  - Z-buffer de 24 bits, sin límite de 2048 polígonos: el presupuesto pasa a ser de tiempo
    de GPU, medido; el radio de dibujado y el LOD del mundo se amplían con presupuesto.
  - Precisión: matrices en `float`; se mantiene el espacio local del jugador (también
    ayuda a la precisión en GX2).
- **TV**: 1280x720 (16:9). **GamePad**: 854x480.

### 4.3 Controles (GamePad y Pro Controller con el mismo esquema)

| Entrada | Acción del motor |
|---|---|
| Stick izquierdo | `dx/dy` analógicos → caminar/correr (magnitud real) |
| Stick derecho | yaw/pitch de la cámara (sensibilidad configurable, inversión opcional) |
| A | saltar | 
| B | golpear / acción contextual |
| X | entrar/salir del vehículo |
| Y | correr (sprint) |
| L | apuntar | 
| R / ZR | disparar |
| ZL | cambiar objetivo |
| + (START) | pausa |
| − (SELECT) | mapa / menú (pantalla del GamePad) |
| Cruceta | menús; en juego, lo que hace en DS |

Estados por fotograma: mantenido, pulsado (flanco), soltado; un único muestreo por
fotograma y `consumeEdges` en los pasos fijos (como en el original) para que una pulsación
no se ejecute varias veces. Táctil del GamePad: el de la pantalla inferior de DS (radar,
menús) escalado de 854x480 a 256x192.

### 4.4 Presentación dual

- TV: juego 3D a pantalla completa + HUD principal.
- GamePad: el framebuffer de la pantalla inferior (HUD/radar/menús/depuración) escalado
  con proporción conservada (bandas laterales), o vista alternativa del juego.

### 4.5 Audio

`aehardware` reimplementado sobre AX: N voces (≥ 32, las del gestor original), PCM16 y
IMA-ADPCM decodificado, volumen/panorama por voz, streaming de ambiente y radio en búferes
dobles desde la SD; volumen general en ajustes. Sin bloqueos: los callbacks de AX solo
copian de anillos ya preparados.

### 4.6 Memoria (presupuestos medibles)

| Región | DS | DSi | Wii U (propuesta inicial) |
|---|---|---|---|
| STREAM (TLSF) | ~2,6 MB | ~14 MB | 192 MB |
| Listas/buffers del mundo | 720 KB | 2 MB | 64 MB (memoria de GPU) |
| Texturas del mundo | 280 KB VRAM | 280 KB | 128 MB |
| Caché de animaciones | 256 KB | 256 KB | 8 MB |
| Caché de audio | 256 KB | 256 KB | 16 MB |
| Modelos de mapa residentes | 192 | 320 | 2 048 |

Mismo LRU y mismas etiquetas: solo cambian las cifras, que se medirán y ajustarán.

### 4.7 Compilación

- `Makefile.wiiu` con las reglas de WUT (`wut_rules`), salida `.elf` → `.rpx` → `.wuhb`
  (Aroma), `-Wall -Wextra` sin advertencias.
- Assets: `node tools/assets.mjs build --target wiiu SOURCE=<tu GTA SA>` (o la web);
  se copian a `sd:/wiiu/apps/gtasads/`.

## 5. Fases y criterio de «hecho»

| Fase | Contenido | Hecho cuando… |
|---|---|---|
| 1 | Análisis + este plan | documento revisado (**este**) |
| 2 | Capa `platform/wiiu`, `Makefile.wiiu`, toolchain | el `.rpx` compila y arranca: log a SD, entrada y bucle a 60 Hz — **ARRANQUE CONFIRMADO EN HARDWARE REAL** (ver §8) |
| 3 | Memoria, `game:` en SD, endianness en el pipeline | los assets `--target wiiu` se abren y validan (cabeceras, TOC) — memoria **hecha** (arena MEM2 96 MB + mutex); conversor de endianness **pendiente** (ver §9) |
| 4 | Entrada y cámara | registro de estados de botones/sticks correcto; cámara con stick |
| 5 | Backend GX2 (inmediato + texturas + niebla) | cielo, menú y pantalla de carga visibles — **compila y enlaza** (CI 47482440674); pendiente de prueba en consola |
| 6 | Modelos, skinning, animaciones | CJ animado en pantalla |
| 7 | Mundo, colisión, vehículos, peatones | caminar por Grove Street, conducir |
| 8 | Audio AX | efectos, ambiente, radio |
| 9 | GamePad: HUD, radar, menús táctiles | HUD y pausa en el GamePad |
| 10 | Pruebas en consola/emulador, rendimiento | fotogramas estables medidos |

Cada fase deja el proyecto compilable. Lo que no se pueda terminar se documenta aquí como
bloqueo, sin implementaciones vacías presentadas como hechas.

## 6. Bloqueos y riesgos conocidos

- **Toolchain:** resuelto. Cada push a `wiiu-port` compila en GitHub Actions con la imagen
  oficial `devkitpro/devkitppc` (`.github/workflows/wiiu.yml`); el `.wuhb` queda como
  artefacto de la ejecución.
- **Pruebas:** necesitan los assets convertidos de la copia del usuario (no se pueden
  obtener aquí) y la consola o un emulador (Cemu).
- **Volumen de trabajo:** el renderizador GX2, el skinning, el audio AX y el endianness
  del pipeline son, cada uno, semanas de trabajo en un proyecto normal. El plan está
  pensado para avanzar por fases verificables a lo largo de varias sesiones.
- **Licencia:** el repositorio no incluye licencia. Para uso personal no hay problema;
  para distribuir el port hay que pedir permiso al autor.

## 8. Pruebas en hardware real

| Fecha | Compilación | Resultado (informado por el usuario en su Wii U con Aroma) |
|---|---|---|
| 2026-12-04 | Fase 2, CI run 47442538403 (`gtasads_wiiu.wuhb` sha256 `90a236d3…2605`) | **ARRANQUE CONFIRMADO EN HARDWARE REAL.** Pantalla: 31 fps, «CPU del fotograma» 32 806 µs, fotograma 1492, ZL detectado (8 pulsaciones). |

### Análisis de los 31 fps (fase 2)

- 32 806 µs ≈ dos periodos de 60 Hz (2 × 16 667 = 33 333 µs). La etiqueta «CPU» era
  incorrecta: medía todo el fotograma, incluidas las llamadas que pueden esperar a la
  pantalla. Hipótesis principal: `OSScreenFlipBuffersEx` espera la sincronización
  vertical de cada pantalla y se llamaba dos veces (TV y GamePad) → dos esperas por
  fotograma. Otras candidatas: borrar ~5,6 MB de búfer con la CPU y vaciar la caché.
- La compilación siguiente mide cada paso por separado (media y máximo en 1 s) y
  permite cambiar de modo con R3 para comparar en la consola: sin pausa, pantallas
  alternas, solo cuando cambia el texto. No se oculta nada: «bucle/s» y las veces que
  se actualiza cada pantalla se muestran por separado.
- La solución definitiva es la del juego: GX2 presenta TV y GamePad en un solo
  `GX2SwapScanBuffers` con una espera de vsync por fotograma (fase 6).

## 9. Estado del motor completo en Wii U (2026-12-05)

**Todo el motor de gtasads compila y enlaza para Wii U** con `-Wall -Wextra -Werror`
(GitHub Actions, run 47482440674, devkitPPC + WUT; `gtasads_wiiu.rpx`
sha256 `3768ec06…67df`). Ningún archivo de `game/`, `audio/`, `hud/`, `render/`
ni `assets/` se reescribió: las diferencias con la versión DS son 5 bloques
`#ifdef __WIIU__` (main, mem, video, gxlist) y 3 correcciones de avisos de GCC.

### 9.1 Cambio de diseño del renderizador (respecto a §4.2)

En lugar de reescribir los ~40 puntos del motor que hablan con el hardware 3D
de la DS, el port incluye **un motor de geometría DS por software**
(`src/render/gx2/dsgx.cpp`) que recibe exactamente los mismos registros,
palabras de FIFO y listas empaquetadas que el código original, ejecuta la
tubería de geometría de la DS (pilas de matrices, matriz de recorte,
iluminación de 4 luces, texgen, primitivas tri/quad/strip, culling, plano
lejano, niebla) y entrega triángulos en espacio de recorte a **GX2**
(`gx2_backend.cpp`), que los rasteriza en la GPU con un shader propio
(`shaders/dsgx.vsh/.psh`, ensamblado con `latte-assembler` de decaf-emu).
Así se conserva todo el código del motor y la lógica de render original
(presupuestos de polígonos, listas, skinning con slots de la pila de matrices).

| DS | Wii U |
|---|---|
| Registros `GFX_*`, `MATRIX_*` | objetos proxy → `dsgx::write32` (`nds/dsgx_regs.h`) |
| `videoGL.h` de BlocksDS (inline) | el mismo archivo, sin cambios en las funciones |
| Listas por DMA al FIFO | `dsgx::callList` (mismo formato empaquetado) |
| VRAM de texturas/paletas | cada nombre de textura guarda sus texeles; la GPU recibe RGBA8 decodificado al primer uso (A3I5, PAL4/16/256, A5I3, directo; color 0 transparente) |
| `glFlush` + `swiWaitForVBlank` | fin de fotograma + `gx2be::present()`: una sola `GX2SwapScanBuffers` para TV y GamePad (60 Hz máx.) |
| Pantalla inferior (BG bitmap / consola) | textura en el GamePad, 640x480 centrada (sin estirar) |
| 16 canales de sonido | 16 voces AX a TV y GamePad (PCM8/PCM16; IMA-ADPCM decodificado al iniciar) |
| Divisor / raíz por hardware | mismas funciones en C (`nds/arm9/math.h`) |

### 9.2 Verificado vs pendiente

| Elemento | Estado |
|---|---|
| Compilación + enlace de todo el motor, sin avisos | **verificado** (CI) |
| Arranque de la fase 2 en consola | **verificado en hardware** (§8) |
| Inicio de GX2/WHB, carga del shader, AX, bucle ProcUI | **pendiente de prueba en consola** |
| Imagen 3D correcta (orientación, culling, profundidad, niebla) | **pendiente de prueba en consola** |
| Shader de píxel escrito a mano (microcódigo Latte) | ensamblado y validado por `latte-assembler`; **pendiente en consola** |
| Assets en orden de bytes Wii U | **pendiente**: el motor lee las estructuras de `ds_formats.h` directamente; los assets de DS (little-endian) no se pueden usar tal cual en el PowerPC (big-endian). Siguiente tarea: conversor `tools/wiiu` (post-proceso por formato) |
| Captura de audio de las pruebas DEBUG, capturas de pantalla DEBUG | no disponibles en Wii U (se informa en el log) |
| Textura 4x4 comprimida (`GL_COMPRESSED`) | no la produce el pipeline; se dibuja blanca si apareciera |
| Polígonos de alfa 0 (alambre en DS) | no se dibujan |

## 7. Registro de archivos modificados

| Fase | Archivo | Cambio |
|---|---|---|
| 1 | `PORTING_PLAN_WIIU.md` | nuevo: este plan |
| 2 | `Makefile.wiiu` | nuevo: compilación Wii U (WUT) → `gtasads_wiiu.rpx/.wuhb`, `WERROR=1` |
| 2 | `.github/workflows/wiiu.yml` | nuevo: compila con la imagen oficial `devkitpro/devkitppc` y guarda el `.wuhb` |
| 2 | `src/platform/wiiu/include/nds/ndstypes.h` | nuevo: tipos y bits de teclas de libnds para Wii U (mismos valores) |
| 2 | `src/platform/wiiu/wiiu_input.cpp` | nuevo: `input::` con GamePad (VPAD) + Pro Controller (KPAD), flancos propios, zona muerta, táctil → 256x192 |
| 2 | `src/platform/wiiu/wiiu_timing.cpp` | nuevo: `timing::` con el reloj del sistema, ritmo de 60 Hz |
| 2 | `src/platform/wiiu/wiiu_fs.cpp` | nuevo: dispositivo `game:` (devoptab) → `sd:/wiiu/apps/gtasads/`, sonda de archivos |
| 2 | `src/platform/wiiu/wiiu_log.cpp`, `wiiu_platform.h` | nuevo: registro en la SD + OSReport |
| 2 | `src/platform/wiiu/wiiu_phase2_main.cpp` | nuevo: programa de prueba de la fase 2 (texto en TV y GamePad) |
| 2 | `src/platform/input.h/.cpp`, `timing.h` | sticks analógicos, `input::init`, `timing::waitNextFrame` (solo Wii U) |
| 3-6 | `src/render/gx2/dsgx.h/.cpp` | nuevo: motor de geometría DS por software |
| 3-6 | `src/render/gx2/gx2_backend.h/.cpp`, `dstex.h` | nuevo: presentación GX2 (TV + GamePad), decodificación de texturas DS |
| 3-6 | `src/render/gx2/shaders/dsgx.vsh/.psh/.gsh`, `dsgx_gsh.h` | nuevo: shaders Latte ensamblados |
| 3-6 | `src/platform/wiiu/include/nds.h`, `nds/dsgx_regs.h`, `nds/arm9/{videoGL,math,trig_lut,sassert}.h` | nuevo: libnds compatible sobre Wii U (videoGL y trig_lut de BlocksDS, licencia Zlib) |
| 3-6 | `src/platform/wiiu/wiiu_videogl.cpp`, `nds_trig.c` | nuevo: parte no inline de videoGL (BlocksDS) + memoria de texturas |
| 3-6 | `src/platform/wiiu/wiiu_sub.cpp`, `wiiu_font8x8.h` | nuevo: BG bitmap y consola de texto de la pantalla inferior → GamePad |
| 3-6 | `src/platform/wiiu/wiiu_sound.cpp` | nuevo: canales de sonido libnds → voces AX |
| 3-6 | `src/platform/wiiu/wiiu_system.cpp` | nuevo: temporizador en unidades del bus DS, vblank = presentar, brillo, salir |
| 3-6 | `src/mem/mem.cpp`, `budget.h` | arena MEM2 de 96 MB con mutex (Wii U); presupuestos DSi para el mundo |
| 3-6 | `src/main.cpp` | bucle `WHBProcIsRunning`, inicio/cierre de WHB, AX, log |
| 3-6 | `src/platform/video.cpp` | se compila también en Wii U (inicia GX2; sin ventana de subida de VRAM) |
| 3-6 | `src/render/gxlist.cpp` | `callList` → `dsgx::callList` en Wii U |
| 3-6 | `src/hud/debugui.cpp`, `src/game/collision.cpp` | correcciones de avisos de GCC PPC (formatos, variable sin inicializar) |
| 3-6 | `Makefile.wiiu` | compila el motor completo (`PHASE=3`); la prueba de la fase 2 queda en `tools/wiiu/phase2_test_main.cpp` (commit 116bd0a) |
| 3-6 | `tools/wiiu/build_latte_assembler.sh`, `build_shaders.sh` | nuevo: reconstruir el ensamblador y los shaders |
