# PicoPub -- an ebook reader for the PicoCalc: EPUB, plain text and HTML.
cmake_minimum_required(VERSION 3.13)
set(CMAKE_C_STANDARD 11)
set(PICO_BOARD pico2_w CACHE STRING "Board type")
include(pico_sdk_import.cmake)
project(picopub C CXX ASM)
pico_sdk_init()

set(MODULES ${CMAKE_CURRENT_LIST_DIR}/modules)
set(DRV ${MODULES}/picocalc-text-starter/drivers)
set(MINIZ ${MODULES}/miniz)
include(${MODULES}/picocalc-extras/picker/picker.cmake)
include(${MODULES}/picocalc-extras/fatfs/fatfs.cmake)
picocalc_fatfs(${MODULES}/picocalc-text-starter)	# the SD card, with FatFs

add_executable(picopub
    src/main.c src/reader.c src/layout.c src/rfonts.c
    src/book.c src/text.c src/foldtab.c src/html.c src/conv.c src/epub.c src/pf_fatfs.c
    ${MINIZ}/miniz.c ${MINIZ}/miniz_tinfl.c ${MINIZ}/miniz_zip.c
    ${MODULES}/picocalc-extras/screenshot/lcdshot.c
    ${DRV}/font-5x10.c ${DRV}/font-8x10.c
    ${DRV}/keyboard.c ${DRV}/lcd.c ${DRV}/southbridge.c
)
target_include_directories(picopub PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/src
    ${MINIZ}
    ${MODULES}/picocalc-extras/screenshot
    ${MODULES}/picocalc-text-starter
    ${DRV}
    ${MODULES}/picocalc-shell/include)
# miniz: reading zip files only
target_compile_definitions(picopub PRIVATE PICO_MALLOC_PANIC=0
    MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_DEFLATE_APIS MINIZ_NO_ARCHIVE_WRITING_APIS)
pico_set_program_name(picopub "picopub")
pico_enable_stdio_uart(picopub 0)
pico_enable_stdio_usb(picopub 0)
target_link_libraries(picopub picocalc_picker picocalc_fs
    pico_stdlib hardware_gpio hardware_i2c hardware_spi hardware_pio hardware_watchdog
    hardware_powman)
pico_add_extra_outputs(picopub)
