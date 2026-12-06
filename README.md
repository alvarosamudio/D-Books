# D-Books

Biblioteca de libros para Deepin (Qt 6 + DTK 6):
cinta de opciones centrada en la barra de título, iconos propios monocromos que siguen
el tema claro u oscuro y seis idiomas (inglés, español, chino simplificado, portugués,
italiano y francés).

## La biblioteca

- **Estantería de madera** (roble, nogal, cerezo, arce o ébano) con dos vistas:
  - **Portadas:** los libros muestran su portada, sobre placas de latón con el título.
  - **Lomos:** los libros están de pie, uno junto a otro, con el título en el lomo.
    El grosor depende del tamaño del libro.
- **Animaciones:**
  - El libro se levanta al pasar el ratón por encima.
  - Al abrirlo, la portada vuela al centro y se abre sobre su lomo.
  - Al cerrarlo, vuelve a su sitio en el estante.
- **Estantes:** Todos los libros, Leyendo ahora, Sin empezar, Terminados, Favoritos y
  colecciones propias. El panel lateral se puede contraer para dejar solo los iconos.
- **Búsqueda y orden:**
  - La búsqueda mira título, autor, serie y etiquetas, sin distinguir acentos.
  - Se puede ordenar por título, autor, leídos recientemente o añadidos recientemente.
- **Importación:** archivos o carpetas enteras, en segundo plano y sin duplicados.
  - Por defecto los libros se copian a `~/Documentos/D-Books`; se puede desactivar
    desde el menú.
  - También se pueden arrastrar libros a la estantería.
- **Datos de cada libro:** título, autores, serie, editorial, etiquetas, descripción,
  colecciones, tiempo leído y portada (propia, imagen elegida o encuadernación dibujada).
- **Carpeta de la biblioteca:** los libros copiados a mano en ella se añaden solos al
  arrancar. "Marcar como no leído" vuelve a empezar un libro.

## El lector

- **Tapa dura:** un libro sin empezar se abre cerrado. Su portada es la tapa, que gira
  rígida sobre el lomo hasta la guarda. Si se elige una tapa personalizada, la portada
  original queda dentro como primera página.
- **Libro abierto sobre la mesa:** a una o dos páginas, con tapas del color de la
  portada y cantos de papel que crecen o menguan según lo leído.
- **Paso de página:**
  - **Hoja doblada:** la esquina se puede arrastrar con el ratón y la hoja se pliega
    mostrando su reverso. También se anima sola con las teclas, los clics o la rueda.
  - Otras opciones: deslizar, fundido o sin animación, en tres velocidades.
  - Sonido de papel sintetizado, que se puede desactivar.
- **Temas de papel:** Día, Sepia y Noche. En el tema Noche se pueden oscurecer también
  las páginas de PDF y cómics.
- **Texto** (libros adaptables): fuente, tamaño, interlineado, márgenes, justificado y
  opción de mantener las fuentes del libro.
- **Subrayados y notas:** al seleccionar texto se puede copiar, subrayar en cuatro colores
  o anotar. La pestaña Notas los lista y los exporta a Markdown.
- **Navegación:**
  - Índice, marcadores, búsqueda con resaltado y enlaces internos (también en PDF).
  - Atrás y Adelante tras cada salto (Alt+flechas).
  - Barra de posición e ir a una página.
  - Pantalla completa (F11).
- **Posición guardada:** al volver a abrir un libro, sigue en la misma página.
- **Ritmo de lectura:** tiempo leído por libro y estimación del tiempo que falta.

## Formatos

| Tipo | Formatos |
|---|---|
| Libros electrónicos | EPUB 2/3, FB2 y FB2.ZIP, MOBI, AZW, AZW3 (KF8), PRC, PDB (sin DRM) |
| Páginas fijas | PDF (poppler), DjVu (libdjvulibre), CBZ, CBR, CB7, CBT |
| Documentos | TXT, Markdown, HTML, RTF, DOCX, ODT, CHM |

- **Archivos comprimidos:** RAR, 7z y TAR se leen con la libarchive del sistema, que se
  carga en tiempo de ejecución. Si no está, se usan las herramientas `7z`, `unar` o
  `unrar`.
- **DjVu:** usa la libdjvulibre del sistema, también cargada en tiempo de ejecución.
- **CHM:** necesita `7z`.

## Compilar

```bash
sudo apt install qt6-base-dev qt6-tools-dev libdtk6widget-dev libdtk6core-dev libdtk6gui-dev \
                 libpoppler-qt6-dev zlib1g-dev cmake g++ pkg-config
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build/dbooks                 # o: ./build/dbooks libro.epub
./build/dbooks --info libro.mobi   # metadatos e índice, sin abrir la ventana
```

Opcionales en tiempo de ejecución: `libarchive13`, `libdjvulibre21`, `7zip`.

## Paquete .deb

```bash
dpkg-buildpackage -us -uc -b             # deja el paquete en la carpeta de arriba
sudo apt install ../dbooks_*_amd64.deb
```

La versión del paquete sale de `debian/changelog`.

## Traducciones

```bash
for l in es zh_CN pt it fr; do lupdate -no-obsolete -locations none src -ts translations/dbooks_$l.ts; done
python3 translations/fill.py   # rellena los .ts desde la tabla del script
# o todo junto: translations/update.sh
```

## Ayudas para desarrollo

| Variable | Efecto |
|---|---|
| `DBOOKS_GRAB=<png>` | Guarda una captura de la ventana y sale |
| `DBOOKS_GRAB_DELAY=<ms>` | Retraso antes de la captura |
| `DBOOKS_GRAB_SIZE=WxH` | Tamaño de la ventana para la captura |
| `DBOOKS_TRIGGER="<acción>;<acción>"` | Lanza acciones antes de la captura |
| `DBOOKS_LANG`, `DBOOKS_THEME=light\|dark` | Fuerzan el idioma o el tema |
| `DBOOKS_RIBBON_TAB=<n>` | Muestra esa pestaña de la cinta |
| `DBOOKS_CURL=<0..1>` | Congela el doblado de página en ese punto |
| `DBOOKS_CURL_TOP=1` | Dobla desde la esquina superior |
| `DBOOKS_BOARD=<0..1>` | Congela el giro de la tapa |
| `DBOOKS_RIBBON=<0..1>` | Congela la cinta separadora al colocarla |
| `DBOOKS_SELECT=x1,y1,x2,y2` | Arrastra sobre el texto de la página derecha |
| `DBOOKS_CLICK=x,y` | Hace clic en la página derecha (enlaces, subrayados) |
| `DBOOKS_SELECT_BOOK=<título>` | Selecciona ese libro en la estantería |
| `DBOOKS_PROFILE=1` | Avisa de los capítulos que tardan en prepararse |

## Estructura

```
src/app/       aplicación, cinta, iconos propios
src/formats/   lectores de formatos (EPUB, FB2, MOBI, PDF, cómics, DjVu, CHM, texto, DOCX/ODT, ZIP)
src/library/   índice de la biblioteca, estantería, portadas, madera, diálogos
src/reader/    paginación, vista del libro con el paso de página, panel lateral, animación de apertura
```

Licencia: GPL-3.0-or-later.
