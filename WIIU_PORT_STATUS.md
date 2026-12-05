# Estado real del port de GTA SA DS a Wii U

Actualizado: 2026-12-05 · rama `wiiu-port` · este documento solo marca como
**verificado** lo que tiene evidencia (compilación en CI o prueba en consola
informada por el usuario).

## Leyenda de clasificación

1. **Reutilizable directamente**: el mismo código fuente compila y corre en Wii U.
2. **Necesita modificaciones**: pequeños cambios (`#ifdef __WIIU__`) en el original.
3. **Implementación específica de Wii U**: código nuevo detrás de la misma interfaz.
4. **Reescritura completa**: el sistema original no sirve en Wii U.

Estados: **verificado en consola** · **compila (CI)** · **pendiente de prueba en consola** · **pendiente (no hecho)**.

## Compilaciones de referencia

| Qué | Run de CI | Resultado |
|---|---|---|
| Prueba de plataforma de la fase 2 | 47442538403 | **verificado en consola** (31 fps, entrada OK) — código en `tools/wiiu/phase2_test_main.cpp`, commit 116bd0a |
| Motor completo (primera versión) | 47482440674 | compila; en consola: **pantalla negra con puntos** (informado por el usuario) |
| Motor completo + recuperación del arranque | 47484685949 | compila; **pendiente de prueba en consola** |
| ROM original de Nintendo DS (BlocksDS 1.24) | 47484686015 | **compila** (la versión DS no se rompió) |

## Causa de la pantalla negra (fase A)

El shader GX2 se ensamblaba con `latte-assembler` (decaf-emu). Ese programa
tiene un error: recibe los comentarios sin el `;` inicial y su expresión
regular lo exige, así que **ignoraba en silencio todas las líneas
`; $REGISTRO = valor`**. El shader resultante no tenía semánticas de vértice,
ni salidas hacia el shader de píxel, ni nombres de atributos; además el
código de inicio no comprobaba el resultado de `WHBGfxInitShaderAttribute`.
La GPU recibía vértices sin datos: pantalla negra (los puntos son el búfer
de barrido sin inicializar).

Corrección (commit «Fase A»): ensamblador parcheado (`tools/wiiu/build_latte_assembler.sh`),
shader regenerado y comprobado registro a registro contra un shader conocido
(libgui): VS con 1 grupo de salidas, 3 semánticas y 3 atributos; PS con 2
entradas interpoladas. En el arranque se valida el shader y cualquier fallo
de GX2 muestra un mensaje (OSScreen) en vez de colgarse. Un vigilante escribe
`BLOQUEO` y la etapa en el registro si el programa deja de avanzar 5 s.

## Sistemas

