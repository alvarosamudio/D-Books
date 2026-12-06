cmake_minimum_required(VERSION 3.16)

# Date-based version (YYYY.MM.DD, UTC); override with -DDBOOKS_VERSION=....
if(NOT DBOOKS_VERSION OR DBOOKS_VERSION STREQUAL "")
    string(TIMESTAMP DBOOKS_VERSION "%Y.%m.%d" UTC)
endif()

project(dbooks VERSION ${DBOOKS_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(GNUInstallDirs)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Xml Concurrent Multimedia LinguistTools)
find_package(Dtk6 REQUIRED COMPONENTS Core Gui Widget)
find_package(ZLIB REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(POPPLER_QT6 REQUIRED IMPORTED_TARGET poppler-qt6)

add_executable(dbooks
    src/main.cpp
    src/mainwindow.cpp src/mainwindow.h
    src/app/application.cpp src/app/application.h
    src/app/icons.cpp src/app/icons.h
    src/app/ribbon.cpp src/app/ribbon.h
    src/formats/archive.cpp src/formats/archive.h
    src/formats/bookdocument.cpp src/formats/bookdocument.h
    src/formats/chm.cpp
    src/formats/comic.cpp
    src/formats/djvu.cpp
    src/formats/epub.cpp
    src/formats/fb2.cpp
    src/formats/mobi.cpp
    src/formats/office.cpp
    src/formats/pdf.cpp
    src/formats/plaintext.cpp
    src/formats/formats_p.h
    src/formats/zipreader.cpp src/formats/zipreader.h
    src/library/bookinfodialog.cpp src/library/bookinfodialog.h
    src/library/covers.cpp src/library/covers.h
    src/library/library.cpp src/library/library.h
    src/library/shelfview.cpp src/library/shelfview.h
    src/library/shelvespanel.cpp src/library/shelvespanel.h
    src/library/wood.cpp src/library/wood.h
    src/reader/bookribbon.cpp src/reader/bookribbon.h
    src/reader/bookview.cpp src/reader/bookview.h
    src/reader/openanimation.cpp src/reader/openanimation.h
    src/reader/pageprovider.cpp src/reader/pageprovider.h
    src/reader/pagesound.cpp src/reader/pagesound.h
    src/reader/readerpanel.cpp src/reader/readerpanel.h
    src/reader/readersettings.cpp src/reader/readersettings.h
    data/dbooks.qrc
)

target_include_directories(dbooks PRIVATE src src/app src/formats src/library src/reader)
target_compile_definitions(dbooks PRIVATE DBOOKS_VERSION="${PROJECT_VERSION}")
target_link_libraries(dbooks PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Xml Qt6::Concurrent Qt6::Multimedia
    Dtk6::Core Dtk6::Gui Dtk6::Widget
    ZLIB::ZLIB PkgConfig::POPPLER_QT6 ${CMAKE_DL_LIBS})

# English is the source language; the others are compiled into the binary.
set(DBOOKS_TS
    translations/dbooks_es.ts
    translations/dbooks_zh_CN.ts
    translations/dbooks_pt.ts
    translations/dbooks_it.ts
    translations/dbooks_fr.ts)
qt_add_lrelease(dbooks TS_FILES ${DBOOKS_TS} QM_FILES_OUTPUT_VARIABLE DBOOKS_QM)
qt_add_resources(dbooks "dbooks_translations" PREFIX "/dbooks/translations" BASE "${CMAKE_CURRENT_BINARY_DIR}" FILES ${DBOOKS_QM})

install(TARGETS dbooks RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/dbooks.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/icons/dbooks.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
