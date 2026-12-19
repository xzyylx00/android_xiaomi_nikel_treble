cmake_minimum_required(VERSION 3.20)

project(nikel_ir CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Filled in by build-ir.sh.
if(NOT NIKEL_AIDL_GEN_VINTF)
    message(FATAL_ERROR "NIKEL_AIDL_GEN_VINTF must point at the generated vintf AIDL tree")
endif()
if(NOT NIKEL_AIDL_GEN_SYSTEM)
    message(FATAL_ERROR "NIKEL_AIDL_GEN_SYSTEM must point at the generated system AIDL tree")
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

file(GLOB_RECURSE AIDL_SOURCES_VINTF "${NIKEL_AIDL_GEN_VINTF}/android/hardware/ir/*.cpp")
file(GLOB_RECURSE AIDL_SOURCES_SYSTEM "${NIKEL_AIDL_GEN_SYSTEM}/android/hardware/ir/*.cpp")
if(NOT AIDL_SOURCES_VINTF)
    message(FATAL_ERROR "no generated vintf AIDL sources under ${NIKEL_AIDL_GEN_VINTF}")
endif()
if(NOT AIDL_SOURCES_SYSTEM)
    message(FATAL_ERROR "no generated system AIDL sources under ${NIKEL_AIDL_GEN_SYSTEM}")
endif()

add_library(nikel_ir_aidl_vintf STATIC ${AIDL_SOURCES_VINTF})
add_library(nikel_ir_aidl_system STATIC ${AIDL_SOURCES_SYSTEM})

target_include_directories(nikel_ir_aidl_vintf PUBLIC
    "${NIKEL_AIDL_GEN_VINTF}"
    "${NIKEL_BINDER_CPP_INCLUDE}"
    "${NIKEL_BINDER_PLATFORM_INCLUDE}"
)
target_include_directories(nikel_ir_aidl_system PUBLIC
    "${NIKEL_AIDL_GEN_SYSTEM}"
    "${NIKEL_BINDER_CPP_INCLUDE}"
    "${NIKEL_BINDER_PLATFORM_INCLUDE}"
)
foreach(lib nikel_ir_aidl_vintf nikel_ir_aidl_system)
    target_compile_definitions(${lib} PUBLIC BINDER_STABILITY_SUPPORT)
    target_compile_options(${lib} PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
        -Wno-unused-private-field
        -Wno-missing-field-initializers
        -Wno-deprecated-declarations
    )
endforeach()

set(NIKEL_IR_COMMON_SOURCES
    src/ConsumerIr.cpp
    src/Main.cpp
)

# The production service is vintf-stable; the -runtime flavour exists only so
# the HAL can be exercised on a booted device whose servicemanager already
# cached a VINTF manifest without this HAL.
function(nikel_ir_service target aidl_lib)
    add_executable(${target} ${NIKEL_IR_COMMON_SOURCES})
    target_include_directories(${target} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_compile_definitions(${target} PRIVATE
        BINDER_STABILITY_SUPPORT
    )
    target_compile_options(${target} PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
        -Wno-unused-private-field
        -Wno-missing-field-initializers
        -Wno-deprecated-declarations
    )
    target_link_libraries(${target} PRIVATE
        ${aidl_lib}
        "${NIKEL_BINDER_NDK}"
        log
    )
endfunction()

function(nikel_ir_test target aidl_lib)
    add_executable(${target} test/IrTest.cpp)
    target_compile_definitions(${target} PRIVATE
        BINDER_STABILITY_SUPPORT
    )
    target_compile_options(${target} PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
        -Wno-unused-private-field
        -Wno-missing-field-initializers
        -Wno-deprecated-declarations
    )
    target_link_libraries(${target} PRIVATE
        ${aidl_lib}
        "${NIKEL_BINDER_NDK}"
        log
    )
endfunction()

nikel_ir_service(android.hardware.ir-service.nikel nikel_ir_aidl_vintf)
nikel_ir_service(android.hardware.ir-service.nikel-runtime nikel_ir_aidl_system)
nikel_ir_test(nikel-ir-test nikel_ir_aidl_vintf)
nikel_ir_test(nikel-ir-test-runtime nikel_ir_aidl_system)

install(TARGETS android.hardware.ir-service.nikel
        RUNTIME DESTINATION bin/hw)
install(TARGETS nikel-ir-test
        RUNTIME DESTINATION bin)
