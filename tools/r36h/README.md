# GTA III en R36H

## Referencia del 12 de diciembre de 2026

- Insumos en `D:/01Claude/GTA3/GTA_3_1.0` y `D:/01Claude/GTA3/regta3 r36s`. El paquete trae el motor y un overlay `re3-data`. Los archivos de la edición clásica se suministran por separado. [Ficha de PortMaster](https://portmaster.games/port/?name=gta3)
- El lanzador declara `nosro1/re3`, rama `sdl2`. Checkout local con `ead2747eadbbdbf0e134eea6679364153dd6c4b8` y librw `81c9426cdde73717b04ae4dfc0f6c255f74a3a8a` (MIT). El commit exacto de cada ELF sigue sin comprobarse. El motor carece de un archivo de licencia en ese commit y su CMake marca la licencia como pendiente. Checkout y builds de uso local. [Fuente declarada por el lanzador](https://github.com/nosro1/re3/tree/sdl2)
- OptiPort cotejado con `d56a476014c6d82acfddd6ed00faf43da6e38676`.
- El paquete configura `FrameLimiter=1`, `VSync=0` y `DrawDistance=1`. Selecciona `re3_gl` cuando `glxinfo` devuelve una versión de OpenGL. `re3` importa `SDL_GL_SwapWindow` y `re3_gl` importa `glfwSwapBuffers`. Los dos ELF son AArch64.

| Archivo del paquete | SHA-256 |
| --- | --- |
| Lanzador | `49fc8590edf6d3c2109b4a7f6a07714e1475da213b41908ea2e6c9b499f6df0f` |
| `re3` | `d33f2446c4fc89f9a05c07e0dc0b60646c1115129db73cb00e33f5606feeedb0` |
| `re3_gl` | `2dbc375f6029b581caec97d3cb50ec741d6fe1d4d0640431ed71c865fcc52f03` |
| `re3.ini` | `7180b1619d6a0b63199e082295837edf0a631f134129395850d52b53cd52072d` |

## Medición en consola

Detectar la R36H antes de pedir turno. Usar `inspect_console.sh` con `r36serie.ps1 -Dueno GTA3 -Script`. Comparar los hashes con la referencia y registrar el modo efectivo. El estado DRM antes de arrancar describe USBdiag. Volver a leerlo durante el juego. Usar 640 × 480 a ~59,94 Hz si está anunciado y restaurar el modo anterior si la prueba lo cambia.

Compilar la sonda con el sysroot ARM64 compatible. Verificar SHA-256 tras transferirla mediante la cola USBdiag. Aplicar `LD_PRELOAD` y `RE3_SWAP_TRACE` sólo al ejecutable del juego dentro de una copia de prueba del lanzador y su perfil. Usar una ruta absoluta nueva para cada traza. La sonda conserva hasta 65.536 muestras en RAM y escribe la traza al salir normalmente.

```sh
clang-20 --target=aarch64-linux-gnu --sysroot=/opt/pm-sysroot \
  --gcc-toolchain=/usr -shared -fPIC -O2 -Wall -Wextra -Werror \
  tools/r36h/swap_trace.c -o /tmp/re3-swap-focal-arm64.so -ldl
readelf -h -V /tmp/re3-swap-focal-arm64.so
sha256sum /tmp/re3-swap-focal-arm64.so
```

Fijar una copia de partida, posición, vehículo, cámara y entrada. Usar primero un tramo de conducción en Portland con tráfico, frenada, giro y cambio de sector. Usar otro tramo exigente con lluvia o cruce entre zonas cuando haya una partida apropiada. Registrar inicio y final de cada tramo desde el reloj de la traza y constatar los puntos de paso. Medir arranque y transiciones por separado. Repetir control y candidata en orden alternado y con temperatura inicial comparable. Antes de copiar datos pesados, comprobar espacio, dejar 1,5 GB y seguir `ALMACENAMIENTO-R36H.md`.

```sh
python3 tools/r36h/summarize_swap.py /ruta/privada/de/traza.csv \
  --start 20 --end 80 --refresh-hz 59.94
```

Los tiempos son desde la carga de la sonda. La cabecera conserva el origen en nanosegundos de `CLOCK_MONOTONIC`, que permite alinear marcas externas del mismo reloj. El ejemplo de ventana usa valores ilustrativos. La métrica principal es la cadencia de retornos de swap, incluidos p95, p99 y peores intervalos. Para acreditar cuadros únicos visibles hacen falta confirmaciones de presentación DRM y, si el backend puede repetir imágenes, evidencia de contenido. El tiempo dentro de swap puede incluir cola o sincronización del driver. Medir GPU y reloj lógico por sus propios contadores.

## Auditoría del reloj

| Contrato | Ruta observada | Prueba a igualdad de tiempo e input |
| --- | --- | --- |
| Cadencia | `RsGlobal.maxFPS = 30` en el checkout. El bucle de SDL2 y el de GLFW consultan el límite antes de llamar a Idle. En `CTimer::Update`, el acumulador de cuadros lógicos de 30 Hz coexiste con el delta real que usa el bucle. | Medir el ELF original en el hardware. Contar procesamiento autoritativo, swap y refrescos como magnitudes distintas. |
| Vehículos y colisiones | `CAutomobile::ProcessControl` usa delta en freno, ruedas y amortiguación. `CPhysical::ProcessCollision` deriva subpasos del desplazamiento y modifica temporalmente el delta. | Comparar posición, velocidad, contactos y daño con una secuencia de acelerar, frenar, girar y colisionar. |
| Cámara y animación | `CGame::Process` actualiza cámara y mundo en cada paso. Cámara y poses tienen estado acumulado. | Comparar controles de cámara, continuidad y eventos de animación. |
| Relojes y misiones | `CGame::Process` ejecuta scripts, reloj y estado del mundo. `CRunningScript::Process` consume el delta en ms para los temporizadores de script. | Comparar tiempos, transiciones de objetivos y reanudación de partida. |
| Audio | `DMAudio.Service` corre en Idle. Partes de `AudioManager` consultan el reloj lógico y otras aplican el delta al volumen. | Comparar duración y ritmo de radio, secuencias y efectos. Medir cola de audio, cortes y underruns. |
| Mando | `CPad::UpdatePads` corre al inicio del procesamiento. El lanzador configura SDL y GPTOKEYB. | Verificar entrada efectiva, flancos, ambos sticks, menús, conducción y pausa. |

Primero reunir referencia física y medir el coste de la sonda. Si surgen huecos en juego, medir lógica, lista de render, draw, streaming, espera de cola y GPU. Evaluar precarga con los shaders observados y comparar Vulkan con el backend del paquete sólo con paridad de imagen y respaldo funcional. Las distribuciones de cadencia y los tirones de LosSantosx sirven como referencia en hardware comparable con la escena de cada juego identificada.

## Arranque verificado en PC

Con los datos del usuario y el overlay del paquete en una copia de trabajo, el build x86-64 original lanzó `SIGFPE` en `cMusicManager::Initialise` al calcular una posición de pista con duración cero. Con la corrección entró al menú y cerró normalmente. El audio de estas pruebas llevó salida nula de OpenAL.

Al comenzar una partida faltaba `splash1.txd` y el cargador lo abría de nuevo en un bucle. La ruta de pantallas de carga intenta abrir el archivo una vez y, si falta, mantiene la imagen precargada. También se observó un bloqueo en `CdStreamSync` después de un cierre abrupto y con semáforos nombrados de la prueba anterior. El build de Linux usa los semáforos privados que ya tenía el port para Switch.

Con los tres ajustes, la prueba automatizada por SDL alcanzó `GS_PLAYING_GAME`, inició la secuencia de apertura y salió normalmente en WSL con SDL2 y GLES por software. La sonda registró 1.327 swaps durante todo el arranque, menú y secuencia, sin pérdida de muestras. Los dos hooks de la sonda también se probaron en AArch64 con QEMU y el sysroot de PortMaster. Quedan pendientes el recorrido jugable, la referencia del paquete en la R36H y el contraste a 30/60 con audio físico, mando y progreso.
