cmake_minimum_required(VERSION 3.12)
project(Clawssic C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wno-unused-parameter)

# Certainly library from sibling directory
set(CERTAINLY_DIR "${CMAKE_SOURCE_DIR}/../certainly")
add_subdirectory(${CERTAINLY_DIR} certainly_build)

add_application(Clawssic
    src/clawssic.c
    src/config.c
    src/chat.c
    src/http.c
    src/tool_files.c
    src/tool_applescript.c
    src/ui.c
    src/msglist.c
    src/clawssic.r
)

target_include_directories(Clawssic PRIVATE
    ${CERTAINLY_DIR}/include
    src
)

target_link_libraries(Clawssic certainly AppleScriptLib ObjectSupportLib AppearanceLib WindowsLib)
