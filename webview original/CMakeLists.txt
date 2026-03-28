cmake_minimum_required(VERSION 3.10)
project(splicerr)

include(CheckIncludeFile)
include(CheckFunctionExists)

set(SDK_PATH ${CMAKE_CURRENT_SOURCE_DIR}/sdk)
set(WDL_PATH ${CMAKE_CURRENT_SOURCE_DIR}/WDL)
set(SPLICERR_EMBED_CPP "${SPLICERR_EMBED_CPP}" CACHE FILEPATH "Generated embedded Splicerr app source")

if (NOT SPLICERR_EMBED_CPP AND REAPER_REACT_EMBED_CPP)
    set(SPLICERR_EMBED_CPP "${REAPER_REACT_EMBED_CPP}")
endif()

if (NOT SPLICERR_EMBED_CPP)
    set(SPLICERR_EMBED_CPP "${CMAKE_BINARY_DIR}/generated/embedded_splicerr.cpp")
endif()

if (NOT EXISTS "${SPLICERR_EMBED_CPP}")
    message(FATAL_ERROR "Embedded Splicerr source not found: ${SPLICERR_EMBED_CPP}")
endif()

include_directories(${CMAKE_CURRENT_SOURCE_DIR})
include_directories(${SDK_PATH})
include_directories(${WDL_PATH})
include_directories(${WDL_PATH}/swell)

set(SOURCES
    ${SPLICERR_EMBED_CPP}
    bridge.cpp
    reagit_backend.cpp
    splicerr_runtime_test.cpp
    main.mm
    api.mm
    helpers.mm
    webview_win.cpp
    webview_darwin.mm
    globals.mm
)

if (WIN32)
    list(APPEND SOURCES resources.rc)
endif()

add_library(reaper_splicerr MODULE ${SOURCES})
add_library(reaper_splicerr_debug MODULE ${SOURCES})
target_compile_features(reaper_splicerr PRIVATE cxx_std_20)
target_compile_features(reaper_splicerr_debug PRIVATE cxx_std_20)
target_compile_definitions(reaper_splicerr_debug PRIVATE ENABLE_LOG)

