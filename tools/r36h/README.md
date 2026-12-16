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

## Criterios de salida para Vulkan

La primera pasada jugable en R36H con Mali-G31 usó salida Vulkan directa, 640 × 480 y modo DRM de 59,936 Hz. El panel volvió a 77,378 Hz al salir. Con el límite de 60, la conducción de siete segundos dio 30,50 retornos/s, p95 de 35,11 ms, p99 de 39,23 ms y máximo de 43,69 ms. El juego registró aceleración, giro, freno y daño por colisión. El p95 del intervalo en GPU fue 18,74 ms y la mediana de espera de valla 14,44 ms. No hubo copias de framebuffer ni interrupciones de cola de OpenAL durante esos siete segundos. Las entradas fueron sintéticas y la partida no llegó al guardado.

Con dos cuadros en vuelo y variantes opacas sin descarte de alfa, la misma prueba alcanzó 47,15 retornos/s, p95 de 27,03 ms, p99 de 34,69 ms y máximo de 47,14 ms. El p95 de GPU bajó a 14,42 ms y la mediana de espera de valla a 0,016 ms. La mediana de dibujo de escena en CPU fue 12,53 ms y el p95 de adquisición alcanzó 8,01 ms. Se registraron 330 presentaciones válidas, sin interrupciones confirmadas de cola de OpenAL. El panel volvió a 77,378 Hz. La prueba aún no alcanza 60 FPS sostenidos.

Al moderar el trabajo de cámara por pasada y compilar con ThinLTO, otra ejecución alcanzó 51,08 retornos/s, p95 de 26,36 ms, p99 de 33,81 ms y máximo de 41,45 ms. El p95 de GPU fue 14,06 ms. ALSA mostró reproducción activa, OpenAL registró 357 muestras de cola en el intervalo de conducción sin interrupciones confirmadas y la memoria disponible se mantuvo en al menos 462.840 KiB durante el registro. La prueba de guardado separada escribió la ranura 1 en un perfil temporal, validó su checksum, cerró Vulkan y abrió otro proceso. El nuevo proceso recargó los valores de prueba de dinero y misiones, y el SHA-256 del guardado coincidió. Este ensayo llama a la rutina normal de guardado desde el diagnóstico y omite el trayecto al refugio.

En los 357 cuadros de conducción de esa pasada, las esperas síncronas de lectura sumaron 0 ms. La actualización de streaming llegó a 21,44 ms en un cuadro. Antes de habilitar el control hubo una ráfaga de 280 esperas cuyo total fue 143 ms, frente a 52,76 s en otra pasada que agotó su plazo durante el arranque. El informe de motor desglosa las actualizaciones recientes en búsqueda de modelos, descarte de objetos y carga. Conserva las esperas de lectura como una medición independiente, que puede solaparse con una etapa.

Los tres cuadros con mayor tiempo de streaming registraron 18, 14 y 12 altas de texturas. La copia de imágenes en esos cuadros ocupó entre 4,31 y 5,02 ms. En PC, el copiado por filas completas bajó de 28,12 a 6,13 ms acumulados para 1.431 texturas de diccionarios del mundo. Los hashes por nivel mip, la transparencia y las dimensiones coincidieron.

La candidata con caché CPU de geometría empaquetada, viewport reutilizado y ThinLTO registró 57,66 retornos/s en 403 muestras de conducción. El p50 fue 16,79 ms, el p95 19,08 ms, el p99 27,35 ms y el máximo 39,01 ms. El p95 de GPU fue 13,99 ms y OpenAL no registró interrupciones de cola. Los cuatro intervalos más largos coincidieron con actualizaciones de streaming de 12,13 a 19,45 ms. Esas muestras preceden al copiado RGBA por filas y a la geometría residente.

### Cobertura por situación de juego

Activar `RE3_FRAME_COVERAGE=1` en una captura con `RE3_FRAME_TRACE`. El informe `python3 tools/r36h/summarize_coverage.py core.csv --refresh-hz 59.935683` agrupa los intervalos de presentación adyacentes por isla, distrito numérico, día o noche, clima y transición. En los intervalos con conducción registra modelo y velocidad horizontal. Distingue armas equipadas de armas usadas y vehículos enviados al renderizador de vehículos conducidos. Los eventos de armas y explosiones también se agrupan en ventanas de 500 ms. Un envío al renderizador indica trabajo de escena y puede incluir vehículos ocultos detrás de otros objetos. Los percentiles y la tasa requieren al menos 100 intervalos por grupo.

En las pruebas de Portland, `RE3_PORTLAND_WEATHER` permite seleccionar `sunny`, `cloudy`, `rainy` o `foggy`. Los valores capturados confirman qué clima aplicó el motor. `RE3_PORTLAND_COMBAT=1` activa un ensayo de pistola y explosión de coche. Ambos usan el inyector SDL con un perfil temporal. Ejecutar las pasadas de cadencia una a la vez y fijar el refresco real del equipo.

La matriz incluye Portland, Staunton Island y Shoreside Vale, 31 distritos y zonas de navegación por código del mapa, recorridos rápidos y cruces de isla, los cuatro climas y sus transiciones, 61 modelos de vehículo de los datos base, 13 entradas del inventario de armas, armas especiales y diez tipos de explosión. El tren, los aviones del tráfico y otros vehículos de guion requieren recorridos que confirmen que entraron al render. Las pruebas locales ya confirmaron los cuatro climas, el uso de pistola, la explosión de coche y el registro de un Kuruma. Esas comprobaciones verifican la captura y dejan abierta la medición física de la matriz.

La R36H completó los doce tramos rectos con el Kuruma a 640 × 480 y 59,936 Hz. Cada celda muestra retornos de presentación por segundo, p95 y p99 en milisegundos, durante seis segundos desde el primer acelerón. Todos registraron aceleración y freno, cero errores de presentación y cero interrupciones confirmadas de cola de OpenAL. El modo del panel se restauró al terminar cada pasada. Cada ruta empieza dentro de su isla.

| Isla | Sol | Nublado | Lluvia | Niebla |
| --- | --- | --- | --- | --- |
| Portland | 57,31 / 20,81 / 35,24 | 57,87 / 19,12 / 35,02 | 38,52 / 35,18 / 39,67 | 59,37 / 17,88 / 28,65 |
| Staunton Island | 52,31 / 27,46 / 34,90 | 51,37 / 28,03 / 36,78 | 37,92 / 35,66 / 39,50 | 58,22 / 20,07 / 33,05 |
| Shoreside Vale | 54,41 / 25,26 / 29,50 | 50,83 / 25,68 / 28,53 | 39,76 / 34,17 / 37,07 | 59,63 / 17,86 / 20,98 |

La GPU con lluvia registró p95 de 29,86 ms en Portland, 31,91 ms en Staunton y 29,73 ms en Shoreside. En Portland nublado quedó en 12,80 ms. Las pasadas no validan el audio audible, el mando físico, los cruces de isla ni la equivalencia de colisiones a 60.

En un perfil aislado de la R36H con la revisión de prueba cf72658e se registraron ocho disparos de pistola y una explosión de coche en cada prueba con límite de 30 y 60. En la ventana de un segundo alrededor de la explosión se midieron 29,38 FPS con p95 de 37,42 ms y 57,26 FPS con p95 de 21,28 ms, respectivamente. Esto verifica los eventos del escenario. La equivalencia de trayectorias y daños necesita ensayos controlados adicionales.

Una prueba aislada de proyectiles en PC ejecutó las actualizaciones de explosiones y proyectiles antes de avanzar la física, como en el juego. Incluyó siete casos a 30, 38 y 60 pasos por segundo y añadió un choque de cohete cerca del vencimiento de la mecha. Un prototipo corrigió la explosión por tiempo en vuelo libre a 60. Pasó de 17 ms antes de la referencia de 30 a coincidir con ella, y de 1,04037 unidades de diferencia en la posición a 0,00056. La traza completa a 30 coincidió byte a byte. A 38, el error espacial bajó a 0,00823 unidades y el evento quedó 14 ms tarde. Los choques de cohete conservaron las diferencias entre tasas. El prototipo sigue en el banco de pruebas.

La prueba ampliada a diez casos incorporó impactos de cohete diagonales, rasantes y a corta distancia. En el choque frontal, la posición de la explosión coincidió con la posición previa más el desplazamiento de rebote del paso físico, con un error inferior a 0,00001 unidades en las tres tasas. Proyectar ese rebote sobre el paso de referencia de 30 redujo a 60 el error frontal de 0,781 a 0,006 unidades y el error del choque cercano a la mecha de 1,822 a 0,021. El caso rasante empeoró de 2,828 a 3,637 y el reloj de detección del choque quedó igual. Se conservó la lógica de impacto actual.

En el lanzallamas, las consultas de incendio de vehículos y el vencimiento de cada emisión usan ticks lógicos de 30 Hz al seleccionar un límite superior a 30. Un ensayo con cuatro emisiones registró 31 consultas a 30, 39 a 38 y 61 a 60 con el código anterior. Con el cambio registró 31 en las tres tasas. Los tiempos y ranuras de las consultas fueron idénticos a 30 y 60. A 38, la detección se procesó en el siguiente cuadro disponible con un retraso de hasta 24 ms en este caso. El ensayo verifica la cadencia de las consultas, no el daño resultante sobre vehículos en movimiento.

En PC, un diagnóstico fijó la salud del motor al entrar en un Kuruma estacionado. Con pasos de simulación de 30 Hz, el motor ardió a los 500 ms y explotó 5.033 ms después. A 60 Hz, el código anterior tardó 250 y 5.200 ms. Con desgaste por ticks lógicos y acumulación fraccional del temporizador, a 60 Hz se midieron 500 y 5.000 ms. La prueba controló el paso de simulación. La cadencia de presentación se mide por separado.

