# FreeRoamPlus para LibertyCityX

En la versión OpenAL, coloca la carpeta `FreeRoamPlus` en la raíz de los datos del juego o, en Linux, junto al ejecutable `re3`. Reinicia el juego al cambiar los archivos. El directorio de datos tiene prioridad. Usa **Pantalla → Subtítulos** para activar o desactivar los tres canales nuevos. Para conservar solo los subtítulos originales, retira las tablas de las dos ubicaciones.

El juego busca `es.tsv` en español y recurre a `en.tsv` si no existe. Para los demás idiomas usa `en.tsv`. Los archivos de texto deben estar en UTF-8 sin BOM, con cinco o seis columnas separadas por tabuladores, una frase por fila.

| Columna | Contenido |
|---|---|
| 1 | `radio`, `ped` o `police` |
| 2 | Identificador numérico del audio |
| 3 y 4 | Inicio incluido y fin excluido, en ms desde el comienzo del archivo o muestra |
| 5 | Frase, sin códigos de formato |
| 6 | Hablante opcional. Se omite en los fragmentos de escáner |

La radio usa los índices de HEAD, CLASS, KJAH, RISE, LIPS, GAME, MSX, FLASH y CHAT del 0 al 8. POLICE usa 10. La música personal queda fuera. Para `ped` y `police` se usan índices de la tabla SDT de PC. El escáner ensambla una frase con un fragmento por muestra. Prepara intervalos consecutivos sin superponer dentro de una pista. Para un resultado legible en 640 × 480, usa frases breves.

El escáner da prioridad a la voz sobre los clics y mantiene el control de volumen de efectos. Este ajuste de sonido es independiente de la opción de subtítulos. Las misiones usan el texto nativo con entrada gradual y signos de cierre en español.

Prueba local del lector y las transiciones desde la raíz del repositorio

```sh
c++ -std=c++17 tools/r36h/freeroamplus-test.cpp -o /tmp/frp
/tmp/frp
/tmp/frp FreeRoamPlus/*.tsv
```

El repositorio no incluye archivos de audio, tablas de diálogos ni partidas.

## Nombres de locutores

En el gestor de mods, activa «Nombres de locutores» para ver quién habla en la radio. La opción viene desactivada. El gestor guarda la selección en .gta3-mods/radio-speakers sin cambiar el perfil de partidas. Si la pista no identifica al locutor, se muestra la emisora.
