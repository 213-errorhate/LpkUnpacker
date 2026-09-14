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

add_executable(LpkUnpackerGUI WIN32
    src/gui_main.cpp
    src/lpk_unpacker.cpp
    src/md5.cpp
    third_party/miniz/miniz.c
)

target_include_directories(LpkUnpacker PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann
)

target_include_directories(LpkUnpackerGUI PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann
)

if(WIN32)
    target_link_libraries(LpkUnpackerGUI PRIVATE
        comctl32
        comdlg32
        user32
        gdi32
        shell32
        ole32
        uxtheme
    )
endif()

if(MSVC)
    target_compile_options(LpkUnpacker PRIVATE /utf-8)
    target_compile_options(LpkUnpackerGUI PRIVATE /utf-8)
endif()