En una prueba de sirena dentro del proceso de juego, un coche de policía y un Kuruma de tráfico ejercitaron la acción de ceder el paso cada vez que vencía la comprobación. En 60 ticks lógicos se observaron siete maniobras a 30 Hz y siete a 60 Hz con la corrección, en los mismos ticks. El código anterior pidió 15 maniobras a 60 Hz. La sonda verifica el cambio de estado de la IA y el paso del coche a simulación física. Falta comprobar la trayectoria de la maniobra con tráfico continuo.

Una ruta de entrada SDL sobre el juego real en PC accionó sucesivamente Colt45, Uzi, escopeta, AK-47 y M16 durante 6,5 segundos de juego por arma. Con límites de 30 y 60 se detectaron 23/22, 50/46, 5/6, 53/54 y 108/85 disparos. El recorrido con límite de 60 no sostuvo esa frecuencia de presentación. Esta comparación local deja abierta la atribución entre cadencia efectiva y animación de disparo. La diferencia de M16 requiere pruebas a pasos controlados.

El ensayo a pasos fijos reprodujo un bloqueo tras el primer disparo con M16 y AK-47 a 60. La resta del paso de animación podía redondear por encima del marcador de disparo coincidente con el inicio del bucle. Se ajustó la comparación sólo para ese caso, en la animación principal de armas de impacto instantáneo y con límite superior a 30. En nueve segundos de prueba fija, M16 pasó de 1 a 120 disparos y AK-47 de 1 a 60. Las trazas de M16 a 30 y Uzi a 60 quedaron idénticas. Se descartó alterar la longitud del bucle de M16, porque igualaba los ensayos a pasos fijos pero reducía los disparos en la ruta real de PC con cadencia variable. La regularidad de la animación y el audio de disparos aún requieren verificación física.

En la reproducción Vulkan de Portland con controles SDL y límite de 60, la ventana de 6,5 segundos del M16 registró 84 disparos con el control y 90 con la corrección. Las tasas efectivas fueron 42,61 y 42,27 FPS. El p95 de los intervalos de presentación fue 26,09 y 25,81 ms y el p99 fue 29,42 y 30,13 ms. Esta pasada cubre el marcador de disparo en el juego completo bajo cadencia variable. El diagnóstico ARM64 con la misma sonda SDL también presentó 90 cuadros en QEMU en una prueba de arranque Vulkan.






`python3 tools/r36h/coverage_matrix.py inventario.json informe1.json informe2.json --platform R36H` cruza el catálogo de vehículos y explosiones con los informes de un solo equipo. Conserva cada medición por separado y deja vacías las pruebas pendientes. Los vehículos manejables requieren una observación del jugador como conductor, el RC requiere control remoto y los vehículos de guion requieren un envío al renderizador. La matriz exige recorridos rápidos bajo cada clima en cada isla.

La edición final de R36H/R36S debe arrancar desde Ports con Vulkan activo. Mantener el ejecutable GLES de referencia para las comparaciones locales. La prueba `--vulkan-device-probe` comprueba el arranque y la presentación a través de `rw::Device`. Para validar el juego completo, arrancar sin esa opción y comprobar la API efectiva en el registro.

En la prueba visual de Portland en PC, las coronas de farola y luces traseras recuperaron su mezcla aditiva y dejaron de dibujar rectángulos negros. También quedó visible la escena fuera del borde circular del radar, al conservar el color del destino mientras la máscara escribe profundidad. Se comprobó en dos capturas de una pasada Vulkan real que cerró normalmente. La paridad del resto de las escenas y efectos sigue pendiente en Mali.
En Portland lluvioso, se midió una copia de 307.200 píxeles por cuadro en 233 cuadros. En una comparación alternada de trece bloques, sustituir el blit por una copia directa redujo la mediana GPU en 0,13 ms. El p95 pasó de 29,07 a 28,46 ms y el p99 pasó de 31,34 a 32,20 ms. Un compositor que evitaba la copia y conservaba la profundidad obtuvo 37,38 FPS con p95 GPU de 30,24 ms. Omitir el dibujo de las gotas en una pasada diagnóstica dio 39,46 FPS con p95 GPU de 28,75 ms. Se mantuvo el render de lluvia de la RC. Una pasada que alternó el dibujo de las partículas de lluvia 2D en la misma escena, conservando las gotas de pantalla y una copia en cada cuadro, registró 112 cuadros de control y 115 de diagnóstico. El p50 GPU pasó de 26,32 a 18,08 ms y el p95 de 32,07 a 25,82 ms. La mediana de la diferencia en trece bloques equilibrados fue −6,52 ms. El control dibujó una mediana de 249 cuadriláteros, con superficie estimada sin recorte de 1,95 millones de píxeles por cuadro. La variante R8 con reconstrucción RGB en el descriptor de imagen conservó la salida RGBA en la comparación píxel a píxel de PC. En Mali, 112 cuadros por modo y trece bloques comparables dieron una diferencia de mediana de −0,007 ms y p95 GPU de 29,63 a 30,12 ms. Se descartó para distribución.

La lluvia 2D original intenta emitir una tanda por actualización, así que su densidad puede depender de la cadencia del motor. Un prototipo aislado filtra las tandas sólo al dibujar según el paso lógico. Mantiene la creación, el ciclo de vida, las colisiones y el consumo aleatorio originales. En llvmpipe, los límites de 30 y 60 con el render original dieron medianas de 188 y 200 cuadriláteros. Con el prototipo dieron 189 y 193. El p95 GPU del recorrido con límite de 60 pasó de 29,93 a 28,69 ms en una sola comparación. Los límites configurados indican el máximo y las pasadas no sostuvieron 60 FPS.

En Mali-G31, cuatro pasadas independientes con límite de 60 redujeron la mediana de 236–248 a 191–192 cuadriláteros, sin una mejora visible en la cadencia de los recorridos. El estado del tráfico y el daño cambiaron entre pasadas. Al alternar dentro de una misma partida, la mediana emparejada del coste GPU mejoró 0,42 ms en 13 bloques. El p95 GPU pasó de 33,55 a 32,21 ms y la mediana de cuadriláteros de 226 a 191. Se conserva la lluvia original en la RC.

Se descartó el recorte geométrico de los bordes negros de la lluvia aditiva. En llvmpipe, un recorte de cinco texeles a cada lado, con las UV correspondientes, dejó 38 bytes RGB distintos de 1 228 800 bytes totales en una prueba de 132 cuadriláteros. Cada diferencia RGB fue de un nivel. Con destino inicialmente translúcido también cambiaron 24 357 bytes de alfa. La ruta de juego puede escribir alfa parcial en el horizonte y el shader de gotas de pantalla multiplica por el RGBA de la escena copiada, de modo que el alfa puede afectar a la mezcla visible. Las futuras comparaciones de lluvia deben preservar el alfa además del RGB y probar las gotas de pantalla activas.

El prototipo que registra la cobertura de alfa por mosaicos pasó la prueba aislada de 132 cuadriláteros byte a byte. En la conducción lluviosa de Portland en llvmpipe, su mediana emparejada de tiempo GPU empeoró 0,61 ms en diez bloques, con p95 de 29,51 a 29,41 ms y mediana de 197 gotas por cuadro en ambos modos. Otras tres variantes que separan alfa y color también empeoraron la mediana emparejada, entre 0,85 y 1,26 ms. Son resultados de PC y estas variantes siguen fuera de la RC.

Otra variante omitió únicamente el muestreo en las celdas negras y conservó la escritura de alfa de cada sprite. Con 132 cuadriláteros dio RGBA idéntico en la prueba aislada de PC. En Mali-G31 se verificó el SHA del diccionario de partículas y que el shader alternativo procesara todos los vértices de lluvia 2D en sus cuadros. La mediana del coste GPU aumentó 1,37 ms en doce bloques emparejados y el p95 pasó de 32,07 a 34,41 ms. La variante sigue fuera de la RC.



`launch-vulkan.sh` se prepara como `Grand Theft Auto 3.sh` en Ports, con `re3` y los shaders en `ports/gta3` y los datos en `ports-datos/gta3`. El arranque nativo selecciona el límite de 60; para medir la comparación con trazas se puede seleccionar `RE3_TEST_CAP=30`. En equipos con `drm-refresh`, el lanzador guarda y restaura el modo incluso si falla el proceso del juego. La ruta de arranque desde Ports y la restauración deben verificarse en la consola antes de distribuirla.

La instalación en español usa el texto de los datos base mediante `[General] Language=4`. En las opciones del mando, el tipo de botones elige los iconos de PlayStation, Xbox o Nintendo. PlayStation es la selección inicial. Las asignaciones físicas se ajustan en la configuración de controles. El motor guarda la selección en `[Controller] ButtonStyle` y admite los perfiles previos con `Type`.

El Gestor de mods carga carpetas de datos sueltos a partir de `modloader/<nombre>` dentro de los datos del juego. Respeta la selección en el siguiente arranque. Cada combinación activa tiene su propio `re3.ini` y carpeta de partidas. El juego abre una vista temporal de los datos, con las cachés modificables copiadas a esa vista. El gestor acepta los archivos IMG cuando incluyen su DIR correspondiente. Los complementos nativos de Windows requieren su entorno original. Para la entrada de Ports, instalar `launch-mod-manager.sh` como `GTA III - Gestor de mods.sh` y `mod_manager.py` y `mod_manager.gptk` junto al motor.

