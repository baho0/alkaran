cmake_minimum_required(VERSION 3.12)
project(Alkaran)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# MAVSDK paketini bul
find_package(MAVSDK REQUIRED)

# Kaynak dosyaları ekle
file(GLOB_RECURSE SRC_FILES CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_SOURCE_DIR}/main.cpp"
)

file(GLOB_RECURSE HEADER_FILES CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/src/*.h"
)

add_executable(${PROJECT_NAME}
    ${SRC_FILES}
    ${HEADER_FILES}
)

target_link_libraries(${PROJECT_NAME}
    PRIVATE
        MAVSDK::mavsdk
)

# Fotograflara GPS EXIF gommek icin exiv2 (zorunlu degil).
# Yoksa fotograflar yine cekilip kaydedilir, sadece geotag atlanir.
# Raspberry Pi OS: sudo apt install libexiv2-dev
find_package(exiv2 QUIET)
if(exiv2_FOUND)
    target_compile_definitions(${PROJECT_NAME} PRIVATE ALKARAN_HAVE_EXIV2)
    target_link_libraries(${PROJECT_NAME} PRIVATE Exiv2::exiv2lib)
    message(STATUS "exiv2 bulundu - fotograflara GPS EXIF gomulecek")
else()
    message(WARNING
        "exiv2 bulunamadi - fotograflar kaydedilir ama GPS EXIF GOMULMEZ. "
        "Etkinlestirmek icin: sudo apt install libexiv2-dev")
endif()

# USB (UVC) kameradan gelen ham YUYV karelerini JPEG'e cevirmek icin libjpeg
# (zorunlu degil). Kamera MJPEG verebiliyorsa - cogu USB kamera verir - kare
# zaten JPEG gelir ve bu kutuphaneye hic dokunulmaz. Yalnizca YUYV'ye dusuldugu
# durumda gerekir; yoksa camera.type "usb" iken YUYV-only bir kamera calismaz.
# Raspberry Pi OS: sudo apt install libjpeg-dev
find_package(JPEG QUIET)
if(JPEG_FOUND)
    target_compile_definitions(${PROJECT_NAME} PRIVATE ALKARAN_HAVE_JPEG)
    target_include_directories(${PROJECT_NAME} PRIVATE ${JPEG_INCLUDE_DIRS})
    target_link_libraries(${PROJECT_NAME} PRIVATE ${JPEG_LIBRARIES})
    message(STATUS "libjpeg bulundu - YUYV veren USB kameralar da desteklenir")
else()
    message(WARNING
        "libjpeg bulunamadi - USB kamera yalnizca MJPEG verebiliyorsa calisir, "
        "YUYV-only kameralar desteklenmez. Etkinlestirmek icin: sudo apt install libjpeg-dev")
endif()

# Yuk birakma servolari icin GPIO kutuphanesi (zorunlu degil).
# lgpio Pi 5 dahil tum modellerde calisir ve root gerektirmez (gpio grubu yeter);
# pigpio yalnizca Pi 4 ve oncesinde calisir ve root ister. Ikisi de yoksa proje
# derlenir ama "drop" komutu servoyu HAREKET ETTIRMEZ, hata dondurur.
# Raspberry Pi OS: sudo apt install liblgpio-dev
find_library(LGPIO_LIBRARY NAMES lgpio)
find_path(LGPIO_INCLUDE_DIR NAMES lgpio.h)
find_library(PIGPIO_LIBRARY NAMES pigpio)
find_path(PIGPIO_INCLUDE_DIR NAMES pigpio.h)

if(LGPIO_LIBRARY AND LGPIO_INCLUDE_DIR)
    target_compile_definitions(${PROJECT_NAME} PRIVATE ALKARAN_HAVE_LGPIO)
    target_include_directories(${PROJECT_NAME} PRIVATE ${LGPIO_INCLUDE_DIR})
    target_link_libraries(${PROJECT_NAME} PRIVATE ${LGPIO_LIBRARY})
    message(STATUS "lgpio bulundu - yuk birakma servolari etkin")
elseif(PIGPIO_LIBRARY AND PIGPIO_INCLUDE_DIR)
    target_compile_definitions(${PROJECT_NAME} PRIVATE ALKARAN_HAVE_PIGPIO)
    target_include_directories(${PROJECT_NAME} PRIVATE ${PIGPIO_INCLUDE_DIR})
    target_link_libraries(${PROJECT_NAME} PRIVATE ${PIGPIO_LIBRARY} rt)
    message(STATUS "pigpio bulundu - yuk birakma servolari etkin "
                   "(root gerekir, Raspberry Pi 5 desteklenmez)")
else()
    message(WARNING
        "lgpio/pigpio bulunamadi - 'drop' komutu kabul edilir ama SERVO HAREKET ETMEZ. "
        "Etkinlestirmek icin: sudo apt install liblgpio-dev")
endif()

find_package(Threads REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE Threads::Threads)

add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/config.json
        ${CMAKE_BINARY_DIR}/config.json
)