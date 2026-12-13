cmake_minimum_required(VERSION 3.22)
project(kpidash C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# LVGL expects lv_conf.h next to the lvgl folder or via include path
set(LV_CONF_PATH "${CMAKE_SOURCE_DIR}/lv_conf.h" CACHE STRING "Path to lv_conf.h")
add_compile_definitions(LV_CONF_PATH=${LV_CONF_PATH})

# TESTS_ONLY=ON: build only the unit test targets (no LVGL/DRM required).
# Use this for native (x86_64) CI; use the full build for cross-compiled Pi targets.
option(TESTS_ONLY "Build unit tests only — skip dashboard binary and LVGL/DRM deps" OFF)

find_package(PkgConfig REQUIRED)

if(NOT TESTS_ONLY)
    pkg_check_modules(DRM REQUIRED libdrm)
    pkg_check_modules(PNG REQUIRED libpng)
endif()

pkg_check_modules(CJSON REQUIRED libcjson)

# hiredis: prefer CMake config (Trixie libhiredis-dev 1.x);
# fall back to pkg-config for Ubuntu 22.04 dev hosts (0.14.x, no cmake config).
find_package(hiredis QUIET CONFIG)
if(NOT TARGET hiredis::hiredis)
    pkg_check_modules(HIREDIS REQUIRED hiredis)
    add_library(hiredis::hiredis INTERFACE IMPORTED GLOBAL)
    target_include_directories(hiredis::hiredis INTERFACE ${HIREDIS_INCLUDE_DIRS})
    target_link_libraries(hiredis::hiredis INTERFACE ${HIREDIS_LIBRARIES})
    if(HIREDIS_LIBRARY_DIRS)
        target_link_directories(hiredis::hiredis INTERFACE ${HIREDIS_LIBRARY_DIRS})
    endif()
    message(STATUS "hiredis: using pkg-config (${HIREDIS_VERSION})")
endif()

# --- libkdash (WI #2244) ---------------------------------------------------
# kdashdata's shared C consumer library. kpidash links the PURE CORE only:
# kdash_core has no Redis, no sockets and no ambient clock, so it costs this
# build nothing but libm — the I/O shell (`kdash`) is deliberately not linked,
# because kpidash has its own hiredis layer and is not migrating it here.
#
# This is added BEFORE the TESTS_ONLY return on purpose. src/registry.c calls
# kdash_apttemps_band(), and registry.c is compiled into five of the unit-test
# targets, so the tests-only configuration needs it just as much as the
# dashboard does.
#
# Consequence, and it is a real change to a documented property: `just check`
# now needs ONE submodule where it previously needed none. The gate recipes
# init it themselves so a clean clone still passes in one command, and the
# property that actually matters — no Pi, no sysroot, no LVGL — is unchanged.
# lib/lvgl stays uninitialised for a tests-only build.
#
# hiredis::hiredis is already an IMPORTED GLOBAL target by this point;
# kdashdata guards its own creation with `if(NOT TARGET hiredis::hiredis)`, so
# it sees ours and does not redefine it. KDASH_BUILD_EXAMPLES and
# KDASH_BUILD_TESTS default OFF when kdashdata is not the top-level project,
# keeping kdash_dump and its ctest registrations out of this build.
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/lib/kdashdata/CMakeLists.txt")
    message(FATAL_ERROR
        "lib/kdashdata is empty. Run: git submodule update --init lib/kdashdata")
endif()
add_subdirectory(lib/kdashdata)

enable_testing()

if(TESTS_ONLY)
    add_subdirectory(tests)
    return()
endif()

# LVGL's DRM driver includes <drm.h> — make libdrm headers available
include_directories(${DRM_INCLUDE_DIRS} ${PNG_INCLUDE_DIRS})

add_subdirectory(lib/lvgl)

# Build-time version header: embeds `git describe` + build date so the running
# binary self-reports what it was built from (deploy-drift visibility, WI #119).
# Generated once at configure time (so it exists for IDEs / first build) and
# regenerated on every build via the kpidash_version target below.
set(KPIDASH_VERSION_HEADER ${CMAKE_BINARY_DIR}/generated/kpidash_version.h)
execute_process(COMMAND ${CMAKE_COMMAND}
    -DSRC_DIR=${CMAKE_SOURCE_DIR}
    -DOUT=${KPIDASH_VERSION_HEADER}
    -P ${CMAKE_SOURCE_DIR}/cmake/gen_version.cmake)
add_custom_target(kpidash_version
    BYPRODUCTS ${KPIDASH_VERSION_HEADER}
    COMMAND ${CMAKE_COMMAND}
        -DSRC_DIR=${CMAKE_SOURCE_DIR}
        -DOUT=${KPIDASH_VERSION_HEADER}
        -P ${CMAKE_SOURCE_DIR}/cmake/gen_version.cmake
    COMMENT "Generating kpidash_version.h"
    VERBATIM)

add_executable(kpidash
    src/main.c
    src/registry.c
    src/config.c
    src/redis.c
    src/hosthist.c
    src/hostcols.c
    src/screenshot.c
    src/bmp_write.c
    src/status.c
    src/memstat.c
    src/logfilter.c
    src/admitted.c
    src/ui.c
    src/widgets/host_columns.c
    src/widgets/status_bar.c
    src/widgets/dev_grid.c
    src/widgets/dev_textsize.c
    src/widgets/service_card.c
    src/svclayout.c
    src/atstate.c
    src/widgets/apt_temps_card.c
    src/widgets/net_card.c
    src/netstate.c
    src/nasstate.c
    src/widgets/nas_card.c
    src/wxstate.c
    src/widgets/weather_card.c
    src/limstate.c
    src/widgets/limits_card.c
    src/kkstate.c
    src/widgets/korg_klams_card.c
    src/calstate.c
    src/widgets/calendar_card.c
    src/agstate.c
    src/widgets/agents_card.c
    src/altair.c
    src/pdp8.c
    src/tape.c
    src/sigpanel.c
    src/lampmach.c
    src/widgets/lamp_panel.c
    src/icons.c
    fonts/lv_font_montserrat_bold_14.c
    fonts/lv_font_montserrat_bold_16.c
    fonts/lv_font_montserrat_bold_20.c
    fonts/lv_font_montserrat_bold_24.c
    fonts/lv_font_montserrat_bold_28.c
    fonts/lv_font_montserrat_bold_36.c
    fonts/lv_font_montserrat_bold_48.c
    fonts/lv_font_montserrat_bold_96_digits.c
    fonts/lv_font_montserrat_bold_72_digits.c
    fonts/lv_font_icons_56.c
)

target_include_directories(kpidash PRIVATE
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/fonts
    ${CMAKE_BINARY_DIR}/generated
    ${DRM_INCLUDE_DIRS}
    ${CJSON_INCLUDE_DIRS}
)

# Regenerate the version header before each kpidash build.
add_dependencies(kpidash kpidash_version)

target_link_libraries(kpidash
    kdash_core  # WI #2244: the apartment-temperature band; WI #4609: claude:limits; WI #4613: korg pulse, klams status
    lvgl
    hiredis::hiredis
    ${DRM_LIBRARIES}
    ${CJSON_LIBRARIES}
    ${PNG_LIBRARIES}
    pthread
    m  # WI #4523: hosthist.c uses floor()
)

target_compile_options(kpidash PRIVATE -Wall -Wextra -Wno-unused-parameter)

# Enable custom font guard macros (lv_font_conv wraps each file in #if LV_FONT_xxx)
target_compile_definitions(kpidash PRIVATE
    LV_FONT_MONTSERRAT_BOLD_14=1
    LV_FONT_MONTSERRAT_BOLD_16=1
    LV_FONT_MONTSERRAT_BOLD_20=1
    LV_FONT_MONTSERRAT_BOLD_24=1
    LV_FONT_MONTSERRAT_BOLD_28=1
    LV_FONT_MONTSERRAT_BOLD_36=1
    LV_FONT_MONTSERRAT_BOLD_48=1
    LV_FONT_MONTSERRAT_BOLD_96_DIGITS=1
    LV_FONT_MONTSERRAT_BOLD_72_DIGITS=1
    LV_FONT_ICONS_56=1
)

# Cross-linking against a Trixie sysroot (glibc 2.38) from an Ubuntu 22.04
# host (glibc 2.35): shared libs like libdrm reference GLIBC_2.38 symbols
# that the host linker's stub libc doesn't define. Allow these at link time —
# they will resolve correctly at runtime on the Pi.
target_link_options(kpidash PRIVATE -Wl,--allow-shlib-undefined)

# Deploy to Pi: cmake --build build-pi --target deploy
add_custom_target(deploy
    COMMAND ssh ken@rpi53 "sudo systemctl stop kpidash"
    COMMAND scp ${CMAKE_BINARY_DIR}/kpidash ken@rpi53:~/kpidash
    COMMAND ssh ken@rpi53 "sudo systemctl start kpidash"
    DEPENDS kpidash
    COMMENT "Deploying kpidash to rpi53"
)

# Sprint 006 (T039/T040): native mockup binary for offline visual review.
# Built only on native dev hosts (not cross-compile, not TESTS_ONLY).
if(NOT CMAKE_CROSSCOMPILING)
    add_executable(kpidash-mockup src/mockup_main.c)
    target_include_directories(kpidash-mockup PRIVATE
        ${CMAKE_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/src
    )
    target_compile_options(kpidash-mockup PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_subdirectory(tests)