| Área | Comprobación en el ejecutable de juego |
| --- | --- |
| Recursos y streaming | Cargar Portland desde una partida, cruzar límites de streaming, volver a la zona inicial y repetir. Revisar reutilización de texturas, picos de subida, memoria y liberación segura. |
| Render de juego | Comparar terreno, edificios, vehículos con reflejos, peatones animados, transparencias, clima nocturno, HUD, menús y transiciones. Incluir cambios de cámara y de estado durante el recorrido. |
| Ritmo e interacción | Comparar posición, velocidad, colisiones, cámara y eventos de misión con entrada y estado inicial equivalentes a 30 y 60. Comprobar radio, efectos, mando y recuperación de la partida. |
| Cadencia en hardware | Medir arranque y juego por separado a 640 × 480 y 59,94 Hz. En cada recorrido registrar p95, p99, peor cuadro y cadencia de presentación, junto con CPU, GPU, streaming y esperas de cola. Restaurar el modo previo al terminar. |

La traza de motor v3 registra el instante de retorno de la presentación. `summarize_core.py` informa esa cadencia por separado de la duración de cada llamada y de los pasos de simulación. Para verificar cuadros mostrados en pantalla, cotejarla con el backend, el modo activo y la evidencia de presentación del dispositivo.

La traza v4 añade los subpasos planificados, las comprobaciones ejecutadas y las restauraciones de posición del vehículo del jugador. El informe del recorrido usa estos contadores para distinguir un impacto de los cuadros en los que el motor decidió retroceder el movimiento.

Una pareja v4 sin generación ambiental dio 499 comprobaciones y 5 restauraciones al limitar a 30, frente a 443 y 127 al limitar a 60. El máximo de subpasos por cuadro fue 7 y 3. En la segunda pasada, las restauraciones se repitieron del segundo 2 al 6 y ninguna de esas muestras tuvo menos comprobaciones que subpasos planificados. La segunda pasada alcanzó 44,08 presentaciones/s en llvmpipe. El siguiente contraste debe identificar los contactos que sostienen la restauración al final del paso, y repetir la prueba en el hardware objetivo.

La traza v5 distingue restauraciones anteriores al último subpaso y registra el tipo e índice de modelo de la última entidad bloqueante de cada cuadro. El informe cuenta cuadros por entidad. Los tipos de `CEntity` son edificio (1), vehículo (2), peatón (3), objeto (4) y entidad de sustitución (5).

En la pareja v5 sin tráfico ambiental, el bloqueador del vehículo fue geometría estática del puente. El modelo 1202 dominó ambas pasadas y el 1206 apareció en 30 cuadros con el límite alto. Hubo 20 y 38 restauraciones tempranas con límites de 30 y 60, respectivamente. El informe conjunto alineó 201 y 180 muestras válidas de GPU en los dos recorridos, con p95 de 28,93 y 42,47 ms en llvmpipe. OpenAL no registró cortes de cola en esos recorridos con salida de audio nula. La segunda pasada no alcanzó 60 FPS efectivos y la salida audible queda pendiente de verificar en consola.

## Auditoría del reloj de juego

| Contrato | Ruta observada | Prueba a igualdad de tiempo e input |
| --- | --- | --- |
| Cadencia | `RsGlobal.maxFPS = 30` en el checkout. El bucle de SDL2 y el de GLFW consultan el límite antes de llamar a Idle. En `CTimer::Update`, el acumulador de cuadros lógicos de 30 Hz coexiste con el delta real que usa el bucle. | Medir el ELF original en el hardware. Contar procesamiento autoritativo, swap y refrescos como magnitudes distintas. |
| Vehículos y colisiones | `CAutomobile::ProcessControl` usa delta en freno, ruedas y amortiguación. `CPhysical::ProcessCollision` deriva subpasos del desplazamiento y modifica temporalmente el delta. | Comparar posición, velocidad, contactos y daño con una secuencia de acelerar, frenar, girar y colisionar. |
| Tráfico | Con el límite alto, los intentos de generar tráfico, la revisión de vehículos estacionados y sus contadores de arranque siguen el reloj lógico de 30 Hz. La activación de emergencias sigue su reloj en milisegundos. | Comparar densidad y tiempo hasta la aparición de tráfico con las mismas condiciones iniciales y medir los picos asociados. |
| Cámara y animación | `CGame::Process` actualiza cámara y mundo en cada paso. Cámara y poses tienen estado acumulado. | Comparar controles de cámara, continuidad y eventos de animación. |
| Relojes y misiones | `CGame::Process` ejecuta scripts, reloj y estado del mundo. `CRunningScript::Process` consume el delta en ms para los temporizadores de script. | Comparar tiempos, transiciones de objetivos y reanudación de partida. |
| Audio | `DMAudio.Service` corre en Idle. Partes de `AudioManager` consultan el reloj lógico y otras aplican el delta al volumen. Con el límite alto, las consultas de oclusión e interpolación de la cámara usan el reloj lógico. | Comparar duración y ritmo de radio, secuencias y efectos. Medir cola de audio, cortes y underruns. |
| Mando | `CPad::UpdatePads` corre al inicio del procesamiento. El lanzador configura SDL y GPTOKEYB. | Verificar entrada efectiva, flancos, ambos sticks, menús, conducción y pausa. |

Primero reunir referencia física y medir el coste de la sonda. Si surgen huecos en juego, medir lógica, lista de render, draw, streaming, espera de cola y GPU. Evaluar precarga con los shaders observados y comparar Vulkan con el backend del paquete sólo con paridad de imagen y respaldo funcional. Las distribuciones de cadencia y los tirones de LosSantosx sirven como referencia en hardware comparable con la escena de cada juego identificada.

## Arranque verificado en PC

Con los datos del usuario y el overlay del paquete en una copia de trabajo, el build x86-64 original lanzó `SIGFPE` en `cMusicManager::Initialise` al calcular una posición de pista con duración cero. Con la corrección entró al menú y cerró normalmente. El audio de estas pruebas llevó salida nula de OpenAL.

Al comenzar una partida faltaba `splash1.txd` y el cargador lo abría de nuevo en un bucle. La ruta de pantallas de carga intenta abrir el archivo una vez y, si falta, mantiene la imagen precargada. También se observó un bloqueo en `CdStreamSync` después de un cierre abrupto y con semáforos nombrados de la prueba anterior. El build de Linux usa los semáforos privados que ya tenía el port para Switch.

Con los tres ajustes, la prueba automatizada por SDL alcanzó `GS_PLAYING_GAME`, inició la secuencia de apertura y salió normalmente en WSL con SDL2 y GLES por software. La sonda registró 1.327 swaps durante todo el arranque, menú y secuencia, sin pérdida de muestras. Los dos hooks de la sonda también se probaron en AArch64 con QEMU y el sysroot de PortMaster. Quedan pendientes el recorrido jugable, la referencia del paquete en la R36H y el contraste a 30/60 con audio físico, mando y progreso.

## Comparación de cadencia en el build Linux

`RE3_FRAME_TRACE` escribe una traza de `Idle` al cerrar normalmente. Registra procesamiento de juego, audio, preparación y dibujo, retorno de presentación, reloj del juego, controles, misión, pose del jugador y posición de la cámara. Los tiempos absolutos de `CLOCK_MONOTONIC` se pueden alinear con la sonda externa de swap. `RE3_TEST_CAP=60` cambia el tope sólo en una ejecución con esta traza habilitada y limitador activo. Usar el mismo perfil inicial, opciones y entrada en ambas pasadas.

La traza v2 también registra el tiempo de `CStreaming::Update`, las esperas del hilo principal en `CdStreamSync` y los modelos que siguen pendientes al acabar la actualización. Parte de las esperas puede estar incluida en el tiempo de actualización. La preparación de la lista de render y `RenderScene` tienen tiempos separados del render total, que incluye otras fases. El analizador sigue leyendo trazas anteriores.

```sh
cc -shared -fPIC -O2 -Wall -Wextra -Werror tools/r36h/portland_start.c \
  -o /tmp/re3-portland-start.so -ldl -lSDL2
python3 tools/r36h/summarize_core.py /ruta/privada/core.csv --duration 10 --after-control
```

El controlador de diagnóstico de PC se añade al final de `LD_PRELOAD` tras la sonda de swap. Inicia una partida nueva y recorre a pie el punto de control inicial de Portland con una secuencia SDL2. Las marcas de envío quedan en stderr. Comprobar que ambas pasadas alcanzaron control efectivo y comparar posición, rumbo, cámara y misión antes de atribuir diferencias al cap. Esta prueba usa perfiles nuevos y un renderizador por software en WSL. La confirmación del mando físico, el ritmo de audio y el backend Mali requiere consola.

La ventana de diez segundos se alineó al primer cuadro con control del jugador. Ambas pasadas de la candidata partieron de la misma posición, rumbo, cámara y estado de misión. Los puntos finales quedaron a 0,215 m entre sí. El tramo es a pie y conserva variación de cadencia e instantes de entrada.

| Tope solicitado | Swaps/s | p95 / p99 / peor intervalo | Pasos de juego / contador lógico | Avance del reloj / suma del nuevo paso de misión |
| --- | ---: | --- | --- | --- |
| 30 | 29,51 | 36,60 / 39,33 / 40,84 ms | 294 / 300 | 9.997 / 9.997 ms |
| 60 | 50,68 | 25,21 / 29,93 / 44,48 ms | 505 / 299 | 9.974 / 9.974 ms |

En la pasada de referencia anterior a la corrección, con tope de 60, el juego avanzó 10.051 ms y sumar los pasos truncados por cuadro dio aproximadamente 9.801 ms. Los temporizadores de los scripts, el reloj visible de misión y el contador de vuelco de misión consumen ahora el avance entero del reloj del juego. El motor conserva la fracción entre cuadros y captura el avance antes de que una carga pueda llamar a `CTimer::Stop`. Las rutas de reproducción y grabación de persecución conservan su paso anterior. El tope de 60 sigue siendo diagnóstico.