| Sistema | Archivos | Clase | Estado |
|---|---|---|---|
| Bucle principal | `src/main.cpp` | 2 | compila; 3 bloques `#ifdef __WIIU__` (ProcUI, comprobación previa, cierre) |
| Lógica de CJ (locomoción, saltar, pelear, apuntar) | `game/player.cpp`, `cj.cpp`, `pedmove.cpp`, `melee.h` | 1 | compila; pendiente de assets Wii U y prueba |
| Cámara (órbita, colisión con paredes) | `game/player.cpp`, `renderer.cpp` | 1 | compila; la cámara usa el stick derecho vía `input::State` (fase 2) |
| Modelos (DMDL) y listas de dibujo | `assets/model.cpp`, `render/gxlist.cpp` | 1/2 | compila; `callList` → motor de geometría por software |
| Animaciones y skinning (slots de la pila de matrices) | `game/anim*.cpp`, `pedanim.cpp`, `cj.cpp` | 1 | compila; el skinning de la DS se reproduce con la pila de matrices emulada |
| Vehículos (física fija, daños, luces, sonidos) | `game/vehicle*.cpp`, `vehphys.cpp` | 1 | compila |
| Peatones, tráfico, IA, población | `game/peds.cpp`, `peddata.cpp`, `pedmodel.cpp` | 1 | compila |
| Física y colisiones | `game/collision.cpp`, `vehphys.cpp` | 1 (1 aviso de GCC corregido) | compila; paso fijo de 60 Hz original conservado |
| Clima, ciclo día/noche, cielo, niebla | `game/weather.cpp`, `timecycle.cpp`, `render/sky.cpp` | 1 | compila; la niebla DS se aplica por vértice (la DS la aplica por píxel) |
| Misiones, cinemáticas, entradas/salidas | `game/missions.cpp`, `cutscene.cpp`, `entryexits.cpp` | 1 | compila |
| HUD, radar, fuentes | `game/hud/*` | 1 | compila; dibujado por CPU en el mapa de bits inferior → GamePad |
| Menús (frontend, pausa) | `game/menu/menu.cpp` | 1 | compila |
| UI de depuración | `hud/debugui.cpp` | 2 | compila (formatos `%lu` corregidos); consola en el GamePad |
| Audio: gestor de sonidos virtuales, entidades, radio, streaming | `audio/*` | 1 | compila |
| Audio: canales de hardware | `audio/aehardware.cpp` → `audio/wiiu/wiiu_sound.cpp` | 3 | compila; 16 voces AX; pendiente de prueba |
| Streaming del mundo (sectores, LRU, HD/LOD) | `game/world.cpp`, `streaming.cpp` | 1 | compila; presupuestos DSi en Wii U |
| Memoria (TLSF, pools, Scratch/PERM) | `mem/*` | 2 | compila; arena MEM2 de 96 MB + mutex |
| Sistema de archivos `game:` | `filesystem/wiiu/wiiu_fs.cpp` | 3 | **verificado en consola** (fase 2: sonda de archivos) |
| Entrada GamePad + Pro Controller | `input/wiiu/wiiu_input.cpp` | 3 | **verificado en consola** (fase 2: botones, sticks, ZL) |
| Tiempo | `platform/wiiu/wiiu_timing.cpp`, `wiiu_system.cpp` | 3 | compila; ticks en unidades del bus DS para las estadísticas originales |
| Render 3D (hardware GX de la DS) | `render/gx2/dsgx.cpp` | 3 | compila; motor de geometría DS por software |
| Rasterizado / presentación | `render/gx2/gx2_backend.cpp`, `shaders/` | 3 | compila; **pendiente de prueba en consola** (tras corregir el shader) |
| Texturas DS (VRAM, paletas) | `platform/wiiu/wiiu_videogl.cpp`, `render/gx2/dstex.h` | 3 | compila; decodificación a RGBA8 |
| Pantalla inferior (BG mapa de bits, consola) | `platform/wiiu/wiiu_sub.cpp` | 3 | compila |
| Vídeos de introducción (DVID) | `game/intro.cpp` | 1 | compila; necesita assets Wii U |
| Formatos de assets (DSPK, DTEX, DTXD, DMDL, DCOL, DANM, DSND, DSFX, DSBK, DSBL, DSST, DVID, DWLD, DVEH, DPED, DENX, DPOI, DSRT, GXT) | `tools/wiiu/wiiu_assets.mjs` | 3 (conversión) | **implementado**: `--target wiiu` / conversor de carpetas; pruebas con los escritores reales (DMDL, DANM, DSND, DVID, DSPK, DENX) y construidas (DTXD/DTEX, GXT) en CI; DCOL, DWLD, DVEH, DPED, DSFX/DSBK/DSBL, DSST, DSRT, DPOI: validados solo por la comprobación de cobertura al convertir los datos reales |
| Conversión de assets en la consola (A en la pantalla «Assets en formato DS») | `platform/wiiu/wiiu_assetconv.cpp`, `wiiu_message.cpp` | 3 | compila; en CI su versión para PC produce archivos **idénticos byte a byte** al conversor JS; pendiente de prueba en consola |
| Controles Wii U en juego (A saltar, B golpear, X vehículo, Y correr, L/ZL apuntar, R/ZR disparar, stick analógico, stick derecho = cámara, conducción con ZR/ZL) | `game/pad.cpp`, `game/player.cpp` | 2 | compila; pendiente de prueba en consola |
| `main.scm` (desplazamientos de misiones) | `game/missions.cpp` | 2 | lectura little-endian explícita (igual en DS) |
| Capturas de pantalla / audio de las pruebas DEBUG | `platform/video.cpp`, `aehardware.cpp` | — | no disponibles en Wii U (se informa en el registro) |

## Criterios de finalización

| Criterio | Estado |
|---|---|
| Existe un WUHB instalable | **sí (CI)** — 47484685949 |
| El juego arranca en Wii U | pendiente de prueba (el programa arranca; el juego necesita los assets Wii U) |
| Se muestra el mundo 3D | pendiente |
| CJ aparece / tiene animaciones | pendiente |
| Stick izquierdo mueve a CJ / derecho la cámara | pendiente (entrada verificada en la fase 2) |
| Saltar, correr, caminar | pendiente |
| Colisiones, mapa | pendiente |
| Vehículos aparecen / se conducen | pendiente |
| Peatones | pendiente |
| HUD, radar, menú | pendiente |
| Audio, radio | pendiente |
| GamePad / Pro Controller | entrada verificada (fase 2); en juego pendiente |
| Sin bloqueos durante la partida | pendiente |
| Prueba física de jugabilidad | pendiente |

## Siguiente trabajo

1. Convertir los assets reales del usuario (`INSTALL_WIIU.md`) y probar el juego.
2. Prueba en consola de la build 47484685949 (ver «Qué probar»).
3. Con assets Wii U: menú, pantalla de carga, CJ, mundo; medición de FPS real.

## Qué probar en la consola (build 47484685949)

1. Abre el WUHB con los archivos actuales de la SD (formato DS).
   - Esperado: en TV y GamePad, el mensaje «Assets sin convertir» dibujado por
     GX2 (texto de colores sobre negro, 4:3). Eso confirma que GX2 y el shader
     funcionan en la consola.
   - Si en su lugar aparece una pantalla de texto sobre fondo rojo oscuro «Error grafico
     (GX2)», el registro dice qué paso falló.
2. HOME debe abrir el menú HOME y permitir cerrar el programa.
3. Envía `sd:/wiiu/apps/gtasads/gtasads_wiiu.log`.
