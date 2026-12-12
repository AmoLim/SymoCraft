include_guard(GLOBAL)

function(symocraft_add_d3d12_backend)
    include(CheckIncludeFileCXX)
    check_include_file_cxx(d3d12.h SYMOCRAFT_D3D12_HEADERS)
    check_include_file_cxx(dxgi1_6.h SYMOCRAFT_DXGI_HEADERS)
    if(NOT SYMOCRAFT_D3D12_HEADERS OR NOT SYMOCRAFT_DXGI_HEADERS)
        message(FATAL_ERROR "Enabled D3D12 backend requires Windows SDK D3D12 and DXGI 1.6 headers.")
    endif()
    foreach(library IN ITEMS d3d12 dxgi dxguid)
        string(TOUPPER "${library}" key)
        find_library(SYMOCRAFT_${key}_LIBRARY NAMES ${library}
            HINTS "$ENV{WindowsSdkDir}/Lib/$ENV{WindowsSDKLibVersion}/um/x64"
            PATHS ENV LIB REQUIRED)
        list(APPEND native_libraries "${SYMOCRAFT_${key}_LIBRARY}")
    endforeach()
    add_library(symocraft_renderer_d3d12 STATIC
        src/backend/d3d12/d3d12_backend.cpp src/backend/d3d12/pipeline.cpp)
    target_include_directories(symocraft_renderer_d3d12 PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/backend/d3d12"
        "${SYMOCRAFT_REPOSITORY_ROOT}/game/modules/platform/src/graphics_bridge")
    target_link_libraries(symocraft_renderer_d3d12 PRIVATE
        symocraft_renderer_backend_contract symocraft_pipeline_contract symocraft_platform ${native_libraries})
    target_compile_features(symocraft_renderer_d3d12 PRIVATE cxx_std_20)
    target_compile_options(symocraft_renderer_d3d12 PRIVATE /W4 /utf-8)
    target_compile_definitions(symocraft_renderer_d3d12 PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    set_target_properties(symocraft_renderer_d3d12 PROPERTIES CXX_EXTENSIONS OFF)
endfunction()