## Perfil de OpenGL ES en Portland

`gl_trace.c` captura renderer y versión, draw calls, copias del color y compilaciones y enlaces de programas. La sonda se probó en AArch64 con los dos métodos de resolución de símbolos del paquete, SDL2 y GLFW. El SHA-256 de la sonda ARM64 de esta tanda es `2b0af2f94baa674cd7ecaf5fd93d845ab1b64b401d056b103a3c6f04ac54fd45`. Los tiempos miden el hilo que hizo la llamada y pueden incluir esperas del driver.

```sh
cc -shared -fPIC -O2 -Wall -Wextra -Werror tools/r36h/gl_trace.c -o /tmp/re3-gl-trace.so -ldl
python3 tools/r36h/summarize_gl.py /ruta/privada/gl.csv --core /ruta/privada/core.csv
```

Poner la sonda GL en `LD_PRELOAD` después de la sonda de swap y antes del controlador de entrada. Aplicar `RE3_GL_TRACE` sólo al juego y usar una ruta de salida nueva. El analizador alinea ambas trazas al tramo con control.

Para una pasada aparte, `RE3_GPU_TRACE` activa `gpu_trace.so` bajo SDL2 cuando el contexto admite `GL_EXT_disjoint_timer_query`. Cada muestra mide el intervalo GPU entre comandos alrededor del cuadro usando `GL_TIME_ELAPSED_EXT`. La sonda comprueba si el resultado está disponible y lo descarta si el reloj GPU cambió. Puede dejar muestras por recoger al cerrar. El intervalo incluye trabajo y esperas en la GPU y sigue siendo distinto del tiempo del hilo que llama a swap.

SDL2, OpenGL ES 3.2 por llvmpipe y tope diagnóstico de 60. Antes del primer swap hubo 40 compilaciones y 20 enlaces en cada pasada. Las llamadas de compilación, enlace y consulta de estado sumaron entre 65 y 85 ms. La ventana jugable registró unas 602 llamadas de dibujo por cuadro y cero llamadas de compilación o enlace. La actividad interna del driver se mide por separado.

| Orden de corrida | Swaps/s | p95 / p99 / peor intervalo | Copias de escena por cuadro |
| --- | ---: | --- | ---: |
| Base 1 | 56,88 | 18,93 / 20,23 / 84,23 ms | 1 |
| Candidata 1 | 51,39 | 24,57 / 28,72 / 92,44 ms | 0 |
| Candidata 2 | 57,41 | 18,48 / 19,69 / 87,31 ms | 0 |
| Base 2 | 55,37 | 19,71 / 24,76 / 83,44 ms | 1 |

La candidata `91b48539` nació en la rama local `codex/r36h-droplet-copy`. Omite la copia cuando el efecto de gotas carece de geometría. Una prueba con una gota introducida en el build de diagnóstico registró una copia en los 77 cuadros con gota y cero en los 552 cuadros secos. La base hizo una copia en ambos periodos. En llvmpipe, buena parte del tiempo de la llamada de copia reapareció al hacer swap y la cadencia dio resultados mixtos. El cambio se incorporó después a la rama de trabajo en `d2a94754`, tras las pasadas de Mali.

## Build ARM64 para prueba local

