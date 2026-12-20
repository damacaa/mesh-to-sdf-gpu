# Revisión de la PEC 4 · 12 de diciembre de 2026

Se examinó el estado del proyecto en `c18eab7`, en la rama `getting-results`. Se tomó como fecha de trabajo el **23 de diciembre** que figura en la portada y en el cronograma. Quedan 11 días naturales. El [enunciado local](enunciado_entrega_4.txt) no especifica la fecha ni la hora de cierre del aula.

**Dictamen.** El prototipo y el banco de pruebas permiten defender la aportación principal. Se recomienda congelar las funcionalidades y dedicar el resto del plazo a la publicación y a los vídeos. La mayor urgencia es comprobar el visto bueno del Tutor/a de TF y cerrar las entregas externas.

## 1. Qué falta para entregar

No se ha comprobado el contenido del aula, el correo ni los archivos privados del estudiante. La ausencia de un archivo en el proyecto solo indica que no se pudo revisar aquí.

| Prioridad | Destino | Estado observado y criterio de cierre |
|---|---|---|
| Inmediata | Tutor/a de TF y defensa | El enunciado exige el visto bueno antes de entregar. Se debe contestar a la propuesta de fecha de defensa y, si aún no se ha recibido, consultar con el Tutor/a de TF. |
| Inmediata | GitHub | El 12/12, la [última publicación](https://github.com/damacaa/mesh-to-sdf-gpu/releases) era `pec-3`. La rama principal tampoco incluía los dos últimos cambios de la PEC 4. Se requiere una versión final visible, con descarga directa, descompresión y ejecución sencilla. Las acciones actuales generan artefactos de compilación. Falta publicar los ZIP definitivos y probarlos desde la descarga. |
| Antes de exportar | Aula de la PEC 4 | Existe `out/damaca_PEC4.pdf` y coincide byte a byte con `docs/memoria.pdf`. La ficha aún enlaza las publicaciones genéricas y el vídeo de la PEC 3. Se deben actualizar la ficha, el README y la tabla 24 antes de recompilar y volver a copiar el PDF. |
| Antes de grabar | Aula de la PEC 4 | No se localizaron `damaca_Derechos.pdf` ni `damaca_Trailer.<extensión>`. Se requiere el formulario oficial firmado. Debe mantenerse fuera del repositorio público. El tráiler dura 1–2 minutos, sin imagen ni voz del estudiante. Todo texto debe estar en inglés. Si se usa música, se debe documentar su licencia y atribuir la autoría. |
| Antes del cierre | Foro «Defensas de TF» de la PEC 5 | No se localizó el vídeo final. Se requiere una presentación oral de 15 minutos como máximo, grabada en directo, de forma continua, sin edición posterior y con el estudiante siempre visible. Debe predominar la demostración. La entrada «Defensa del TF - [título]» incluye el vídeo, el mismo resumen castellano que la ficha y el enlace al ejecutable. Si se usa contraseña, se incluye en la entrada. |
| Antes del cierre | Registro del trabajo final | Es obligatorio para acceder a la defensa. En el Campus, Trámites → Trabajos finales → Registro del trabajo final, se deben guardar los metadatos y adjuntar únicamente la memoria. Conviene conservar el justificante. |

Se ha seguido el [enunciado de la PEC 4, líneas 7–70](enunciado_entrega_4.txt). La conversación síncrona y el posible depósito en O2 corresponden a la [PEC 5](enunciado_entrega_5.txt). La plantilla fija un máximo de 250 palabras por resumen. Ambos textos se mantienen por debajo de ese máximo según el recuento aproximado del PDF. Conviene copiar al foro el resumen final directamente desde la fuente, sin cortes de línea ni fórmulas mal transcritas.

## 2. Correcciones que afectan a los resultados

### A. Resuelto el 12/12 · Formato del volumen dinámico de la tabla 18

En la revisión inicial, las 480 lecturas de OpenGL devolvieron GL_R32F aunque la tabla 18 indicaba GL_R16F. Se fijó la [salida dinámica](../../src/renderer/PathTracerPipeline.cpp#L805) en GL_R16F y se conservó la [referencia exacta](../../src/renderer/PathTracerPipeline.cpp#L712) en GL_R32F. El [banco](../../tests/sdf_benchmark.cpp#L2395) consulta ahora el formato real para calcular el tamaño de la salida y registrar el formato en CSV y JSON.

En una ejecución de diagnóstico independiente se verificaron **480 de 480 lecturas GL_R16F**, con dos modos y seis resoluciones. Las pruebas de regresión cubren los dos modos y el cambio de tamaño. Se repitieron las series de las [tablas 18 y 19](../capitulos/05_resultados.tex#L331) sin la instrumentación por fotograma. Tras incorporar la propagación condicional y la corrección de las zonas finas, se repitieron ambos bloques. A 48³, MovingMesh se actualizó en 0,193 ms de mediana antes del primer giro. En una prueba independiente se omitió la propagación en 707 de 754 fotogramas del segundo ciclo. A 128³, la salida ocupa 4 MiB. La columna de memoria temporal activa excluye esa salida.

Los datos de §5 documentan la revisión previa. Para las mediciones actualizadas se debe consultar `out/pec4_dynamic_r16f.zip`. Las diferencias temporales entre sesiones no permiten aislar el efecto del formato.

### B. Resuelto el 12/12 · Factor de avance en la comparación de iluminación

El visor mantiene el factor 1 para la referencia con signo y 0,85 para JFA y los campos sin signo. En el [banco de iluminación](../../tests/sdf_benchmark.cpp) se usa 0,85 en todos los métodos dentro del volumen. Se comprueba el parámetro con OpenGL al inicio de cada serie y se registra en los datos y el manifiesto.

Se repitieron 73 configuraciones con la semilla 42, 256 fotogramas de 480 × 270 y dos rebotes. Las 63 filas con referencia a igual resolución reproducen el RMSE y el SSIM del control anterior. Las diez filas de Sponza se comparan con el mismo generador a 256³ en R32F. La [tabla 20 y las tres figuras asociadas](../capitulos/05_resultados.tex#L395) usan la nueva ejecución. Los datos se conservan en `out/pec4_common_step.zip`.

Los valores originales se muestran aquí solo como contraste histórico. Se comparó JfaVoxelShell con ExactBaseline a igual resolución (128³, R32F, JFA+1).

| Escena | RMSE original | RMSE con paso común | SSIM original | SSIM con paso común |
|---|---:|---:|---:|---:|
| Cornell Box | 0,000734 | 0,000130 | 0,999961 | 0,999999 |
| Hybrid Mesh + SDF | 0,001416 | 0,002905 | 0,999718 | 0,999885 |
| 3D Texture Only | 0,001520 | 0,000688 | 0,999953 | 0,999994 |

La similitud alta se mantiene. En la escena híbrida el RMSE se duplica aproximadamente al igualar el factor. Se precisa el alcance de H3 y se distingue la máscara usada para el RMSE y el PSNR del cálculo de SSIM por bloques. La evaluación RGB no aísla los efectos de iluminación por separado.

### C. Resuelto el 12/12 · Aristas de borde y signo

Tras agrupar posiciones idénticas en [Suzanne](../../assets/monkey/demo.gltf) se confirmaron 2.012 posiciones, 3.936 triángulos y **84 aristas con una sola cara incidente** en cuatro contornos de 16, 16, 26 y 26 aristas. Se corrigieron los capítulos de metodología, diseño, resultados y conclusiones. En Suzanne, el 99,995 % corresponde al acuerdo con la clasificación por ángulos sólidos (106 discrepancias a 128³). El cubo y las icoesferas se mantienen como controles cerrados.

Se documentó que los 34.940 triángulos marcados en Sponza responden a atributos de material. El barrido axial los excluye y las dos referencias exhaustivas los incluyen. Se omitió la coincidencia de signo en los campos sin signo. Para comparar la votación axial y la normal local de forma aislada se necesitarían las mismas semillas.

### D. Resuelto el 12/12 · Alcance de las conclusiones

- **H1.** Se separaron propagación, generación total en GPU y empaquetado en CPU. El intervalo de cruce entre 80 y 320 triángulos corresponde a las icoesferas a 128³. Las referencias particionadas suman los bloques de una ejecución.
- **H2.** En las 19 configuraciones de la matriz con referencia, JfaVoxelShell con JFA+1 en R32F obtuvo un MAE inferior a 0,023 vóxeles y un RMSE inferior a 0,379. Falta la referencia de Sponza con signo a 256³. Se separó el error local del promedio. En el atlas, un MAE bajo no implica que se cumpla la cota del RMSE.
- **Aplicación.** Se corrigieron los tiempos R16F de la [tabla 23](../capitulos/06_conclusiones.tex#L49), el efecto de las variantes JFA, la memoria temporal y la interpretación de las vistas parciales. Se distinguieron los ensayos del híbrido propuesto y se precisaron las condiciones necesarias para el recorte alfa.
- **Verificación.** Se cotejaron las 126 celdas de resultados de la tabla 13 y las 100 de la tabla 20 con los datos correspondientes. Se corrigieron los redondeos y las unidades. Las tres pruebas de CTest pasaron en Release.

## 3. Producto y reproducibilidad

### Antes de publicar el ejecutable

1. **Resuelto el 12/12 · Recursos y validación del visor.** Se reprodujo el fallo en Linux al ejecutar el paquete desde una carpeta vacía. Faltaban recursos y `--test` devolvía 0. En [el visor](../../src/main.cpp) se resuelven los directorios relativos desde la ubicación del ejecutable mediante `SDL_GetBasePath`. La selección de mallas y el cargador usan la misma carpeta de recursos. Se comprueba la iluminación RGB en coma flotante antes de la conversión a bytes en el último fotograma de cada escena. En [la prueba del paquete](../../tests/standalone_viewer.py) se obtuvieron valores de brillo coincidentes en las seis escenas desde dos carpetas. Se obtuvo el código 1 sin anunciar éxito al retirar cinco recursos por separado, provocar un error de compilación o introducir valores no finitos en la iluminación sin filtrar y filtrada.
2. **Resuelto el 12/12 · Cambio de generador y límite de trabajo.** En [los controles](../../src/main.cpp) se detienen las actualizaciones continuas al salir de la cámara. En [el trazador](../../src/renderer/PathTracerPipeline.cpp) se limita el trabajo por despacho exacto a 10.000 millones de evaluaciones punto-triángulo. Se usa el producto del número de triángulos por el número de vóxeles. Es una precaución para la interacción, sin garantía de tiempo máximo. Si al cambiar de malla o rejilla se supera el límite con el generador exacto, se selecciona `JfaVoxelShell`. Se desactivan la comparación exhaustiva y el mapa de error, y se descarta la referencia anterior. En [las pruebas de regresión](../../tests/render_tests.cpp) se permitió Suzanne a 128³ y Sponza a 32³. Se bloqueó el cálculo exacto de Sponza a 64³ y 128³. El banco conserva las referencias de Suzanne a 256³ en los ensayos fuera de línea.
3. **Probar el ZIP que descargará el tribunal.** Se extrajo la copia local de Linux (`out/pec4_viewer_linux.zip`) fuera del repositorio, en una ruta con espacios. Se conservaron los permisos de ejecución y las seis escenas superaron la prueba desde otra carpeta. Quedan por comprobar las dependencias de Windows y las descargas definitivas. Los flujos de [Linux](../../.github/workflows/build-linux.yml) y [Windows](../../.github/workflows/build-windows.yml) se activan manualmente y generan artefactos. Comprobar el enlace público a la versión final sin iniciar sesión. Actualizar [README](../../README.md#L9) con plataformas probadas, requisito de OpenGL 4.6, vídeos, prueba rápida del banco SDF y dependencias de Python. SDL está integrado en el repositorio.
4. **Documentar la procedencia.** El [inventario](declaracion_recursos_ia.md#L162) indica que los archivos locales de Suzanne y Sponza carecen de información de licencia. Se recomienda identificar la fuente y las condiciones de distribución de cada versión, incluidas las máscaras STBN. Revisar los créditos y avisos que deben acompañar a los ZIP y al tráiler. Esta revisión no acredita derechos de redistribución.

### Antes de repetir las pruebas

- Usar siempre un directorio de salida **nuevo**, separado de los resultados del 06/12. Se probó `--only lightnig`, con la errata intencionada, sobre una copia de resultados rápidos. [El analizador de argumentos](../../tests/sdf_benchmark.cpp#L1342) aceptó la opción. Se obtuvo un manifiesto con estado `complete`, un resumen vacío y las tablas anteriores en JSON y CSV. El [generador de figuras](../../tools/analyze_sdf_benchmark.py#L854) reutilizó los JSON antiguos. Conviene rechazar secciones desconocidas y carpetas con resultados anteriores, y comprobar la coherencia entre el manifiesto y los datos. No hay indicios de mezcla en las series completas cotejadas.
- Añadir a CTest una prueba rápida del banco SDF y otra con una opción inválida.
- Conservar con la publicación el identificador de la revisión medida, los CSV, los manifiestos y los datos necesarios para regenerar las figuras. El manifiesto actual describe el entorno, pero no identifica el código mediante Git.
- Como mejora secundaria, la [caché de triángulos](../../src/renderer/SdfGenerator.cpp#L532) debería distinguir modelos diferentes aunque coincidan el número de triángulos, los límites y la transformación. No se observó este problema en las seis escenas incluidas.

## 4. Memoria y criterios de evaluación

**Prioridad alta.** En la [rúbrica](rubrica_tfm.json) el seguimiento de la planificación representa el 25 % de la nota global. En ese criterio la PEC 4 pesa 5 frente a 1 para cada una de las PEC 2 y 3. La ejecución y la implementación suman el 50 % y los aspectos formales el 20 %. Se recomienda concentrar la revisión en las evidencias del trabajo realizado y en la claridad de los resultados.

- **Declaración de IA.** La [plantilla](TFx_Plantilla_Memoria_es.txt#L124) pide identificar las partes generadas, la herramienta y el resumen de las instrucciones. La [declaración actual](../capitulos/00_declaracion_recursos.tex#L31) enumera asistentes y remite a una ruta local. Incorporar en la memoria una tabla por actividad basada en el [registro completo](declaracion_recursos_ia.md), con herramienta, elemento generado, petición resumida y verificación realizada. Incluir programación, shaders, banco de pruebas, gráficos, redacción y revisiones según corresponda. Enlazar la versión del registro del mismo código. Mantener la distinción entre el prototipo previo y las contribuciones del TFM.
- **Planificación y cierre.** Preservar el [plan inicial](../capitulos/01_introduccion.tex#L137) con una indicación temporal clara. Revisar los futuros que presentan como pendientes tareas ya realizadas y enlazar [las previsiones de la PEC 3](../capitulos/04_diseno.tex#L410) con la tabla 21. En [la tabla 24](../capitulos/06_conclusiones.tex#L96) distinguir el cierre técnico del 06/12 de la publicación, la grabación y el registro. Actualizar «17 días» y «pendiente» con fechas comprobadas al exportar. No adelantar la declaración del cumplimiento de todos los hitos. Las seis adaptaciones ya documentadas son evidencia útil para la defensa.
- **Estructura e impacto.** El capítulo 4 explica la implementación y la [plantilla](TFx_Plantilla_Memoria_es.txt#L201) contempla «Resultados». Mantener el título del capítulo 5 y añadir una frase de transición que sitúe la implementación. La portada incluye los cargos académicos y se ha seleccionado una licencia. La dedicatoria y los agradecimientos son opcionales. En el balance final conviene indicar si surgieron impactos imprevistos y qué se cambiaría del método. En [trabajo futuro](../capitulos/06_conclusiones.tex#L148), J/volumen mide energía por volumen y la potencia se expresa en W.
- **Citas.** Se verificaron 20 entradas bibliográficas citadas en orden de primera aparición, incluida la de Wang et al. sobre SSIM. En [las variantes de JFA](../capitulos/02_estado_del_arte.tex#L134) añadir [Rong y Tan, 2007, §3](https://www.comp.nus.edu.sg/~tants/jfa/JFA-Variants.pdf#page=2) para 1+JFA y conservar la referencia de 2006 para el método original. También se contrastaron las referencias a [Lumen](https://advances.realtimerendering.com/s2022/index.html) y a [las máscaras STBN](https://diglib.eg.org/items/a96087bb-abe8-4851-968c-cccc7f17e08c). La comprobación de fuentes externas fue selectiva.
- **Anexo STBN.** En [el protocolo](../capitulos/09_anexos.tex#L41), la misma textura de 64 capas se recorre cuatro veces en 256 fotogramas con distintas fases entre repeticiones. Se aclaró la [dependencia entre muestras](benchmark_iluminacion.md#L134) y la diferencia entre el RMSE y el sesgo. Mantener el contexto histórico de las dos pruebas de CTest del 06/12 y distinguirlo de las tres habilitadas aquí.
- **Maquetación de la versión inicial.** Se ajustaron el espaciado de la tabla 14 y el encabezado de la tabla 24 en LaTeX. Las observaciones siguientes corresponden a la revisión anterior. Se revisaron las 75 páginas del PDF, con ampliación de las tablas más densas. La tabla 14 invade la primera línea vertical con «Suzanne» (página 44 impresa, 53 del PDF). En la tabla 24, «Observaciones» rebasa la columna (58 impresa, 67 del PDF). Ensanchar las columnas de texto, partir fechas o trasladar las observaciones largas al párrafo siguiente. En el registro final de XeLaTeX se contaron 25 avisos de cajas desbordadas y 9 de marcadores de PDF. En [los títulos de §5.3](../capitulos/05_resultados.tex#L53) usar `\texorpdfstring` para que los marcadores expresen «128³» y «32³ a 256³». Acortar en el índice los pies extensos con `\caption[corto]{largo}`. Las 20 figuras y las 26 tablas tienen referencias en el texto.

## 5. Reproducción del estado anterior a la corrección de la tabla 18

Se extrajo una copia limpia de `c18eab7` y se compiló en Linux con CMake, Ninja, GCC 16.2.1 y el perfil Release. El equipo emplea una Radeon RX 9060 XT de 16 GiB con OpenGL 4.6 y Mesa 26.2.8. Se superaron las tres pruebas `lighting_metrics`, `lighting_benchmark_smoke` y `render_regressions` en 4,60 s. Se ejecutaron las seis escenas en modo de prueba y se repitió la comprobación con el paquete autónomo. Queda por probar el ZIP final en un segundo equipo y en Windows.

Se ejecutaron los dos bancos y los dos análisis del [anexo](../capitulos/09_anexos.tex#L17) tras retirar la instrumentación de diagnóstico. Se preservaron los resultados originales. En ambas ejecuciones la verificación de la referencia particionada dio una diferencia máxima de 0 m en la prueba de control. Se obtuvieron las mismas 277 configuraciones de la matriz. En las 265 con referencia coincidieron exactamente el MAE y el RMSE en vóxeles y el porcentaje de coincidencia del signo que constan en los CSV. Las 12 restantes corresponden a Sponza con signo a 256³. Coincidieron también los 73 registros de `lighting.csv` y las estadísticas de ruido de STBN y PCG. El tiempo de GPU sí varió.

| Indicador | Original, 06/12 | Repetición, 12/12 |
|---|---:|---:|
| Propagación Shell, 128³, barrido por triángulos | 6,38–6,81 ms | 6,36–6,66 ms |
| Suzanne, 128³, generación y aceleración | 8,87 ms · 18,25× | 7,74 ms · 17,41× |
| Sponza sin signo, 128³ | 18,69 ms · 240,70× | 17,84 ms · 242,41× |
| Sponza con signo, 128³ | 21,46 ms · 469,56× | 21,35 ms · 471,25× |
| Sponza sin signo, 256³ | 170,95 ms · 176,25× | 143,71 ms · 206,27× |
| Reconstrucción local de MovingMesh, 48³ | 0,192 ms | 0,202 ms |
| Escena 6 predeterminada, tiempo de GPU | 8,33 ms | 7,98 ms |

Los tiempos de generación estática de esta tabla corresponden a JFA+1 y R32F. La versión del núcleo de Linux difiere entre sesiones (7.3.6 y 7.3.8). No se controló la frecuencia de la GPU. Se recomienda conservar la serie original y añadir la repetición como comprobación independiente en el mismo equipo. No se debe seleccionar el mejor tiempo de cada serie.

Al regenerar las once figuras de la PEC 4 **desde los datos originales**, los PNG coincidieron byte a byte con los integrados en la memoria. Se recompiló el documento con `bash docs/scripts/compile_latex.sh docs/memoria.tex` en la copia temporal. Se empleó XeLaTeX de una instalación local de TeX Live 2026 con rutas temporales, ya que el entorno habitual no pudo iniciar el contenedor. El texto extraído con Poppler coincidió con el del PDF de trabajo y no quedaron referencias sin resolver.

Se preparó un archivo local de apoyo en `out/pec4_review_evidence.zip` con los datos originales, la repetición, el contraste de valores impresos, los controles de iluminación y formato, y las pruebas de distribución. Se trata de material de revisión interna. El directorio `out/` está excluido de Git.

## 6. Propuesta para los once días restantes

| Fechas | Objetivo y criterio de cierre |
|---|---|
| 12–14 de diciembre | Confirmar en el aula la fecha y hora, el visto bueno y el estado de la convocatoria. Revisar las observaciones pendientes del apartado 4, la declaración y los créditos. Preparar el documento de derechos. |
| 15–16 de diciembre | Validar las descargas, fijar la versión final y preparar una ruta de demostración repetible. Conservar los datos originales y los de contraste por separado. |
| 17–20 de diciembre | Grabar el tráiler y ensayar la defensa con la cámara visible. Verificar en la grabación que se leen los valores de la interfaz. Completar la toma continua y comprobar sonido, enlaces y duración. |
| 21–22 de diciembre | Actualizar la ficha y la tabla 24 según el estado real. Recompilar, revisar el PDF exportado y copiar el resumen definitivo al foro. Completar la entrega, el foro y el registro del trabajo final. Verificar que se pueden volver a abrir las descargas. |
| 23 de diciembre | Reservar margen para incidencias si el plazo oficial del aula lo permite. |

**Tráiler propuesto, 90 segundos.** Abrir con Sponza en movimiento (0–15 s). Pasar de la malla de Suzanne al volumen y a sus cortes (15–35 s). Mostrar el contraste de cobertura entre atlas y voxelización (35–55 s). Mostrar la sombra móvil y la deformación (55–75 s). Cerrar con una vista limpia del resultado, título y créditos (75–90 s). Usar rótulos breves en inglés y ocultar la interfaz salvo donde ayude a entender la comparación.

**Defensa propuesta, 13 minutos.** Presentar en una diapositiva la pregunta y la aportación respecto al prototipo previo (0–1 min). Comparar en la escena 4 la referencia y JFA+1 con el mismo formato y a 128³, con el corte de error visible (1–5 min). Mostrar la cobertura interior de Sponza, la visibilidad primaria rasterizada y el objeto dinámico de la escena 6 (5–10 min). Explicar el coste de memoria, el alcance de H3 y la guía de selección con dos figuras legibles (10–12 min). Cerrar con las limitaciones y el siguiente experimento (12–13 min).

Para el turno de preguntas conviene preparar tres respuestas cortas.

- ¿Qué significa «exacto» cuando la malla tiene bordes abiertos?
- ¿Por qué el tiempo de propagación puede mantenerse estable aunque la siembra cambie?
- ¿En qué se diferencia la comparación con el método exhaustivo de la comparación entre resoluciones del mismo generador?
