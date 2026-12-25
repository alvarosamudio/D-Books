<p align="center">
  <img src="data/icons/dbooks.svg" width="128" alt="">
</p>

<h1 align="center">D-Books</h1>

<p align="center">Biblioteca y lector de libros para Deepin, hecho con Qt 6 y DTK 6.</p>

<p align="center">
  <a href="https://github.com/alvarosamudio/D-Books/actions/workflows/ci.yml"><img src="https://github.com/alvarosamudio/D-Books/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
</p>

## Qué hace

- **Estantería** de madera (roble, nogal, cerezo, arce o ébano) o moderna, con los libros
  de frente o de lomo. Estantes para lo que estás leyendo, lo que no has empezado, lo
  terminado, favoritos y tus propias colecciones.
- **Un libro de verdad:** la tapa dura gira sobre el lomo, las hojas se doblan al arrastrar
  la esquina y, al pasar la última página, la contratapa cierra el libro. Una cinta marca
  dónde lo dejaste.
- **Portadas dibujadas** según el género para los libros que no traen la suya.
- **Lectura cómoda:** temas Día, Sepia y Noche, ajustes de texto, subrayados y notas
  (exportables a Markdown), marcadores, búsqueda y tiempo de lectura restante.
- **Seis idiomas:** inglés, español, chino simplificado, portugués, italiano y francés.

## Formatos

EPUB, FB2, MOBI/AZW3, PDF, DjVu, cómics (CBZ, CBR, CB7, CBT), TXT, Markdown, HTML, RTF,
DOCX, ODT y CHM, sin DRM. Para RAR, 7z, DjVu y CHM usa `libarchive13`, `libdjvulibre21`
o `7zip` si están instalados.

## Compilar

```bash
sudo apt install qt6-base-dev qt6-tools-dev libdtk6widget-dev libdtk6core-dev libdtk6gui-dev \
                 libpoppler-qt6-dev zlib1g-dev cmake g++ pkg-config
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j$(nproc)
./build/dbooks
```

- Paquete .deb: `dpkg-buildpackage -us -uc -b` (lo deja en la carpeta de arriba).
- Cada push a `main` compila el .deb en GitHub Actions y publica una release con la
  fecha como versión, con paquetes para amd64, arm64, riscv64 y loong64.
- Traducciones: `translations/update.sh`.

## Licencia

GPL-3.0-or-later.
