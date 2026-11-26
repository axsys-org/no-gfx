cmake_minimum_required(VERSION 3.24)

# Metal 4 needs macOS/iOS 26. Must be decided before project().
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET AND NOT DEFINED ENV{MACOSX_DEPLOYMENT_TARGET})
    set(CMAKE_OSX_DEPLOYMENT_TARGET "26.0" CACHE STRING "Minimum OS version")
endif()

project(nogfx VERSION 0.1.0 LANGUAGES C CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(BUILD_SHARED_LIBS "Build nogfx as a shared library" ON)
option(NOGFX_BUILD_EXAMPLES "Build the C examples (also registered as tests)" ON)
option(NOGFX_BUILD_SHRINE_INPUT "Build libshrine_input_sdl (shrine/input.h on SDL3)" ON)
option(NOGFX_BUILD_SHRINE_FONT "Build libshrine_font_hb (shrine/font.h on HarfBuzz + HarfBuzz-GPU)" ON)
option(NOGFX_BUILD_DEMO "Build nogfx-text-demo (macOS; running it needs Xcode's Metal Toolchain)" ON)
option(NOGFX_DEMO_REQUIRE_SHADER "Fail the configure step when the demo's shader cannot be compiled" OFF)
set(SHRINE_TEST_FONT "$ENV{SHRINE_TEST_FONT}" CACHE FILEPATH "DejaVuSans.ttf, for the shrine font test")
set(SHRINE_TEST_VARIABLE_FONT "$ENV{SHRINE_TEST_VARIABLE_FONT}" CACHE FILEPATH "A variable font with a wght axis")
set(NOGFX_UPSTREAM_DIR "$ENV{NOGFX_UPSTREAM_DIR}" CACHE PATH "Checkout of sebbbi/NoGraphicsAPI")

if(NOT EXISTS "${NOGFX_UPSTREAM_DIR}/include/NoGraphicsAPI/NoGraphicsAPI.hpp")
    message(FATAL_ERROR
        "NOGFX_UPSTREAM_DIR ('${NOGFX_UPSTREAM_DIR}') is not a NoGraphicsAPI checkout. "
        "Pass -DNOGFX_UPSTREAM_DIR=/path/to/NoGraphicsAPI, or use `nix develop`, which sets it.")
endif()

# The upstream library is one translation unit per backend. It is compiled straight into nogfx (rather
# than via add_subdirectory) so that the result is a single self-contained libnogfx with only C symbols
# exported, in both the shared and the static configuration.
if(APPLE)
    if(CMAKE_OSX_DEPLOYMENT_TARGET AND CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "26.0")
        message(FATAL_ERROR "The Metal backend requires macOS or iOS 26 or newer")
    endif()
    enable_language(OBJCXX)
    set(nogfx_backend_source "${NOGFX_UPSTREAM_DIR}/src/NoGraphicsAPIMetal.mm")
    set(nogfx_backend_libs "-framework Metal" "-framework Foundation" "-framework QuartzCore")
    set(nogfx_pc_libs_private "-framework Metal -framework Foundation -framework QuartzCore -lc++")
else()
    find_package(Vulkan 1.4.357 REQUIRED)
    set(nogfx_backend_source "${NOGFX_UPSTREAM_DIR}/src/NoGraphicsAPI.cpp")
    set(nogfx_backend_libs Vulkan::Vulkan)
    set(nogfx_pc_libs_private "-lvulkan -lstdc++ -lm")
endif()

add_library(nogfx
    include/nogfx/nogfx.h
    src/nogfx.cpp
    ${nogfx_backend_source}
)
add_library(nogfx::nogfx ALIAS nogfx)

target_include_directories(nogfx
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${NOGFX_UPSTREAM_DIR}/include
        ${NOGFX_UPSTREAM_DIR}/src
)
target_link_libraries(nogfx PRIVATE ${nogfx_backend_libs})
target_compile_definitions(nogfx PRIVATE NOGFX_BUILD)
# Same language mode as upstream, plus -fno-strict-aliasing because the shim views C structs as their
# layout-identical C++ counterparts.
target_compile_options(nogfx PRIVATE -fno-exceptions -fno-rtti -fno-strict-aliasing)
set_target_properties(nogfx PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    OBJCXX_STANDARD 20
    OBJCXX_STANDARD_REQUIRED ON
    CXX_VISIBILITY_PRESET hidden
    OBJCXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    POSITION_INDEPENDENT_CODE ON
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
)
if(APPLE)
    set_source_files_properties(${nogfx_backend_source} PROPERTIES COMPILE_OPTIONS -fno-objc-arc)
endif()
if(BUILD_SHARED_LIBS)
    set(nogfx_pc_cflags "")
else()
    target_compile_definitions(nogfx PUBLIC NOGFX_STATIC)
    set(nogfx_pc_cflags "-DNOGFX_STATIC")
    # A static libnogfx.a still needs the C++ runtime and the backend libraries at the final link.
    if(APPLE)
        target_link_libraries(nogfx INTERFACE c++)
    else()
        target_link_libraries(nogfx INTERFACE stdc++ m)
    endif()
endif()

# shrine/input.h implemented on SDL3. A separate library so that nogfx itself never depends on SDL.
if(NOGFX_BUILD_SHRINE_INPUT)
    find_package(SDL3 3.4 CONFIG REQUIRED)
    add_library(shrine_input_sdl
        include/shrine/input.h
        include/shrine/input_sdl.h
        src/shrine_input_sdl.c
    )
    set(shrine_input_pc_libs "")
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        # macOS scroll events are read from AppKit directly: SDL drops their phases and momentum.
        enable_language(OBJC)
        target_sources(shrine_input_sdl PRIVATE src/shrine_input_cocoa.m)
        set_source_files_properties(src/shrine_input_cocoa.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
        target_link_libraries(shrine_input_sdl PRIVATE "-framework Cocoa")
        if(NOT BUILD_SHARED_LIBS)
            set(shrine_input_pc_libs "-framework Cocoa")
        endif()
    endif()
    add_library(nogfx::shrine_input_sdl ALIAS shrine_input_sdl)
    target_include_directories(shrine_input_sdl PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    # Public: input_sdl.h includes SDL's headers.
    target_link_libraries(shrine_input_sdl PUBLIC SDL3::SDL3)
    target_compile_options(shrine_input_sdl PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
    set_target_properties(shrine_input_sdl PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR}
    )
    install(TARGETS shrine_input_sdl
        EXPORT nogfxTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
    install(FILES include/shrine/input.h include/shrine/input_sdl.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/shrine)
    configure_file(cmake/shrine-input-sdl.pc.in ${CMAKE_CURRENT_BINARY_DIR}/shrine-input-sdl.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/shrine-input-sdl.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()

# shrine/font.h implemented on HarfBuzz + HarfBuzz-GPU. HarfBuzz stays a private dependency: the header
# exposes none of it.
if(NOGFX_BUILD_SHRINE_FONT)
    find_package(PkgConfig REQUIRED)
    # harfbuzz-gpu is the hb-gpu.h library; distributions often build HarfBuzz without it.
    pkg_check_modules(HARFBUZZ_GPU REQUIRED IMPORTED_TARGET "harfbuzz>=14.2" harfbuzz-gpu)
    add_library(shrine_font_hb
        include/shrine/font.h
        src/shrine_font_hb.c
    )
    add_library(nogfx::shrine_font_hb ALIAS shrine_font_hb)
    target_include_directories(shrine_font_hb PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(shrine_font_hb PRIVATE $<BUILD_INTERFACE:PkgConfig::HARFBUZZ_GPU> m)
    target_compile_options(shrine_font_hb PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
    set_target_properties(shrine_font_hb PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR}
    )
    if(BUILD_SHARED_LIBS)
        set(shrine_font_pc_requires "Requires.private: harfbuzz >= 14.2, harfbuzz-gpu")
    else()
        # A static archive leaves HarfBuzz to the consumer's final link.
        set(shrine_font_pc_requires "Requires: harfbuzz >= 14.2, harfbuzz-gpu")
        target_link_libraries(shrine_font_hb INTERFACE $<INSTALL_INTERFACE:${HARFBUZZ_GPU_LINK_LIBRARIES}>)
    endif()
    install(TARGETS shrine_font_hb
        EXPORT nogfxTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
    install(FILES include/shrine/font.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/shrine)
    configure_file(cmake/shrine-font-hb.pc.in ${CMAKE_CURRENT_BINARY_DIR}/shrine-font-hb.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/shrine-font-hb.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()

# The text demo: three scripts, zoomable, drawn with nogfx + shrine/font and driven by shrine/input.
# Metal only for now: the shader is HarfBuzz-GPU's MSL, compiled ahead of time to a metallib.
if(NOGFX_BUILD_DEMO AND APPLE AND NOGFX_BUILD_SHRINE_FONT AND NOGFX_BUILD_SHRINE_INPUT)
    set(demo_gen ${CMAKE_CURRENT_BINARY_DIR}/demo-gen)
    file(MAKE_DIRECTORY ${demo_gen})

    # The shader sources and format id come out of the font library itself, so they cannot drift.
    add_executable(shrine_shader_dump tools/shrine_shader_dump.c)
    target_link_libraries(shrine_shader_dump PRIVATE nogfx::shrine_font_hb)
    set_target_properties(shrine_shader_dump PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    set(demo_shader_sources
        ${demo_gen}/hb_gpu_vertex.msl.inc
        ${demo_gen}/hb_gpu_fragment.msl.inc
        ${demo_gen}/shader_format.h)
    add_custom_command(
        OUTPUT ${demo_shader_sources}
        COMMAND shrine_shader_dump msl ${demo_gen}
        DEPENDS shrine_shader_dump
        COMMENT "Writing HarfBuzz-GPU shader sources"
        VERBATIM)

    # demo.c may use nogfx/nogfx.h, shrine/input.h and shrine/font.h and nothing else. It is compiled
    # with only this project's include directory, so reaching for SDL or HarfBuzz would not compile.
    add_library(nogfx_demo_core OBJECT demo/demo.c ${demo_gen}/shader_format.h)
    target_include_directories(nogfx_demo_core PRIVATE include ${demo_gen})
    set_target_properties(nogfx_demo_core PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_compile_options(nogfx_demo_core PRIVATE -Wall -Wextra -Wpedantic -Werror)

    set(NOGFX_DEMO_FONT "${SHRINE_TEST_FONT}" CACHE FILEPATH "Demo font covering Latin and Arabic (DejaVuSans.ttf)")
    set(NOGFX_DEMO_FONT_DEVANAGARI "" CACHE FILEPATH "Demo font covering Devanagari (Lohit-Devanagari.ttf)")
    set(demo_data_dir ${CMAKE_INSTALL_FULL_DATADIR}/nogfx/demo)
    add_executable(nogfx-text-demo demo/main_sdl.c $<TARGET_OBJECTS:nogfx_demo_core>)
    target_include_directories(nogfx-text-demo PRIVATE demo)
    target_link_libraries(nogfx-text-demo PRIVATE nogfx::nogfx nogfx::shrine_input_sdl nogfx::shrine_font_hb m)
    target_compile_definitions(nogfx-text-demo PRIVATE
        DEMO_DEFAULT_SHADER="${demo_data_dir}/text.metallib"
        DEMO_DEFAULT_FONT="${NOGFX_DEMO_FONT}"
        DEMO_DEFAULT_FONT_DEVANAGARI="${NOGFX_DEMO_FONT_DEVANAGARI}")
    set_target_properties(nogfx-text-demo PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_compile_options(nogfx-text-demo PRIVATE -Wall -Wextra -Werror)
    install(TARGETS nogfx-text-demo RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

    # NoGraphicsAPI takes precompiled metallibs only, and only Xcode's Metal compiler makes them. It is
    # a separate Xcode download; without it everything above still builds, but there is no shader to run.
    # The build environment's SDK variables are cleared so xcrun resolves the real Xcode.
    set(NOGFX_XCRUN /usr/bin/xcrun CACHE FILEPATH "xcrun used to find Xcode's Metal compiler")
    set(demo_xcrun ${CMAKE_COMMAND} -E env --unset=SDKROOT --unset=DEVELOPER_DIR --unset=MACOSX_DEPLOYMENT_TARGET
        ${NOGFX_XCRUN} -sdk macosx)
    execute_process(COMMAND ${demo_xcrun} metal --version
        RESULT_VARIABLE demo_metal_missing OUTPUT_QUIET ERROR_VARIABLE demo_metal_error)
    if(demo_metal_missing)
        string(STRIP "${demo_metal_error}" demo_metal_error)
        set(demo_metal_message "nogfx-text-demo: no Metal compiler, so text.metallib is not built and the demo cannot run. "
            "Install it with `xcodebuild -downloadComponent MetalToolchain`. (${demo_metal_error})")
        if(NOGFX_DEMO_REQUIRE_SHADER)
            message(FATAL_ERROR ${demo_metal_message})
        endif()
        message(WARNING ${demo_metal_message})
    else()
        set(demo_metallib ${CMAKE_CURRENT_BINARY_DIR}/text.metallib)
        add_custom_command(
            OUTPUT ${demo_metallib}
            BYPRODUCTS ${demo_metallib}.air
            COMMAND ${demo_xcrun} metal -std=metal4.0 -target air64-apple-macos26.0 -Wall -I ${demo_gen}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/demo/text.metal -o ${demo_metallib}.air
            COMMAND ${demo_xcrun} metallib ${demo_metallib}.air -o ${demo_metallib}
            DEPENDS demo/text.metal ${demo_shader_sources}
            COMMENT "Compiling text.metal to a metallib"
            VERBATIM)
        add_custom_target(nogfx_demo_shader ALL DEPENDS ${demo_metallib})
        install(FILES ${demo_metallib} DESTINATION ${CMAKE_INSTALL_DATADIR}/nogfx/demo)
    endif()
endif()

if(NOGFX_BUILD_EXAMPLES)
    enable_testing()

    if(NOGFX_BUILD_SHRINE_FONT)
        add_library(shrine_font_header_c99 OBJECT tests/shrine_font_header_c99.c)
        target_include_directories(shrine_font_header_c99 PRIVATE include)
        set_target_properties(shrine_font_header_c99 PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
        target_compile_options(shrine_font_header_c99 PRIVATE -Wall -Wextra -Wpedantic -Werror)

        add_executable(shrine_font_test tests/shrine_font_test.c)
        target_link_libraries(shrine_font_test PRIVATE nogfx::shrine_font_hb)
        set_target_properties(shrine_font_test PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
        target_compile_options(shrine_font_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME shrine_font COMMAND shrine_font_test)
        # Needs real fonts; skipped (77) when SHRINE_TEST_FONT is not provided.
        set_tests_properties(shrine_font PROPERTIES
            SKIP_RETURN_CODE 77
            ENVIRONMENT "SHRINE_TEST_FONT=${SHRINE_TEST_FONT};SHRINE_TEST_VARIABLE_FONT=${SHRINE_TEST_VARIABLE_FONT}")
    endif()

    if(NOGFX_BUILD_SHRINE_INPUT)
        # The supplied header must stay strict C99 for consumers.
        add_library(shrine_header_c99 OBJECT tests/shrine_header_c99.c)
        target_include_directories(shrine_header_c99 PRIVATE include)
        set_target_properties(shrine_header_c99 PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
        target_compile_options(shrine_header_c99 PRIVATE -Wall -Wextra -Wpedantic -Werror)

        add_executable(shrine_input_test tests/shrine_input_test.c)
        target_link_libraries(shrine_input_test PRIVATE nogfx::shrine_input_sdl)
        set_target_properties(shrine_input_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
        target_compile_options(shrine_input_test PRIVATE -Wall -Wextra -Werror)
        add_test(NAME shrine_input COMMAND shrine_input_test)

        if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
            # Real AppKit scroll events, posted in-process to a hidden window.
            add_executable(shrine_input_cocoa_test tests/shrine_input_cocoa_test.m)
            target_link_libraries(shrine_input_cocoa_test PRIVATE nogfx::shrine_input_sdl "-framework Cocoa")
            target_compile_options(shrine_input_cocoa_test PRIVATE -fobjc-arc -Wall -Wextra -Werror)
            add_test(NAME shrine_input_cocoa COMMAND shrine_input_cocoa_test)
            set_tests_properties(shrine_input_cocoa PROPERTIES SKIP_RETURN_CODE 77)
        endif()

        # Interactive; built so it cannot rot, but not run as a test.
        add_executable(shrine_input_events examples/input_events.c)
        target_link_libraries(shrine_input_events PRIVATE nogfx::shrine_input_sdl)
        set_target_properties(shrine_input_events PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
        target_compile_options(shrine_input_events PRIVATE -Wall -Wextra -Werror)
    endif()

    # The public header must be valid strict C99 and valid C++.
    add_library(nogfx_header_c99 OBJECT tests/header_c99.c)
    target_link_libraries(nogfx_header_c99 PRIVATE nogfx::nogfx)
    set_target_properties(nogfx_header_c99 PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_compile_options(nogfx_header_c99 PRIVATE -Wall -Wextra -Wpedantic -Werror)

    add_library(nogfx_header_cxx OBJECT tests/header_cxx.cpp)
    target_link_libraries(nogfx_header_cxx PRIVATE nogfx::nogfx)
    target_compile_options(nogfx_header_cxx PRIVATE -Wall -Wextra -Wpedantic -Werror)

    add_executable(nogfx_headless examples/headless.c)
    target_link_libraries(nogfx_headless PRIVATE nogfx::nogfx)
    set_target_properties(nogfx_headless PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF LINKER_LANGUAGE C)
    target_compile_options(nogfx_headless PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME headless COMMAND nogfx_headless)
    # Build sandboxes and CI machines often have no usable GPU; the example then exits with 77.
    set_tests_properties(headless PROPERTIES SKIP_RETURN_CODE 77)
endif()

install(TARGETS nogfx
    EXPORT nogfxTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(DIRECTORY include/nogfx DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
# Shader-side support files (shared C/Slang root-struct types and the Slang prelude). Shaders are still
# written in Slang/HLSL-style code; only the host side is wrapped for C.
install(FILES
        ${NOGFX_UPSTREAM_DIR}/include/NoGraphicsAPI/shader.slang
        ${NOGFX_UPSTREAM_DIR}/include/NoGraphicsAPI/types.h
    DESTINATION ${CMAKE_INSTALL_DATADIR}/nogfx/shader/NoGraphicsAPI
)
install(FILES
        ${NOGFX_UPSTREAM_DIR}/LICENSE
        ${NOGFX_UPSTREAM_DIR}/THIRD_PARTY_NOTICES.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR}/NoGraphicsAPI
)

set(nogfx_pc_libs_private_final "")
if(NOT BUILD_SHARED_LIBS)
    set(nogfx_pc_libs_private_final "${nogfx_pc_libs_private}")
endif()
configure_file(cmake/nogfx.pc.in ${CMAKE_CURRENT_BINARY_DIR}/nogfx.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/nogfx.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

configure_package_config_file(
    cmake/nogfxConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/nogfxConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/nogfx
)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/nogfxConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
install(EXPORT nogfxTargets
    FILE nogfxTargets.cmake
    NAMESPACE nogfx::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/nogfx
)
install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/nogfxConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/nogfxConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/nogfx
)