El script usa Clang 20, los encabezados y el runtime C++ de GCC 9 del sysroot de PortMaster, y dependencias de Ubuntu Focal extraídas en un directorio separado. El manifiesto `focal-deps.sha256` fija los archivos de OpenAL, mpg123 y GLFW mediante los índices ARM64 del archivo firmado. [Índice firmado de Ubuntu Focal](https://ports.ubuntu.com/ubuntu-ports/dists/focal/InRelease)

```sh
sysroot=/opt/pm-sysroot
stage=$(mktemp -d)
overlay="$stage/overlay"
while read -r sha file; do
  deb="$stage/${file##*/}"
  curl --fail --location "https://ports.ubuntu.com/ubuntu-ports/$file" -o "$deb" || exit 1
  printf '%s  %s\n' "$sha" "$deb" | sha256sum --check - || exit 1
  dpkg-deb -x "$deb" "$overlay" || exit 1
done < tools/r36h/focal-deps.sha256
CMAKE_BUILD_PARALLEL_LEVEL=7 bash tools/r36h/build-arm64.sh "$sysroot" "$overlay" "$stage/sdl2" sdl2
CMAKE_BUILD_PARALLEL_LEVEL=7 bash tools/r36h/build-arm64.sh "$sysroot" "$overlay" "$stage/glfw" glfw
```

Los dos builds producen `src/re3` en sus respectivos directorios de salida. La variante SDL2/GLES corresponde a la ruta `re3` del lanzador. La variante GLFW/OpenGL de escritorio corresponde a `re3_gl`. El script imprime el SHA-256 de salida y deja el sysroot base y el submódulo intactos. Aplica el ajuste de librw sobre una copia dentro del directorio de compilación. En la ruta de escritorio, la declaración de shaders coincide con el contexto de OpenGL 3.3. Con SDL2 se verifica la creación del contexto antes de elegir un perfil y se continúa la lista de perfiles si el primero falla.

`RE3_ARM64_VAOS=1` permite comparar la ruta VAO existente de librw en el build SDL2. Esa variante exige ES 3.0 o superior y corrige la vinculación de los vértices 3D inmediatos y la destrucción de VAO. Con QEMU y llvmpipe arrancó con ES 3.1, registró 18 swaps y cerró normalmente. El perfil habitual sigue disponible para la comparación.

`RE3_ARM64_THINLTO=1` permite comparar ThinLTO con Clang y lld en el mismo sysroot. La variante de gotas compiló con esta opción y completó la prueba de 18 swaps en QEMU. El build SDL2 también admite `RE3_R36H_PANEL_60=1` directamente dentro de su selección KMSDRM, con la ruta de pantalla completa habitual disponible si el modo de 60 no coincide. El build con esta selección integrada completó la misma prueba de arranque en QEMU con un entorno X11.

`RE3_ARM64_PGO=generate` produce un binario instrumentado. Guardar el perfil con `LLVM_PROFILE_FILE` fuera del perfil temporal de juego y combinar los registros de ejecución con `llvm-profdata-20 merge`. Para compilar con ese perfil, pasar la ruta `.profdata` en `RE3_ARM64_PGO`. El arranque emulado confirmó que la instrumentación escribe un perfil IR válido. El perfil para comparar rendimiento se debe recoger en recorridos representativos de la consola.

En Portland se recogió un perfil IR sobre la R36H con Vulkan y se comparó la misma revisión ARM64 `46e990e8` con ThinLTO solo y con ThinLTO más PGO. En sol se midieron 56,86 y 58,29 FPS, con p95 de 21,60 y 18,97 ms. Los recorridos tuvieron distinta distancia y daño, de modo que la diferencia no se atribuye sólo a PGO. Con lluvia recorrieron 132,61 y 131,27 unidades, con 37,93 y 38,21 FPS, p95 de 35,07 y 34,42 ms, y p99 de 41,80 y 38,99 ms. Se necesita repetir en rutas equivalentes antes de adoptar el perfil.


La opción de una muestra del juego significa MSAA desactivado. SDL2 solicita cero muestras y cero búferes de MSAA para ese caso. Así se corrigió el fallo al elegir una configuración EGL en la prueba de arranque. GLFW conserva la ruta de teclado X11 cuando su biblioteca la proporciona. Las variantes se prueban con el cargador ARM64 de Focal bajo QEMU y Xvfb. Esta comprobación cubre el arranque, 18 swaps y salida, con audio nulo. La carga, la cadencia, el mando y el audio del dispositivo deben medirse en la R36H.

## Recorrido de conducción

La variable `RE3_PORTLAND_DRIVE=1` selecciona la ruta de conducción en `portland_start.c`. El conductor entra al auto de la primera misión y usa acelerador, dirección y freno. El analizador empieza con el primer acelerón desde un vehículo casi detenido, exige control continuo y comprueba que se ejercieron los tres mandos. Con `--require-impact` comprueba impulso registrado y pérdida de salud del vehículo.

```sh
python3 tools/r36h/summarize_drive.py /ruta/privada/core.csv --duration 7 --require-impact
```

Para contrastar dos pasadas, añadir `--against /ruta/privada/otra-traza.csv`. El informe coteja todas las transiciones de aceleración, giro y freno, y contrasta posición, cámara y velocidad con puntos alineados por reloj de juego. Revisar el desfase de las entradas y el estado inicial antes de atribuir las diferencias al límite de cuadros.

El recorrido Vulkan toma el reloj del juego al detectar que el jugador ocupa el auto. A partir de ahí, las teclas de conducción se programan con ese reloj aunque la cola de presentación tarde más en devolver un cuadro.

Para aislar la conducción, iniciar el perfil con `RE3_TEST_NO_TRAFFIC=1` y `RE3_FRAME_TRACE` activo. Se omiten la generación ambiental de vehículos, peatones y bloqueos policiales para reducir la variación de contactos. El mundo, el guion de misión y sus entidades siguen procesándose. Las medidas de rendimiento de la ruta abierta siguen usando la generación habitual.

Con la generación ambiental desactivada, ambas pasadas con el modelo 111 completaron el recorrido de siete segundos y una colisión con daño mientras seguía activa la misión inicial. La distancia entre las posiciones fue de 0,28 unidades a 1,9 s, justo antes del primer impacto, y de 19,31 al final. El primer impacto ocurrió a 2.044 y 2.061 ms. La segunda pasada alcanzó 47,25 presentaciones/s en llvmpipe. El tramo previo al impacto y la divergencia posterior sirven para localizar qué contactos y subpasos hay que contrastar a 60 efectivos.

Con el mismo binario x86-64, SDL/X11 y llvmpipe LLVM 15, ambas pasadas Vulkan en Portland completaron siete segundos al volante del modelo 111, con aceleración, giro, freno y colisión con daño. El límite de 30 dio 29,38 retornos/s, p95 de 36,64 ms y p99 de 38,64 ms. El límite de 60 dio 51,36 retornos/s, p95 de 22,74 ms y p99 de 24,69 ms. Ambos ejecutables cerraron normalmente. Al alinear por tiempo de juego, las transiciones coincidieron en valores y orden, con desfase de hasta 44 ms. La separación inicial de 0,04 unidades de motor creció a 6,31 al final, y la de cámara a 18,38. Queda por separar el efecto de las entradas y del tráfico de las diferencias en la integración física. Son medidas de PC, pendientes de repetir en Mali.

Con el guion actualizado al reloj del juego, otras dos pasadas completaron la misma secuencia y cerraron normalmente. El primer impacto ocurrió a 2.025 y 2.012 ms de juego. El desfase máximo de entradas fue de 34 ms, con diferencias finales de 5,23 unidades de motor en posición y 5,16 en cámara. El límite de 60 sólo alcanzó 31,97 retornos/s en esa pasada de llvmpipe, frente a 27,81 al limitar a 30. El equipo ejecutaba otros emuladores en paralelo. La comparación verifica el guion a igual tiempo de juego y deja pendiente una pasada efectiva a 60.

Al repetir el límite de 30 con el mismo binario, la separación inicial fue de 0,03 unidades y el primer impacto se desplazó 16 ms. La separación final subió a 18,80 unidades pese a un desfase máximo de entrada de 21 ms. El recorrido abierto necesita fijar el estado del tráfico y los contactos antes de atribuir la divergencia al límite de cuadros.

Una prueba aislada en PC fijó el estado inicial del Kuruma, el asfalto, el tráfico y las entradas por tick lógico. Se compararon pasos exactos de 1/30 y 1/60 s en 181 puntos comunes. Las dos repeticiones por configuración coincidieron byte por byte. Durante seis segundos en pista libre, la separación máxima fue de 0,21 unidades y ambos coches conservaron la salud. Con un muro fijo, el primer contacto apareció en la misma muestra de 1.867 ms. La separación final fue de 1,02 unidades y el coche a 60 Hz perdió 10,10 puntos adicionales de salud. El efecto del paso en ese contacto requiere seguimiento antes de dar por validada la física a 60.

La ampliación a cinco choques con Kuruma, Taxi y Mule conservó el primer contacto en el mismo intervalo lógico a 30 y 60. El daño a 60 varió desde 12,27 puntos menos hasta 38,07 puntos más. Una réplica a 60 produjo trazas idénticas byte por byte. La variación de signo entre vehículos y ángulos deja pendiente una corrección del cálculo de contactos.

El cotejo de la rama GTA III de Framerate Vigilante encontró que `CVehicle::ProcessWheelRotation` y `CVehicle::ProcessWheel` ya escalan el giro y la desaceleración al soltar el acelerador. Se adaptó el umbral de 150 ms de la sirena para que dependa del tiempo de juego. Un coche policial procesó de forma equivalente toques, pulsaciones sostenidas y cambios de vehículo a 30 Hz, 60 Hz y con intervalos irregulares. El contacto secundario con el muro sigue pendiente de resolver. [Código de Framerate Vigilante para GTA III](https://github.com/GTAmodding/FramerateVigilante/blob/5f8191f7308e1d7623768b396f867a8a2cccf27d/FramerateVigilante/FramerateVigilante.cpp)

De SilentPatch III se adaptó la detención de la voz de misión cuando el guion la cancela. El puerto también descarta la voz policial de esa misión cuando está en cola. Una prueba local cubrió la cancelación de voz normal y policial. [Código de SilentPatch III](https://github.com/CookiePLMonster/SilentPatch/blob/74976544adc196fa664831ddc59778e684cf6af0/SilentPatchIII/SilentPatchIII.cpp#L4475)

En WSL con llvmpipe, el recorrido a 640 × 480 dio 29,18 y 29,68 pasos de juego/s al solicitar 30 y 60. El mismo auto, modelo 111, empezó a 4 mm entre las dos posiciones registradas. Ambas pasadas recibieron un impacto con daño y mantuvieron activa la misión. A 320 × 240 se midieron 29,43–29,47 pasos/s con tope de 30 y 42,26–52,79 al solicitar 60. El daño varió también entre pasadas al mismo tope. Estos datos comprueban el recorrido y sus señales de control y colisión. El estado completo de tráfico y la equivalencia de físicas a 60 siguen abiertos.

Con rasterizado desactivado en el diagnóstico de llvmpipe a 320 × 240, el umbral entero de 60 dejó un paso mínimo de 17,001 ms. Con el reloj de precisión completa, dos pasadas dieron 16,668 ms de mínimo. El cambio habilitó pasos menores de 17 ms, con cadencias de 49,56–55,03 pasos/s frente a 47,72–54,18 con el umbral entero. El límite habitual de 30 conserva su reloj anterior. Esta prueba verifica la cuantización del limitador en PC. La cadencia real del panel y la equivalencia de la simulación requieren medir la consola.

## Ejecutar la referencia con perfil aislado

`run-reference.sh` toma un árbol de juego con el overlay de PortMaster aplicado, un directorio de sondas ARM64 y un directorio nuevo de resultados. Ejecuta el ELF suministrado y copia su INI a un perfil temporal. Los datos grandes se leen mediante enlaces del sistema de archivos temporal de Linux. Se crean carpetas de partidas, MP3 y cachés propias del perfil.

El perfil copia las cachés que el juego puede reescribir, incluido el par `models/txd.img` y `models/txd.dir` cuando viene con los datos. En la consola, apuntar `TMPDIR` a un directorio Linux con espacio para ese par. `RE3_DIAGNOSTIC_BINARY` permite probar un ELF comprobado bajo el mismo perfil y conservar el hash del ejecutable activo en la traza.

Para probar una compilación con arranque jugable en Vulkan, ejecutar el perfil con `RE3_REFERENCE_VULKAN=1`, `RE3_DIAGNOSTIC_BINARY` apuntando al ELF y `RE3_VK_SHADER_DIR` a sus shaders compilados. `RE3_REFERENCE_ROUTE=drive` conserva el guion de conducción mediante eventos SDL. El perfil comprueba la línea de Vulkan directo en `game.log` y guarda la traza de motor `core.csv`.

En PC, `RE3_VK_SDL_SURFACE=1` permite ejecutar el mismo perfil bajo X11. El informe exige la línea de Vulkan sobre la superficie SDL. La ruta Vulkan empieza al entrar al menú. Al emular ARM64, `RE3_REFERENCE_TIMEOUT=110s` da más tiempo a la carga y al cierre del perfil. Esta modalidad sirve para verificar el arranque, los recursos y el recorrido antes de medir el panel físico.

Para comparar la precarga de pipelines, ejecutar dos pasadas con `RE3_VK_WORLD_PIPELINES=/ruta/privada/pipelines.txt`. La primera debe empezar con un archivo ausente y terminar normalmente para registrar los estados usados. Reutilizar ese archivo y el mismo ejecutable en la segunda. Conservar por separado el tiempo de arranque y la cadencia durante el recorrido.

`RE3_VK_GPU_TRACE` escribe una traza separada de la cola Vulkan. `summarize_vk.py gpu.csv --core core.csv --duration 7` informa tiempos de arranque, de juego y del recorrido, con espera de valla, adquisición, envío y presentación por separado. El intervalo de GPU mide el trabajo enviado y puede incluir una dependencia de adquisición del swapchain.

En una pasada soleada por Portland, la mediana de adquisición fue 0,014 ms en 241 cuadros por debajo de 18 ms y 6,60 ms en 29 cuadros de 22 ms o más. La mediana GPU fue 12,89 y 13,17 ms, respectivamente. Los cuatro intervalos más largos coincidieron con ráfagas de streaming de 9,18 a 10,53 ms. En otras cuatro pasadas con el motor instalado, pedir una imagen más no cambió la capacidad real del swapchain. La superficie DRM de Mali anunció de dos a tres imágenes y usó tres en ambas configuraciones.

Un prototipo repartió las conversiones de recursos entre cuadros con un presupuesto flexible de 3 ms que se comprueba entre archivos. En dos pares de recorridos de Portland en Mali, el p95 de cuadro varió en +0,15 y −5,11 ms, mientras que el p99 de streaming empeoró 2,35 y 0,13 ms. Las pasadas variaron en distancia y en los datos subidos. La variante experimental no se incluyó en la RC.

`RE3_OPENAL_STREAM_TRACE` registra los estados y la cola de radio y audio de misión. Añadir `--audio audio.csv` al informe cuenta las interrupciones confirmadas de cada canal de streaming en la sesión y, con `--core`, en el recorrido. Las pausas, búsquedas y finales de archivo se informan por separado. El hueco medido corresponde a la observación del motor. La salida audible y los archivos de voz requieren una verificación propia.

El lanzador de Ports conserva localmente el perfil de variantes en `ports/gta3/vulkan-pipelines.txt`. La primera sesión registra las variantes observadas y la siguiente intenta precargarlas. El archivo se genera en cada equipo y queda fuera del paquete.

La prueba en llvmpipe registró 11 variantes en la primera pasada y confirmó la precarga de las 11 en la segunda. Ambas pasadas cerraron normalmente. El peor intervalo entre los primeros 20 cuadros del motor fue 111,45 ms y 116,78 ms, respectivamente. Queda por comprobar el efecto en Mali con repeticiones comparables.

```sh
RE3_REFERENCE_ROUTE=drive sh tools/r36h/run-reference.sh \
  /roms/ports-datos/gta3-referencia /ruta/sondas /tmp/gta3-base-01
```

Ejecutar desde el turno de medición de USBdiag, con el entorno de vídeo, audio y mando que corresponda al lanzador. El script conserva la selección de binario por `glxinfo`; la entrada automatizada requiere el resultado SDL2. Guarda los hashes de entrada, las trazas GL y de swap, el log del juego y dos lecturas del estado DRM si el sistema las expone. Usar la corrida de apertura para comprobar el tramo alcanzado antes de comparar tasas. Para reproducir condiciones de caché, conservar el mismo criterio de perfil y fase en ambas variantes.

En una pasada de inspección, `RE3_REFERENCE_CAPTURE=1` guarda `route.ppm` justo antes de presentar el primer cuadro a partir de los 24 s. La imagen de hasta 320 × 240 cabe en una recuperación por serie. Sirve para comprobar qué escena alcanzó el paquete original, cuyo binario carece de la traza interna de juego. El archivo `backend.txt` identifica las pasadas con captura. Para medir cadencia se repite el recorrido con la captura desactivada, ya que leer el framebuffer introduce una espera.

Después de comprobar la escena, `--drive-log` deriva la ventana entre el primer acelerón y la liberación del freno a partir de sus marcas monotónicas en `game.log`. Usar el refresco que quedó registrado durante la ejecución.

```sh
python3 tools/r36h/summarize_swap.py /ruta/privada/swap.csv \
  --drive-log /ruta/privada/game.log --refresh-hz 59.936
```

## Primer arranque del paquete en R36H

El kernel aarch64 `5.10.252-arkos4clone` respondió por USBdiag. La copia aislada en `/roms/ports-datos/gta3-referencia` pasó 393 comprobaciones SHA-256 y se actualizó su espejo local. El port seleccionó `re3` (SDL2). DRM registró 640 × 480, reloj de píxel de 29 MHz y totales de 732 × 512, equivalentes a 77,38 Hz.

El ELF original y el INI coincidían con los del paquete. El ensayo de apertura agotó 65 s en bucle al solicitar `splash1.txd`, ausente de los insumos. El corte ocurrió antes del punto de control. El arranque identifica el backend elegido y el modo del panel, pero queda pendiente una referencia jugable. La adaptación de `07ee9dda` conserva el último splash disponible cuando falta una textura y permite probar la partida con los datos existentes.

La adaptación `474e73f6` abrió una partida y cerró con normalidad usando SDL2, Mali-G31 y OpenGL ES 3.2. Dos pasadas sin captura pidieron 30 y 60 sobre el mismo modo de 77,38 Hz. En el tramo asociado a las marcas de entrada ambas devolvieron 27,43 swaps/s. El p95 fue 40,73 y 40,66 ms, el p99 fue 59,39 y 59,80 ms y los peores intervalos fueron 64,39 y 64,03 ms. El intento de seleccionar el modo de 59,94 Hz desde USBdiag dejó activo el modo anterior.

El control del jugador se habilitó entre 19,53 y 19,76 s desde el primer swap, después del intento de entrar al coche programado en 17,8 s. Ambas pasadas caminaron. El tramo a pie mostró medianas de 19,4–19,5 ms de render y 15,9–16,0 ms en presentación, frente a 1,4 ms de lógica y 0,18 ms de servicio de audio. En siete segundos de juego hubo una copia de escena por cuadro, unas 603–605 llamadas de dibujo por cuadro y cero compilaciones o enlaces. Antes del primer swap, las llamadas de compilación y enlace sumaron unos 5,2 s. `RE3_PORTLAND_PLAY_DELAY_MS=3000` desplaza la entrada jugable y su captura sin cambiar la secuencia de menú, para repetir la maniobra de conducción en la consola.

Con ese retraso, las dos pasadas entraron al modelo 111 y partieron casi paradas a 3,4 cm entre sí. Se registraron acelerador, giro, freno e impactos con daño en ambas. El golpe inicial ocurrió a 2.025 y 2.028 ms de reloj de juego. El reloj de misión acumuló los mismos 6.985 y 6.983 ms que el reloj de juego en sus respectivas ventanas. Las posiciones finales quedaron a unos 15 m entre sí y las tasas autoritativas fueron de 22,06 y 23,17 pasos/s. La pasada con tope de 60 registró 22,69 swaps/s, p95 de 58,35 ms, p99 de 71,10 ms y peor intervalo de 74,68 ms en la ventana de las marcas de entrada. Estas tasas todavía impiden verificar físicas a 60.

En ventanas comparables de siete segundos de reloj de juego desde el inicio de la maniobra, la sonda registró estos retornos de presentación:

| Tope | Swaps/s | p95 | p99 | Peor intervalo |
| --- | ---: | ---: | ---: | ---: |
| 30 | 22,04 | 64,41 ms | 92,55 ms | 100,68 ms |
| 60 | 23,15 | 49,26 ms | 71,10 ms | 74,68 ms |

Con tope de 60, las medianas estuvieron en 22,67 ms para preparar y dibujar la escena, 17,76 ms en presentación, 1,87 ms en lógica y 0,20 ms en servicio de audio. El p99 de lógica alcanzó 28,41 ms durante la conducción. La traza GL registró unas 663 llamadas de dibujo por cuadro y una copia de escena por cuadro. Estos tiempos del hilo incluyen esperas del driver.

La variante de gotas de `91b48539`, aplicada sobre `474e73f6`, redujo las copias de escena de una por cuadro a cero durante una maniobra seca. Registró 26,06 swaps/s, p95 de 44,31 ms, p99 de 63,74 ms y peor intervalo de 67,29 ms. Las dos pasadas de control inmediatamente anterior y posterior dieron 23,25 y 23,18 swaps/s. La mediana de presentación fue de 13,27 ms frente a 17,37 y 20,06 ms. Los recuentos de dibujo y los contactos con tráfico variaron entre pasadas. Queda pendiente repetir la mejora y confirmar la imagen bajo lluvia en Mali.

KMS anuncia dos modos DSI de 640 × 480 a 77,377903 y 59,935683 Hz con el mismo reloj de 29 MHz. Una prueba mínima SDL2/KMSDRM obtuvo intervalo 1 de `SDL_GL_GetSwapInterval` después de que `SDL_GL_SetSwapInterval(0)` devolviera éxito. El ICD dedicado enumeró Mali-G31 con Vulkan 1.3.303. Forzar Zink por variables de entorno aún devolvió el renderer nativo ARM OpenGL ES 3.2, por lo que esa ejecución sigue siendo una prueba GLES.

Con el archivo de estado de `drm-refresh`, el panel cambió al modo listado de 59,936 Hz antes de cada arranque y volvió a 77,378 Hz al terminar. SDL eligió 77,378 Hz durante ambas pasadas. En ese modo efectivo, el control registró 22,14 swaps/s y la variante VAO 23,61. Sus medianas de render fueron 23,18 y 21,10 ms. El p99 de render subió de 29,11 a 34,02 ms con VAO. Esta prueba usa una maniobra con tráfico variable.

Para mantener el modo de 59,936 Hz dentro del juego, la sonda SDL selecciona el modo anunciado de 640 × 480 con `RE3_R36H_PANEL_60=1` cuando el juego abre esa resolución a pantalla completa. El selector de panel guarda el modo previo con `drm-refresh set 59.935683 RUTA_ESTADO` y lo recupera con `drm-refresh restore RUTA_ESTADO`. Se comprobó el modo de 59,935683 Hz en DRM durante ambos ensayos y el retorno a 77,377903 Hz al salir.

| Recorrido en seco a 59,936 Hz | Swaps/s | p95 | p99 | Peor intervalo | Copias de escena |
| --- | ---: | ---: | ---: | ---: | ---: |
| Control `474e73f6` | 21,98 | 64,17 ms | 95,81 ms | 102,45 ms | 1 por cuadro |
| Variante de gotas `91b48539` sobre el control | 27,31 | 40,44 ms | 63,03 ms | 64,18 ms | 0 por cuadro |

La mediana de presentación bajó de 17,75 a 12,78 ms. El control registró aproximadamente 712 llamadas de dibujo por cuadro y la variante 654. Las colisiones variaron entre pasadas. La sonda admite `RE3_PORTLAND_RAIN=1` para activar la lluvia mediante la entrada habitual del juego en el perfil de diagnóstico.

En la maniobra con lluvia a 59,936 Hz, ambas variantes conservaron una copia de escena en los 119 cuadros de la ventana. Las capturas verificadas mostraron el Kuruma en el mismo tramo del puente, con lluvia, gotas en pantalla y el HUD. Esas ejecuciones sirven para inspeccionar el efecto, ya que la lectura del framebuffer altera la cadencia.

En la maniobra instrumentada de streaming, `CStreaming::Update` registró p50 de 0,134 ms, p95 de 5,02 ms y p99 de 25,75 ms. En el peor cuadro de lógica, la actualización ocupó 29,18 de 31,11 ms. No se registraron esperas de `CdStreamSync` en esa ventana. Esto ubica los picos en la actualización del streaming y deja abierta la atribución a conversión, subida de texturas u otra parte de esa actualización.

La traza de motor desglosa la carga de modelos DFF, la carga de diccionarios de texturas TXD, la liberación de espacio y la preparación de lecturas. En una pasada Vulkan en PC, la actualización de streaming más lenta en la ventana analizada tomó 3,14 ms. De ese total, 3,08 ms correspondieron a TXD y no hubo espera síncrona de lectura. Esta medición separa TXD de las otras fases, pero no separa aún su decodificación de la creación o subida de texturas. La atribución de los picos de Mali requiere una pasada nueva en la R36H. Para los niveles RGBA8 contiguos se sustituyó la copia por filas del búfer intermedio Vulkan por una sola copia por nivel. Se verificó igualdad byte a byte en 576 conversiones con distintos formatos, tamaños, orden de filas y relleno. Una pasada en PC mostró una mediana del tiempo de escritura un 32,9 % menor en 38 grupos con la misma cantidad de bytes y texturas subidas. La comparación abarca sólo la escritura del búfer intermedio y requiere repetición en Mali. También se ensayó una cola que visita únicamente los rasters pendientes. Dos pares de pruebas en PC conservaron los hashes de píxeles y mipmaps de 806 texturas, las 1.064 subidas, el aplazamiento de rasters bloqueados y la cancelación de rasters destruidos. Con una textura de 64 bytes actualizada por cuadro, las medianas del bloque de subida se superpusieron entre 23,44 y 26,06 μs. Se conservó el recorrido actual de rasters.

Las subidas nativas consultan una vez por tanda el formato, el límite de tamaño y los tipos de memoria Vulkan. La descripción de las copias de nivel queda en almacenamiento local de tamaño fijo. En cuatro parejas de ensayos PC con 806 texturas, la mediana del bloque de subida inicial pasó de 34,12 a 32,99 ms, con variación entre pasadas. Las pruebas conservaron los hashes de píxeles y mipmaps y completaron la subida tras un fallo de creación de imagen inducido. Queda pendiente cuantificar el efecto en Mali.

Cada posición de cuadro Vulkan conserva hasta 16 búferes intermedios de textura con un máximo de 2 MiB. Los reutiliza después de esperar su fence. En el ensayo de 256 escrituras repetidas, el control creó 256 búferes y la candidata creó uno. Se comprobaron los bytes escritos, los hashes RGBA y mipmap de 806 texturas y la recuperación de un fallo inducido. Dos recorridos completos en Portland cerraron sin errores de subida. Tuvieron distintas distancias y cantidades de datos, por lo que la diferencia de cadencia no se atribuye al cambio. La prueba de arranque ARM64 en QEMU presentó 90 cuadros con dos cuadros en vuelo.




Con un frontend EGL/GBM de Mesa en una ruta temporal, Zink detectó el dispositivo Vulkan Mali-G31, pero el aviso de `fillModeNonSolid` y `shaderClipDistance` precedió al fallo de creación de la superficie GBM/EGL. El juego sigue usando el backend GLES del dispositivo.

Otra tanda a 59,936 Hz comparó el cambio de gotas con dos variantes sobre el mismo cambio:

| Build | Swaps/s | p95 | p99 | Peor intervalo | Mediana de render |
| --- | ---: | ---: | ---: | ---: | ---: |
| Gotas | 26,93 | 44,51 ms | 64,70 ms | 67,07 ms | 21,25 ms |
| Gotas + VAO | 27,89 | 41,91 ms | 61,55 ms | 63,12 ms | 20,67 ms |
| Gotas + ThinLTO | 28,25 | 40,72 ms | 62,05 ms | 64,53 ms | 20,55 ms |

En una pasada aparte, la consulta de tiempo GPU produjo 965 muestras válidas en Mali. Las 188 muestras dentro de la maniobra dieron p50 de 11,73 ms, p95 de 12,88 ms y p99 de 13,74 ms. Los tiempos del hilo de render y el retorno de presentación se midieron en paralelo como magnitudes independientes. En esa pasada a 59,936 Hz, sus medianas fueron 21,07 y 13,26 ms respectivamente.

La traza de Portland en Mali-G31 con desglose de fases registró 193 intervalos en 7,009 s a 59,936 Hz, con 27,65 swaps/s, p95 de 40,13 ms, p99 de 62,32 ms y un máximo de 65,00 ms. La mediana de preparación de la lista y `PreRender` fue de 0,94 ms. Dibujar la escena tomó 16,38 ms de mediana y 18,59 ms en p99, dentro de 20,90 ms de mediana para todo el bloque de render. En el callback con mayor tiempo de render, 19,07 de 24,18 ms se emplearon dentro de `RenderScene`. Se observaron unas 650 llamadas de dibujo por cuadro y ninguna compilación de shader durante la maniobra. Los tiempos de estas fases son del hilo CPU e incluyen las esperas que ocurren dentro de las llamadas. El panel volvió a 77,378 Hz al salir.

Dos comprobaciones de `CCarAI` para reevaluar el nivel de simulación de vehículos distantes usaban el contador de cuadros. Ahora se activan al cruzar un múltiplo de ocho pasos lógicos de 30 Hz. La aritmética dio las mismas 30 comprobaciones en ocho segundos a 30, 60 y 120 FPS, y conserva la comprobación si un cuadro atraviesa el paso previsto. El build ARM64 arrancó y cerró en QEMU tras 18 presentaciones. Falta comparar el tráfico en partida con cadencias efectivas de 30 y 60 FPS.

## Vulkan nativo

La prueba de presentación abrió `VK_KHR_display` en la Mali-G31 y presentó 90 cuadros de diagnóstico en el plano 0. Vulkan anuncia el modo como 60,000 Hz y DRM confirmó 640 × 480 a 59,936 Hz. Al terminar, `drm-refresh restore` devolvió `SETCRTC: No such file or directory` después de destruirse el framebuffer de Vulkan. Un turno posterior confirmó el panel a 77,378 Hz y pudo reaplicar el estado guardado. La segunda prueba reactiva fb0 con `FBIOBLANK(0)` antes de restaurar y conserva el archivo del modo si falla la restauración.

La herramienta de Vulkan es independiente del ejecutable GLES. Selecciona el plano DSI en modo FIFO y usa un semáforo de presentación por imagen. Se compilaron y validaron 30 módulos SPIR-V con `spirv-val`, incluidos Im2D, Im3D, materiales, piel y los shaders propios de GTA III para mundo, vehículos, gotas y filtros. El ejecutable de diagnóstico usa el par Im2D, dibuja con índices y usa una textura blanca para las tandas que GTA III emitió sin textura.

El fork Vulkan de librw en `96fbcc3364cdeffcbec4e5ebcdac8fae928e0a4b` combina el backend con iluminación diferida, trazado de rayos y el submódulo libRHI. Su configuración Vulkan de Premake enlaza bibliotecas del SDK para Windows. Se revisó aparte como referencia de puntos de integración. [librw-vulkan-RT](https://github.com/flwmxd/librw-vulkan-RT/tree/96fbcc3364cdeffcbec4e5ebcdac8fae928e0a4b)

```sh
cmake -S tools/r36h/vulkan -B /tmp/re3-vulkan -G Ninja
cmake --build /tmp/re3-vulkan
python3 tools/r36h/vulkan/translate_librw_shaders.py vendor/librw/src/gl/shaders /tmp/re3-vulkan/spirv \
  --game-shader-dir src/extras/shaders
```

Para capturar una tanda Im2D real, usar un build GLES con `RE3_VULKAN_IM2D_CAPTURE=ON` en CMake o `RE3_ARM64_VULKAN_CAPTURE=ON` en `build-arm64.sh`. Abrir el juego con `RE3_VK_IM2D_CAPTURE` apuntando a un archivo privado y con `RE3_VK_IM2D_FRAME` contando desde cero. El build ARM64 capturó cuatro vértices y seis índices del resaltado de menú de `Frontend.cpp` en el cuadro 6 durante el arranque de prueba en QEMU. Pasar la captura como tercer argumento del diagnóstico junto con `im2d.vert.spv` e `im2d.frag.spv`. Registrar color de esquina y centro cuando la imagen de presentación admita lectura. El diagnóstico usa color y mezcla fijos y excluye las tandas con textura, profundidad y shaders alternativos. Del lado del motor aún faltan el render del mundo, las texturas y las pruebas de paridad y cadencia.

La repetición física dejó que `VK_KHR_display` seleccionara el modo. La Mali presentó 90 cuadros con `vkCmdDrawIndexed` y una tanda Im2D del juego por cuadro. La lectura del swapchain dio RGB (9, 22, 38) en la esquina y (27, 57, 40) en el centro, coherente al redondeo con la mezcla de (100, 200, 50) a una opacidad de 50/255 sobre el fondo. DRM midió 59,936 Hz durante la prueba y 77,378 Hz al devolver el panel a USBdiag. Esta corrida comprueba un elemento del menú. El ejecutable de juego se compiló y arrancó por GLES con la opción de captura apagada.

Con `RE3_VK_CHECK_DEPTH=1`, el diagnóstico dibujó la misma tanda y luego una copia azul opaca a mayor profundidad. En la Mali-G31 presentó otros 90 cuadros. El centro conservó RGB (27, 57, 40) y la esquina RGB (9, 22, 38). DRM volvió a confirmar 59,936 Hz durante la prueba y 77,378 Hz al salir. El ensayo verifica la oclusión de esa geometría con el búfer de profundidad. Las mallas y materiales del mundo todavía requieren integración.

Con `RE3_VK_CHECK_TEXTURE=1`, el diagnóstico subió una imagen RGBA de 2 × 2 y presentó 90 cuadros en Mali-G31. El centro pasó de RGB (27, 57, 40) con el texel blanco a (7, 57, 31) con el texel verde, igual a la mezcla esperada manteniendo la opacidad original. La esquina conservó (9, 22, 38). El panel volvió a 77,378 Hz. El diagnóstico permite una textura por ejecución y realiza la copia antes de empezar a dibujar.

El build Linux con `RE3_VULKAN_ROAD_CAPTURE=ON` permite guardar el primer objeto de calle que entre en `RenderOneRoad` como OBJ, indicando un destino privado con `RE3_VK_ROAD_CAPTURE`. En el arranque de Portland en QEMU se obtuvo el modelo 1204 con 548 vértices y 271 triángulos. `pack_road_capture.py` lo prepara para el diagnóstico con `RE3_VK_REPLAY_IM3D=1` y los módulos `im3d.vert.spv` e `im3d.frag.spv`. La vista de diagnóstico ajusta el encuadre del modelo y usa el color por vértice. El OBJ y la malla empaquetada quedan fuera del repositorio.

En la R36H, la Mali-G31 presentó 90 cuadros con esa malla indexada mediante Im3D. La lectura del swapchain dio (56, 56, 56) en el centro, igual al resultado del cálculo independiente de cobertura, profundidad e interpolación en CPU, y (9, 22, 38) en la esquina. DRM registró 59,936 Hz durante el ensayo y 77,378 Hz al salir. La prueba usa una sola malla y un encuadre propio, con textura blanca.

La captura puede conservar la proyección y vista del backend GLES y la transformación de mundo del objeto. Empaquetar el OBJ con `pack_road_capture.py --camera` para que el diagnóstico reconozca el formato Im3D y aplique las tres matrices en el shader. CMake genera los pares Im2D e Im3D. `RE3_VK_SAMPLE=x,y` permite comprobar un píxel elegido con un cálculo independiente. La captura en QEMU del modelo 1204 sitúa una zona visible de la calle en (20, 220), con RGB esperado (50, 50, 50).

La R36H presentó 90 cuadros con las tres matrices capturadas y devolvió exactamente RGB (50, 50, 50) en (20, 220). La esquina quedó en RGB (9, 22, 38). DRM confirmó 59,936 Hz durante el ensayo y 77,378 Hz al terminar. Esta pasada verifica el encuadre original para la malla individual con color por vértice.

El modelo 1204 obtiene sus materiales de `inddbridge.txd`. La captura registra el nombre, color y filtros de cada material. Para aislar el borde visible en (20, 220), empaquetar la malla con `--camera --material 1` y extraer `ledge_grey_64H` de ese diccionario en el `gta3.img` original con `extract_pal8_texture.py`. Pasar el archivo RGBA privado mediante `RE3_VK_TEXTURE_RGBA`. El diagnóstico aplica filtrado lineal y repetición UV a esa textura sin mipmaps. La referencia CPU predice RGB (24, 25, 23) para este caso.

En la Mali-G31 se presentaron 90 cuadros con el material 1 y el píxel (20, 220) devolvió exactamente (24, 25, 23). DRM mostró 59,936 Hz durante el ensayo y 77,378 Hz al salir. El script devolvió código 2 al consultar el modo con `drm-refresh get`, después de completarse el dibujo. El auxiliar imprime el modo con ese argumento, pero su operación de consulta es `show`. También se decodificaron localmente las ocho texturas del modelo desde el mismo TXD.

Para reproducir todos los materiales, empaquetar con `--camera --all-materials` y definir `RE3_VK_MATERIAL_TEXTURES` con el directorio privado que contiene `0.rgba` a `7.rgba`. Cada tanda conserva solo los vértices que usa y se enlaza a su textura mediante un descriptor precargado. Una comparación local reconstruyó los 271 triángulos con las mismas posiciones e índices por material que la captura. CMake compiló el diagnóstico ARM64 con esta ruta.

El informe final de USBdiag confirmó 90 cuadros con las ocho tandas en la Mali-G31 y código de salida 0. El píxel (20, 220) conservó (24, 25, 23) al dibujar todos los materiales. DRM confirmó 59,936 Hz durante el ensayo y 77,378 Hz tras la restauración. Esta ejecución precede al cambio que reutiliza los vértices entre cuadros y a la medición de cadencia.

Con la malla de ocho materiales ya cargada y reutilizada entre cuadros, el diagnóstico presentó 130 cuadros y registró 59,93 retornos de presentación por segundo tras el calentamiento. Los intervalos dieron p95 de 16,878 ms, p99 de 16,964 ms y un máximo de 17,025 ms. El mismo píxel devolvió (24, 25, 23) y el panel recuperó 77,378 Hz. La medición corresponde a una malla estática con presentación FIFO en el panel de 59,936 Hz.

Con `RE3_VK_ROAD_PASS` apuntando a un directorio privado ya creado, el build de captura guarda hasta 32 objetos de la primera pasada de calles que produzca geometría. Empaquetar ese directorio con `--road-pass --all-materials` para conservar la cámara y agrupar por material. En QEMU se capturaron ocho calles del mismo cuadro, con 3450 vértices y 2004 triángulos. El mapa privado indicado en `RE3_VK_MATERIAL_MAP` vincula las 58 tandas de la captura a ocho texturas originales de `inddbridge.txd`. Cada línea contiene el índice de textura de una tanda, en el orden de dibujo del archivo empaquetado.

Para esta captura, el cálculo CPU de profundidad, interpolación de UV y filtrado bilineal identifica el asfalto del material 3 en (320, 300) y predice RGB (28, 27, 26). Este píxel discrimina la selección de material de la prueba anterior, que se limitaba al borde de una sola malla.

En la R36H se presentaron 130 cuadros con las 58 tandas y las ocho texturas originales. El píxel (320, 300) devolvió el RGB (28, 27, 26) previsto. El retorno de presentación dio 59,94/s, p95 de 16,802 ms, p99 de 16,813 ms y máximo de 16,817 ms. El panel volvió a 77,378 Hz y USBdiag devolvió código 0. Este resultado corresponde a las calles de un cuadro estático.

`RE3_ARM64_ACTIVE_UNIFORMS=1` habilita un parche de librw para la comparación GLES. Al enlazar cada programa, registra los uniformes con ubicación activa. Así, el hilo de render recorre esa lista al preparar cada dibujo y conserva el seguimiento por número de serie. El build ARM64 con VAO y ThinLTO arrancó y cerró en QEMU tras 18 presentaciones. La comparación de rendimiento necesita un control con las mismas opciones y una pasada física de Portland.

Con `RE3_VK_WORLD_PASS`, el build de captura añade objetos estáticos de la primera pasada de edificios a las calles del mismo cuadro. En QEMU se guardaron 8 calles y 24 edificios. El paquete contiene 6431 vértices, 3554 triángulos y 139 tandas, con 49 texturas compartidas de `inddbridge.txd`, `indust1.txd` e `indust2.txd`. Para el píxel (280, 220), la referencia CPU predice RGB (46, 45, 41) de una fachada opaca. La repetición conserva la cámara original y usa color por vértice con textura, sin reproducir aún todos los estados del juego.

En la R36H, la captura de calles y edificios presentó 130 cuadros a 59,94 retornos de presentación por segundo. Los intervalos dieron p95 de 16,877 ms, p99 de 17,011 ms y máximo de 17,170 ms. La grabación CPU dio p50 de 0,764 ms y p95 de 0,880 ms. El intervalo medido en la cola GPU dio p50 de 3,896 ms, p95 de 4,132 ms y p99 de 4,160 ms en 119 muestras. La fachada devolvió RGB (46, 45, 42), un nivel de diferencia en el canal azul respecto al cálculo CPU. El agente devolvió código 0 y el panel volvió a 77,378 Hz.

Se comparó la grabación por cuadro con `RE3_VK_CACHE_DRAWS=1` sobre el mismo cuadro de Portland, en orden normal, pregrabado, pregrabado, normal. Las medianas CPU fueron 0,758 y 0,759 ms en los controles y 0,753 y 0,748 ms con pregrabación. Los p95 de GPU quedaron entre 4,128 y 4,139 ms en las cuatro pasadas, con presentación entre 59,93 y 59,95/s. Todas devolvieron RGB (46, 45, 42) en (280, 220), y al cerrar volvió el modo de 77,378 Hz. La pregrabación permanece opcional en el diagnóstico.

Con `RE3_VK_CAMERA_TRACK`, el build de captura guarda hasta 130 pares de proyección y vista del juego. Al combinarlo con `RE3_VK_WORLD_PASS` espera a la primera pasada con geometría para iniciar la secuencia. En PC, la captura produjo 130 pares, siete distintos. El primer par coincidió exactamente con las matrices de la escena. La geometría y los índices coincidieron byte por byte con la captura estática anterior. El ejecutable Vulkan puede avanzar una muestra por presentación y actualizar la cámara manteniendo la geometría y las texturas residentes. Para el último cuadro, la referencia CPU predice RGB (144, 143, 143) en (424, 112).

Con `RE3_VK_PLAYER_VEHICLE_TRACK`, el mismo build registra la transformación del primer vehículo que conduce el jugador. En la pasada nativa de Portland se recuperaron 87 poses distintas del modelo 111. La trayectoria acumuló 59,715 unidades de mundo, con 56,906 de distancia entre el inicio y el final. La traza de conducción de esa pasada fue demasiado corta para el resumen de siete segundos. Las poses se guardaron fuera del repositorio y aún no se reproducen con la malla del vehículo.

`RE3_VK_PLAYER_VEHICLE_MESHES` guarda las piezas visibles del primer vehículo junto con su primera pose, en un directorio privado ya creado. En PC se capturaron 17 piezas del Kuruma, con 2564 vértices y 1743 triángulos. El empaquetador usa `--vehicle-track` para recuperar el espacio local de la carrocería a partir de la primera transformación y preparar esas piezas para aplicar las poses sucesivas.

El diagnóstico puede combinar el cuadro de Portland con las 17 piezas del Kuruma mediante `RE3_VK_VEHICLE_MESH` y `RE3_VK_VEHICLE_TRACK`. El vehículo usa un búfer de uniformes independiente y actualiza su pose después de que termina la presentación anterior. Esta variante usa la cámara fija de la captura del vehículo y una textura blanca para la carrocería. El cálculo CPU del último cuadro predice un píxel del vehículo en (365, 194), RGB (255, 255, 255).
