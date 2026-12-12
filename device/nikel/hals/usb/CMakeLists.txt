cmake_minimum_required(VERSION 3.20)

project(nikel_usb CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

foreach(required
        NIKEL_AIDL_GEN_VINTF
        NIKEL_AIDL_GEN_SYSTEM
        NIKEL_BINDER_NDK
        NIKEL_BINDER_CPP_INCLUDE
        NIKEL_BINDER_PLATFORM_INCLUDE)
    if(NOT ${required})
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()

file(GLOB_RECURSE AIDL_VINTF_SOURCES "${NIKEL_AIDL_GEN_VINTF}/android/*.cpp")
file(GLOB_RECURSE AIDL_SYSTEM_SOURCES "${NIKEL_AIDL_GEN_SYSTEM}/android/*.cpp")
if(NOT AIDL_VINTF_SOURCES OR NOT AIDL_SYSTEM_SOURCES)
    message(FATAL_ERROR "generated AIDL sources missing")
endif()

set(NIKEL_USB_SOURCES
    src/main.cpp
    src/UsbPortService.cpp
    src/UsbGadgetService.cpp)

set(NIKEL_USB_INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${NIKEL_BINDER_CPP_INCLUDE}"
    "${NIKEL_BINDER_PLATFORM_INCLUDE}")

set(NIKEL_USB_LIBS
    "${NIKEL_BINDER_NDK}"
    log)

add_executable(android.hardware.usb-service.nikel
    ${NIKEL_USB_SOURCES}
    ${AIDL_VINTF_SOURCES})
target_include_directories(android.hardware.usb-service.nikel PRIVATE
    ${NIKEL_USB_INCLUDES}
    "${NIKEL_AIDL_GEN_VINTF}")
target_compile_definitions(android.hardware.usb-service.nikel PRIVATE
    BINDER_STABILITY_SUPPORT)
target_compile_options(android.hardware.usb-service.nikel PRIVATE
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
target_link_libraries(android.hardware.usb-service.nikel PRIVATE
    ${NIKEL_USB_LIBS})

add_executable(android.hardware.usb-service.nikel-runtime
    ${NIKEL_USB_SOURCES}
    ${AIDL_SYSTEM_SOURCES})
target_include_directories(android.hardware.usb-service.nikel-runtime PRIVATE
    ${NIKEL_USB_INCLUDES}
    "${NIKEL_AIDL_GEN_SYSTEM}")
target_compile_options(android.hardware.usb-service.nikel-runtime PRIVATE
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
target_link_libraries(android.hardware.usb-service.nikel-runtime PRIVATE
    ${NIKEL_USB_LIBS})
