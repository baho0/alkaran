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

find_package(Threads REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE Threads::Threads)

add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/config.json
        ${CMAKE_BINARY_DIR}/config.json
)