if(APPLE)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(EMBED_INPUT_DIR ${CMAKE_SOURCE_DIR}/res)
    set(EMBED_OUT_H ${CMAKE_BINARY_DIR}/embedded_resources.h)
    set(EMBED_OUT_CPP ${CMAKE_BINARY_DIR}/embedded_resources.cpp)
    add_custom_command(
        OUTPUT ${EMBED_OUT_H} ${EMBED_OUT_CPP}
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/compile_resources.py ${EMBED_INPUT_DIR} ${EMBED_OUT_H} ${EMBED_OUT_CPP}
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/compile_resources.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Embedding PNG resources (macOS) from ${EMBED_INPUT_DIR}"
    )
    add_custom_target(embed_res_mac ALL DEPENDS ${EMBED_OUT_H} ${EMBED_OUT_CPP})
    include_directories(${CMAKE_BINARY_DIR})
    target_sources(reaper_splicerr PRIVATE ${EMBED_OUT_CPP})
    target_sources(reaper_splicerr_debug PRIVATE ${EMBED_OUT_CPP})
    add_dependencies(reaper_splicerr embed_res_mac)
    add_dependencies(reaper_splicerr_debug embed_res_mac)
    set(SWELL_STUB ${CMAKE_SOURCE_DIR}/WDL/swell/swell-modstub.mm)
    target_sources(reaper_splicerr PRIVATE ${SWELL_STUB})
    target_sources(reaper_splicerr_debug PRIVATE ${SWELL_STUB})
    target_compile_definitions(reaper_splicerr PRIVATE SWELL_PROVIDED_BY_APP)
    target_compile_definitions(reaper_splicerr_debug PRIVATE SWELL_PROVIDED_BY_APP)
    set_target_properties(reaper_splicerr PROPERTIES
        OUTPUT_NAME "reaper_splicerr"
        SUFFIX ".dylib"
        BUNDLE FALSE
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64")
    find_library(COCOA_LIBRARY Cocoa)
    find_library(WEBKIT_LIBRARY WebKit)
    target_link_libraries(reaper_splicerr ${COCOA_LIBRARY} ${WEBKIT_LIBRARY})
    target_link_options(reaper_splicerr PRIVATE "LINKER:-exported_symbol,_ReaperPluginEntry")
    target_compile_definitions(reaper_splicerr PRIVATE GA_PARENT=1)
    target_compile_definitions(reaper_splicerr PRIVATE GA_ROOT=2)
    target_compile_definitions(reaper_splicerr PRIVATE GA_ROOTOWNER=3)

    set_target_properties(reaper_splicerr_debug PROPERTIES
        OUTPUT_NAME "reaper_splicerr_debug"
        SUFFIX ".dylib"
        BUNDLE FALSE
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO)
    target_link_libraries(reaper_splicerr_debug ${COCOA_LIBRARY} ${WEBKIT_LIBRARY})
    target_link_options(reaper_splicerr_debug PRIVATE "LINKER:-exported_symbol,_ReaperPluginEntry")
    target_compile_definitions(reaper_splicerr_debug PRIVATE GA_PARENT=1)
    target_compile_definitions(reaper_splicerr_debug PRIVATE GA_ROOT=2)
    target_compile_definitions(reaper_splicerr_debug PRIVATE GA_ROOTOWNER=3)
elseif(WIN32)
    set_target_properties(reaper_splicerr PROPERTIES
        OUTPUT_NAME "reaper_splicerr"
        SUFFIX ".dll"
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO)

    include_directories(${CMAKE_CURRENT_SOURCE_DIR}/deps)

    target_compile_definitions(reaper_splicerr PRIVATE
        _WIN32_WINNT=0x0601
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        _CRT_NONSTDC_NO_WARNINGS
        _CRT_SECURE_NO_WARNINGS
        _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
        UNICODE
        _UNICODE)

    target_link_libraries(reaper_splicerr
        comctl32
        ole32
        version
        shlwapi
        user32
        msimg32
        oleaut32
        advapi32
        wininet)

    set(WEBVIEW2_NATIVE_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/webview2-sdk/build/native)
    set(WEBVIEW2_ARCH x64)
    if(CMAKE_VS_PLATFORM_NAME STREQUAL "Win32")
        set(WEBVIEW2_ARCH x86)
    elseif(CMAKE_VS_PLATFORM_NAME STREQUAL "ARM64")
        set(WEBVIEW2_ARCH arm64)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^[Aa][Rr][Mm]64$|^[Aa][Aa][Rr][Cc][Hh]64$")
        set(WEBVIEW2_ARCH arm64)
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 4)
        set(WEBVIEW2_ARCH x86)
    endif()

    set(WEBVIEW2_STATIC_LIB ${WEBVIEW2_NATIVE_ROOT}/${WEBVIEW2_ARCH}/WebView2LoaderStatic.lib)
    if(NOT EXISTS "${WEBVIEW2_STATIC_LIB}")
        message(FATAL_ERROR "WebView2 static loader not found: ${WEBVIEW2_STATIC_LIB}")
    endif()

    message(STATUS "Using WebView2 static loader: ${WEBVIEW2_STATIC_LIB}")
    target_link_libraries(reaper_splicerr "${WEBVIEW2_STATIC_LIB}")

    set_target_properties(reaper_splicerr_debug PROPERTIES
        OUTPUT_NAME "reaper_splicerr_debug"
        SUFFIX ".dll"
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO)
    target_compile_definitions(reaper_splicerr_debug PRIVATE
        _WIN32_WINNT=0x0601
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        _CRT_NONSTDC_NO_WARNINGS
        _CRT_SECURE_NO_WARNINGS
        _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
        UNICODE
        _UNICODE)
    target_link_libraries(reaper_splicerr_debug
        comctl32
        ole32
        version
        shlwapi
        user32
        msimg32
        oleaut32
        advapi32
        wininet
        "${WEBVIEW2_STATIC_LIB}")
endif()

set_target_properties(reaper_splicerr PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set_target_properties(reaper_splicerr_debug PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
