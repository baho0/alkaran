cmake_minimum_required(VERSION 3.12)
project(Alkaran)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# MAVSDK
find_package(MAVSDK REQUIRED)

# ── OpenCV (kamera + QR çözücü için zorunlu, REAL mode kullanılacaksa) ──
# Ubuntu: sudo apt install libopencv-dev
find_package(OpenCV QUIET)

# ── Gz Transport (Gazebo image topic abonesi için) ──
# Ubuntu/PX4 SITL: zaten kuruluyor (gz-harmonic veya gz-garden).
# Gazebo Garden = gz-transport12, Harmonic = gz-transport13.
# CMake'in bulamadığı durumda QUIET olduğu için sessiz fallback'a düşer.
find_package(gz-transport13 QUIET NAMES gz-transport13)
if(NOT gz-transport13_FOUND)
    find_package(gz-transport12 QUIET NAMES gz-transport12)
endif()
find_package(gz-msgs10 QUIET NAMES gz-msgs10)
if(NOT gz-msgs10_FOUND)
    find_package(gz-msgs9 QUIET NAMES gz-msgs9)
endif()

# Kaynak dosyaları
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

# ── REAL mode'u opsiyonel olarak etkinleştir ──
# OpenCV ve gz-transport ikisi de bulunduysa QRDetector::REAL aktif olur.
# Aksi takdirde sadece MOCK mode derlenir (kamera yokken de derlenebilir).
set(_QR_REAL_OK TRUE)
if(NOT OpenCV_FOUND)
    message(STATUS "[Alkaran] OpenCV bulunamadi → QRDetector REAL mode KAPALI")
    set(_QR_REAL_OK FALSE)
endif()
if(NOT (gz-transport13_FOUND OR gz-transport12_FOUND))
    message(STATUS "[Alkaran] gz-transport bulunamadi → QRDetector REAL mode KAPALI")
    set(_QR_REAL_OK FALSE)
endif()
if(NOT (gz-msgs10_FOUND OR gz-msgs9_FOUND))
    message(STATUS "[Alkaran] gz-msgs bulunamadi → QRDetector REAL mode KAPALI")
    set(_QR_REAL_OK FALSE)
endif()

if(_QR_REAL_OK)
    message(STATUS "[Alkaran] QRDetector REAL mode AKTIF (OpenCV + Gz Transport)")
    target_compile_definitions(${PROJECT_NAME} PRIVATE
        HAVE_OPENCV
        HAVE_GZ_TRANSPORT
    )
    target_include_directories(${PROJECT_NAME} PRIVATE ${OpenCV_INCLUDE_DIRS})
    target_link_libraries(${PROJECT_NAME} PRIVATE ${OpenCV_LIBS})

    if(gz-transport13_FOUND)
        target_link_libraries(${PROJECT_NAME} PRIVATE gz-transport13::gz-transport13)
    elseif(gz-transport12_FOUND)
        target_link_libraries(${PROJECT_NAME} PRIVATE gz-transport12::gz-transport12)
    endif()
    if(gz-msgs10_FOUND)
        target_link_libraries(${PROJECT_NAME} PRIVATE gz-msgs10::gz-msgs10)
    elseif(gz-msgs9_FOUND)
        target_link_libraries(${PROJECT_NAME} PRIVATE gz-msgs9::gz-msgs9)
    endif()
endif()

# config.json'i build dizinine kopyala
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/config.json
        ${CMAKE_BINARY_DIR}/config.json
)