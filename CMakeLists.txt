cmake_minimum_required(VERSION 3.16)

project(LpkUnpacker LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(LpkUnpacker
    main.cpp
    src/lpk_unpacker.cpp
    src/md5.cpp
    third_party/miniz/miniz.c
)

option(BUILD_GUI "Build the Qt desktop application" ON)
if(BUILD_GUI)
list(APPEND CMAKE_PREFIX_PATH "${CMAKE_CURRENT_SOURCE_DIR}/.qt-sdk/6.8.3/msvc2022_64")
find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent)
qt_add_executable(LpkUnpackerGUI WIN32
    src/qt_main.cpp
    src/lpk_unpacker.cpp
    src/md5.cpp
    third_party/miniz/miniz.c
)

target_link_libraries(LpkUnpackerGUI PRIVATE Qt6::Widgets Qt6::Concurrent)
option(LPK_UI_TEST "Build the Qt interface smoke test" OFF)
if(LPK_UI_TEST)
    add_executable(UiSmoke tests/ui_smoke.cpp src/lpk_unpacker.cpp src/md5.cpp third_party/miniz/miniz.c)
    target_include_directories(UiSmoke PRIVATE src third_party/miniz third_party/nlohmann)
    target_link_libraries(UiSmoke PRIVATE Qt6::Widgets Qt6::Concurrent)
    if(MSVC)
        target_compile_options(UiSmoke PRIVATE /utf-8)
    endif()
endif()
if(WIN32)
    add_custom_command(TARGET LpkUnpackerGUI POST_BUILD
        COMMAND "$<TARGET_FILE_DIR:Qt6::Core>/windeployqt.exe" --no-translations
                --no-compiler-runtime "$<TARGET_FILE:LpkUnpackerGUI>" VERBATIM)
endif()
endif()

target_include_directories(LpkUnpacker PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann
)

if(BUILD_GUI)
target_include_directories(LpkUnpackerGUI PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann
)

endif()

if(MSVC)
    target_compile_options(LpkUnpacker PRIVATE /utf-8)
    if(BUILD_GUI)
        target_compile_options(LpkUnpackerGUI PRIVATE /utf-8)
    endif()
endif()
