cmake_minimum_required(VERSION 3.20)

project(nikel_composer3 CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Filled in by build-composer.sh.
if(NOT NIKEL_AIDL_GEN)
    message(FATAL_ERROR "NIKEL_AIDL_GEN must point at the generated AIDL tree")
endif()
if(NOT NIKEL_BINDER_NDK)
    message(FATAL_ERROR "NIKEL_BINDER_NDK must point at libbinder_ndk.so")
endif()
if(NOT NIKEL_BINDER_PLATFORM_INCLUDE)
    message(FATAL_ERROR "NIKEL_BINDER_PLATFORM_INCLUDE is required")
endif()
if(NOT NIKEL_BINDER_CPP_INCLUDE)
    message(FATAL_ERROR "NIKEL_BINDER_CPP_INCLUDE is required")
endif()

file(GLOB_RECURSE AIDL_SOURCES "${NIKEL_AIDL_GEN}/android/*.cpp")
if(NOT AIDL_SOURCES)
    message(FATAL_ERROR "no generated AIDL sources under ${NIKEL_AIDL_GEN}")
endif()

add_executable(android.hardware.graphics.composer3-service.nikel
    src/Composer.cpp
    src/ComposerClient.cpp
    src/ComposerResources.cpp
    src/Common.cpp
    src/Device.cpp
    src/Display.cpp
    src/DisplayConfig.cpp
    src/DisplayFinder.cpp
    src/Fbdev.cpp
    src/FbdevFrameComposer.cpp
    src/Layer.cpp
    src/Main.cpp
    src/VsyncThread.cpp
    src/YuvConverter.cpp
    shim/support.cpp
    ${AIDL_SOURCES}
)

target_include_directories(android.hardware.graphics.composer3-service.nikel PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/shim"
    "${NIKEL_AIDL_GEN}"
    "${NIKEL_BINDER_CPP_INCLUDE}"
    "${NIKEL_BINDER_PLATFORM_INCLUDE}"
)

target_compile_definitions(android.hardware.graphics.composer3-service.nikel PRIVATE
    BINDER_STABILITY_SUPPORT
)

option(NIKEL_COMPOSER_AIDL_V3 "Build against the frozen composer3 v3 API" OFF)
if(NIKEL_COMPOSER_AIDL_V3)
    target_compile_definitions(android.hardware.graphics.composer3-service.nikel PRIVATE
        NIKEL_COMPOSER_AIDL_V3
    )
endif()

target_compile_options(android.hardware.graphics.composer3-service.nikel PRIVATE
    -Wall
    -Wextra
    -Wno-unused-parameter
    -Wno-unused-private-field
    -Wno-missing-field-initializers
    -Wno-deprecated-declarations
)

target_link_libraries(android.hardware.graphics.composer3-service.nikel PRIVATE
    "${NIKEL_BINDER_NDK}"
    log
)

install(TARGETS android.hardware.graphics.composer3-service.nikel
        RUNTIME DESTINATION bin/hw)
