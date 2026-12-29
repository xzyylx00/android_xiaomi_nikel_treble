# nikel gralloc: AIDL allocator V2 + native mapper V5 (IMapper stable-C)
#
# Build with the NDK r27c toolchain, no Soong:
#   ./build-gralloc.sh
#
# Outputs (out/):
#   android.hardware.graphics.allocator-service.nikel
#   mapper.nikel.so

cmake_minimum_required(VERSION 3.22)
project(nikel_gralloc C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations)

set(GRALLOC_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
set(GEN ${GRALLOC_ROOT}/generated)

# NDK r30 no longer ships the C++ binder NDK helper headers
# (binder_interface_utils.h, binder_parcelable_utils.h, binder_to_string.h,
# binder_enums.h, binder_auto_utils.h, binder_parcelable_utils.h and
# binder_stability.h) in its sysroot; NDK r27c did.  The AIDL-generated
# sources (VNDK v34) include them, so add AOSP's binder NDK include trees.
# r30 still provides <android/binder_ibinder.h> etc. in the sysroot.
if(NOT AOSP_ROOT)
    get_filename_component(AOSP_ROOT "${GRALLOC_ROOT}/../../../../AOSP" ABSOLUTE)
endif()
set(BINDER_CPP_INCLUDE ${AOSP_ROOT}/frameworks/native/libs/binder/ndk/include_cpp)
set(BINDER_PLATFORM_INCLUDE ${AOSP_ROOT}/frameworks/native/libs/binder/ndk/include_platform)
if(EXISTS "${BINDER_CPP_INCLUDE}/android/binder_interface_utils.h")
    include_directories(SYSTEM "${BINDER_CPP_INCLUDE}" "${BINDER_PLATFORM_INCLUDE}")
else()
    message(STATUS "AOSP binder NDK C++ headers not found at ${BINDER_CPP_INCLUDE}; relying on NDK sysroot headers")
endif()

# The NDK's libbinder_ndk.so stub intentionally omits the LLNDK/system
# entry points needed by a HAL service (AServiceManager_addService,
# ABinderProcess_*, AIBinder_markVintfStability).  Link the device's real
# library instead; at runtime it is /system/lib64/libbinder_ndk.so.
if(NIKEL_BINDER_NDK_SO)
    set(BINDER_NDK_LIB ${NIKEL_BINDER_NDK_SO})
else()
    set(BINDER_NDK_LIB binder_ndk)
endif()

# AIDL generated code is the V34 (Android 14 / AIDL V2) set from
# prebuilts/vndk/v34; it matches the NDK r27c libbinder_ndk ABI and implements
# the allocator V2 interface including getInterfaceVersion().
file(GLOB ALLOCATOR_AIDL_SRC ${GEN}/allocator/gen/android/hardware/graphics/allocator/*.cpp)
file(GLOB COMMON_AIDL_SRC ${GEN}/common/gen/android/hardware/graphics/common/*.cpp)

set(AIDL_INCLUDES
    ${GEN}/allocator/gen/include
    ${GEN}/common/gen/include
    ${GEN}/android-common/gen/include
)

# Generated common parcelables (ExtendableType, PlaneLayout, ...) are needed by
# the allocator's BufferDescriptorInfo / AllocationResult marshalling.
add_library(nikel_gralloc_aidl STATIC ${COMMON_AIDL_SRC}
            ${GEN}/android-common/gen/android/hardware/common/NativeHandle.cpp)
target_include_directories(nikel_gralloc_aidl PUBLIC
    ${GRALLOC_ROOT}/include
    ${AIDL_INCLUDES})
target_compile_definitions(nikel_gralloc_aidl PUBLIC BINDER_STABILITY_SUPPORT=1)
target_link_libraries(nikel_gralloc_aidl PUBLIC ${BINDER_NDK_LIB} log)

# ---------------------------------------------------------------------------
# Mapper V5: standalone shared library loaded by libui from
# /vendor/lib64/hw/mapper.nikel.so.  It only uses the C IMapper ABI, so it
# does not need libbinder_ndk at all (important: it is loaded into the sphal
# linker namespace, which cannot see libc++_shared.so).
# ---------------------------------------------------------------------------
add_library(mapper.nikel SHARED
    src/mapper.cpp
    src/native_handle.cpp)
target_include_directories(mapper.nikel PRIVATE
    ${GRALLOC_ROOT}/include
    ${AIDL_INCLUDES})
target_compile_definitions(mapper.nikel PRIVATE BINDER_STABILITY_SUPPORT=1)
target_link_libraries(mapper.nikel PRIVATE log)
set_target_properties(mapper.nikel PROPERTIES OUTPUT_NAME "mapper.nikel" PREFIX "")

# ---------------------------------------------------------------------------
# Allocator AIDL V2 service
# ---------------------------------------------------------------------------
add_executable(android.hardware.graphics.allocator-service.nikel
    src/main.cpp
    src/allocator.cpp
    src/native_handle.cpp
    ${ALLOCATOR_AIDL_SRC})
target_include_directories(android.hardware.graphics.allocator-service.nikel PRIVATE
    ${GRALLOC_ROOT}/include
    ${AIDL_INCLUDES})
target_compile_definitions(android.hardware.graphics.allocator-service.nikel PRIVATE
    BINDER_STABILITY_SUPPORT=1)
target_link_libraries(android.hardware.graphics.allocator-service.nikel PRIVATE
    nikel_gralloc_aidl
    ${BINDER_NDK_LIB}
    log)

# ---------------------------------------------------------------------------
# Optional host-side test binaries.  NIKEL_LIBUI_SO must point at the
# device's /system/lib64/libui.so (pulled by build-gralloc.sh).
# ---------------------------------------------------------------------------
option(NIKEL_BUILD_TESTS "Build gbuf-test / gbuf-egl-test" OFF)
if(NIKEL_BUILD_TESTS)
    set(LIBUI_TEST_INCLUDES
        ${GRALLOC_ROOT}/include
        ${GRALLOC_ROOT}/tests
        ${AOSP_ROOT}/frameworks/native/libs/nativebase/include
        ${AOSP_ROOT}/system/core/libsystem/include)

    # libui is built against the platform libc++ (namespace std::__1), while
    # the NDK defaults to std::__ndk1.  Compile the tests against the NDK
    # libc++ headers with a patched __config_site (__1) and link the device's
    # libc++.so so that std::string crosses the libui boundary correctly.
    add_executable(gbuf-test tests/gbuf-test.cpp src/native_handle.cpp)
    target_include_directories(gbuf-test PRIVATE ${LIBUI_TEST_INCLUDES})
    target_compile_definitions(gbuf-test PRIVATE BINDER_STABILITY_SUPPORT=1)
    target_link_libraries(gbuf-test PRIVATE ${NIKEL_LIBUI_SO} log)

    add_executable(gbuf-egl-test tests/gbuf-egl-test.cpp src/native_handle.cpp)
    target_include_directories(gbuf-egl-test PRIVATE ${LIBUI_TEST_INCLUDES})
    target_compile_definitions(gbuf-egl-test PRIVATE BINDER_STABILITY_SUPPORT=1)
    target_link_libraries(gbuf-egl-test PRIVATE
        ${NIKEL_LIBUI_SO}
        ${MESA_EGL_DIR}/libEGL.so
        ${MESA_EGL_DIR}/libGLESv2.so
        log)

    # YV12 mapper regression test (Codec2 software video decode).
    add_executable(yv12-test tests/yv12-test.cpp src/native_handle.cpp)
    target_include_directories(yv12-test PRIVATE ${LIBUI_TEST_INCLUDES} ${AIDL_INCLUDES}
                                             ${GRALLOC_ROOT}/src)
    target_compile_definitions(yv12-test PRIVATE BINDER_STABILITY_SUPPORT=1)
    target_link_libraries(yv12-test PRIVATE ${NIKEL_LIBUI_SO} log)

    # YV12 descriptor acceptance test for the allocator service.
    add_executable(yv12-alloc-test tests/yv12-alloc-test.cpp src/allocator.cpp
                   src/native_handle.cpp ${ALLOCATOR_AIDL_SRC})
    target_include_directories(yv12-alloc-test PRIVATE ${GRALLOC_ROOT}/include
                                   ${GRALLOC_ROOT}/src ${AIDL_INCLUDES})
    target_compile_definitions(yv12-alloc-test PRIVATE BINDER_STABILITY_SUPPORT=1)
    target_link_libraries(yv12-alloc-test PRIVATE nikel_gralloc_aidl ${BINDER_NDK_LIB} log)

    # libui is built against the platform libc++ (namespace std::__1), while
    # the NDK defaults to std::__ndk1.  Compile the tests against the NDK
    # libc++ headers with a patched __config_site (__1) and link the device's
    # libc++.so so that std::string crosses the libui boundary correctly.
    set(PLATFORM_LIBCXX_CONFIG ${LIBCXX_CONFIG_DIR})
    set(NDK_LIBCXX_INC ${CMAKE_ANDROID_NDK}/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include/c++/v1)

    foreach(tgt gbuf-test gbuf-egl-test yv12-test)
        target_compile_options(${tgt} PRIVATE
            -nostdinc++
            "-isystem${PLATFORM_LIBCXX_CONFIG}"
            "-isystem${NDK_LIBCXX_INC}")
        target_link_options(${tgt} PRIVATE
            -nostdlib++
            ${DEVICE_LIBCXX_SO}
            -Wl,--allow-shlib-undefined)
        set_target_properties(${tgt} PROPERTIES
            BUILD_WITH_INSTALL_RPATH OFF
            INSTALL_RPATH "/system/lib64")
    endforeach()
endif()
