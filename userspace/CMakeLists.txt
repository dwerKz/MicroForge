cmake_minimum_required(VERSION 3.16)
project(microforge_apps C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON) # POSIX/GNU extensions (strdup, clock_gettime, dprintf)

if(NOT DEFINED MICROFORGE_UAPI_DIR)
    set(MICROFORGE_UAPI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../drivers/include/uapi")
endif()

add_compile_options(-Wall -Wextra -Werror -O2 -D_GNU_SOURCE)

add_library(mfcommon STATIC
    libmfcommon/mfcommon.c
)
target_include_directories(mfcommon PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/libmfcommon
    ${MICROFORGE_UAPI_DIR}
)

foreach(app mfsensor mfgpio mfhealth mfdiag mflog)
    add_executable(${app} ${app}/${app}.c)
    target_link_libraries(${app} PRIVATE mfcommon)
    install(TARGETS ${app} RUNTIME DESTINATION bin)
endforeach()

install(TARGETS mfcommon ARCHIVE DESTINATION lib)
install(FILES libmfcommon/mfcommon.h DESTINATION include/microforge)
