cmake_minimum_required(VERSION 3.22)
project(MatCAD VERSION 0.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(MATCAD_BUILD_PYTHON "Build pybind11 Python bindings (_matcad_core)" ON)
option(MATCAD_BUILD_TESTS "Build C++ unit tests and benchmark CLI" ON)

find_package(Vulkan REQUIRED)
find_package(Threads REQUIRED)

# Compile GLSL 450 shaders to SPIR-V at build time using glslc or glslangValidator
find_program(GLSLC_EXECUTABLE NAMES glslc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
find_program(GLSLANG_EXECUTABLE NAMES glslangValidator HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")

if(NOT GLSLC_EXECUTABLE AND NOT GLSLANG_EXECUTABLE)
    message(FATAL_ERROR "Neither glslc nor glslangValidator found. Install Vulkan SDK or glslc.")
endif()

set(MATCAD_SPV_DIR "${CMAKE_BINARY_DIR}/shaders/spv")
file(MAKE_DIRECTORY "${MATCAD_SPV_DIR}")

set(GLSL_SHADERS
    pbr_forward.vert
    pbr_forward.frag
    depth_prepass.vert
    wireframe.vert
    wireframe.frag
    selection_overlay.vert
    selection_overlay.frag
    grid.vert
    grid.frag
    tonemap.vert
    tonemap.frag
)

set(SPV_OUTPUTS "")
foreach(SHADER ${GLSL_SHADERS})
    set(SRC "${CMAKE_SOURCE_DIR}/shaders/glsl/${SHADER}")
    set(DST "${MATCAD_SPV_DIR}/${SHADER}.spv")
    if(GLSLC_EXECUTABLE)
        add_custom_command(
            OUTPUT "${DST}"
            COMMAND "${GLSLC_EXECUTABLE}" -O "${SRC}" -o "${DST}"
            DEPENDS "${SRC}"
            COMMENT "Compiling Vulkan SPIR-V shader ${SHADER}"
            VERBATIM
        )
    else()
        add_custom_command(
            OUTPUT "${DST}"
            COMMAND "${GLSLANG_EXECUTABLE}" -V "${SRC}" -o "${DST}"
            DEPENDS "${SRC}"
            COMMENT "Compiling Vulkan SPIR-V shader ${SHADER}"
            VERBATIM
        )
    endif()
    list(APPEND SPV_OUTPUTS "${DST}")
endforeach()

add_custom_target(matcad_shaders ALL DEPENDS ${SPV_OUTPUTS})

# Copy HLSL shaders alongside build output for DirectX 12 on Windows
file(COPY "${CMAKE_SOURCE_DIR}/shaders/hlsl" DESTINATION "${CMAKE_BINARY_DIR}/shaders")

# Core C++20 Library (Math, Mesh, BVH, Scene, Ops, I/O, Vulkan + DirectX 12 RHI)
add_library(matcad_core STATIC
    cpp/src/math.cpp
    cpp/src/thread_pool.cpp
    cpp/src/mesh.cpp
    cpp/src/bvh.cpp
    cpp/src/scene.cpp
    cpp/src/ops.cpp
    cpp/src/modeling.cpp
    cpp/src/gpu_overlay.cpp
    cpp/src/io_obj.cpp
    cpp/src/io_stl.cpp
    cpp/src/io_gltf.cpp
    cpp/src/io_async.cpp
    cpp/src/render/vulkan_backend.cpp
    cpp/src/render/d3d12_backend.cpp
    cpp/src/render/viewport_renderer.cpp
)

add_dependencies(matcad_core matcad_shaders)
target_include_directories(matcad_core PUBLIC "${CMAKE_SOURCE_DIR}/cpp/include")
target_compile_definitions(matcad_core PUBLIC
    MATCAD_SHADER_DIR="${CMAKE_BINARY_DIR}/shaders"
)
target_link_libraries(matcad_core PUBLIC Vulkan::Vulkan Threads::Threads)

if(WIN32)
    target_compile_definitions(matcad_core PRIVATE VK_USE_PLATFORM_WIN32_KHR)
    target_link_libraries(matcad_core PUBLIC d3d12 dxgi d3dcompiler)
endif()

if(MSVC)
    target_compile_options(matcad_core PRIVATE /W4 /permissive- /EHsc)
else()
    target_compile_options(matcad_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Python pybind11 extension module (_matcad_core)
if(MATCAD_BUILD_PYTHON)
    find_package(Python3 COMPONENTS Interpreter Development.Module REQUIRED)
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" -m pybind11 --cmakedir
        OUTPUT_VARIABLE PYBIND11_CMAKE_DIR
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE PYBIND11_RES
    )
    if(PYBIND11_RES EQUAL 0 AND EXISTS "${PYBIND11_CMAKE_DIR}")
        list(APPEND CMAKE_PREFIX_PATH "${PYBIND11_CMAKE_DIR}")
    endif()
    find_package(pybind11 CONFIG REQUIRED)

    pybind11_add_module(_matcad_core cpp/src/bindings/py_module.cpp)
    target_link_libraries(_matcad_core PRIVATE matcad_core)
    set_target_properties(_matcad_core PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/python/matcad"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/python/matcad"
    )
    # Also ensure multi-config generators (Visual Studio / MSVC) place the .pyd directly in python/matcad
    foreach(CFG DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
        set_target_properties(_matcad_core PROPERTIES
            LIBRARY_OUTPUT_DIRECTORY_${CFG} "${CMAKE_SOURCE_DIR}/python/matcad"
            RUNTIME_OUTPUT_DIRECTORY_${CFG} "${CMAKE_SOURCE_DIR}/python/matcad"
        )
    endforeach()
endif()

# C++ Tests & Headless Benchmark CLI
if(MATCAD_BUILD_TESTS)
    enable_testing()

    add_executable(matcad_tests cpp/tests/test_core.cpp)
    target_link_libraries(matcad_tests PRIVATE matcad_core)
    add_test(NAME matcad_core_tests COMMAND matcad_tests)

    add_executable(matcad_bench cpp/tests/matcad_bench.cpp)
    target_link_libraries(matcad_bench PRIVATE matcad_core)
endif()
