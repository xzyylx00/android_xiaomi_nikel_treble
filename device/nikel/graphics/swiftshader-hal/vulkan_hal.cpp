// SPDX-License-Identifier: Apache-2.0
/*
 * hwvulkan HAL wrapper for SwiftShader.
 *
 * Android's /system/lib64/libvulkan.so is not the Khronos ICD loader; it opens
 * a vendor HAL module (vulkan.<name>.so) via hw_get_module() and bootstraps
 * through the hwvulkan_device_t entry points.  SwiftShader's libvk_swiftshader
 * is a normal Vulkan implementation, so this shim exposes it as that HAL.
 *
 * The three bootstrap functions are forwarded to the SwiftShader library
 * (default /vendor/lib64/libvk_swiftshader.so, override with
 * SWIFTSHADER_ICD).  SwiftShader's dispatchables already carry
 * ICD_LOADER_MAGIC (0x01CDC0DE == HWVULKAN_DISPATCH_MAGIC), so the loader can
 * take over from here.
 */

#include <hardware/hardware.h>
#include <hardware/hwvulkan.h>
#include <vulkan/vulkan.h>

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <android/log.h>

#define HAL_LOG(...) __android_log_print(ANDROID_LOG_ERROR, "SwiftShaderHAL", __VA_ARGS__)

namespace {

void *g_lib;
PFN_vkEnumerateInstanceExtensionProperties g_enumerate;
PFN_vkCreateInstance g_create;
PFN_vkGetInstanceProcAddr g_gipa;

bool loadSwiftShader()
{
	if (g_lib)
		return true;
	const char *path = getenv("SWIFTSHADER_ICD");
	if (!path || !*path)
		path = "/vendor/lib64/libvk_swiftshader.so";
	g_lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	if (!g_lib) {
		HAL_LOG("dlopen(%s) failed: %s", path, dlerror());
		return false;
	}
	g_enumerate = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
		dlsym(g_lib, "vkEnumerateInstanceExtensionProperties"));
	g_create = reinterpret_cast<PFN_vkCreateInstance>(
		dlsym(g_lib, "vkCreateInstance"));
	g_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
		dlsym(g_lib, "vkGetInstanceProcAddr"));
	if (!g_enumerate || !g_create || !g_gipa) {
		HAL_LOG("dlsym failed: %s", dlerror());
		return false;
	}
	return true;
}

VKAPI_ATTR VkResult VKAPI_CALL HalEnumerateInstanceExtensionProperties(
	const char *layerName, uint32_t *count, VkExtensionProperties *props)
{
	if (!loadSwiftShader())
		return VK_ERROR_INITIALIZATION_FAILED;
	return g_enumerate(layerName, count, props);
}

VKAPI_ATTR VkResult VKAPI_CALL HalCreateInstance(
	const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *alloc,
	VkInstance *instance)
{
	if (!loadSwiftShader())
		return VK_ERROR_INITIALIZATION_FAILED;
	return g_create(ci, alloc, instance);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL HalGetInstanceProcAddr(
	VkInstance instance, const char *name)
{
	if (!loadSwiftShader())
		return nullptr;
	return g_gipa(instance, name);
}

int CloseDevice(struct hw_device_t *)
{
	return 0;
}

int OpenDevice(const struct hw_module_t *, const char *id,
	       struct hw_device_t **device);

hw_module_methods_t g_module_methods = { .open = OpenDevice };

} // namespace

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-variable-declarations"
extern "C" __attribute__((visibility("default"))) hwvulkan_module_t
HAL_MODULE_INFO_SYM = {
	.common = {
		.tag = HARDWARE_MODULE_TAG,
		.module_api_version = HWVULKAN_MODULE_API_VERSION_0_1,
		.hal_api_version = HARDWARE_HAL_API_VERSION,
		.id = HWVULKAN_HARDWARE_MODULE_ID,
		.name = "SwiftShader Vulkan HAL",
		.author = "nikel",
		.methods = &g_module_methods,
	},
};
#pragma clang diagnostic pop

namespace {

hwvulkan_device_t g_device = {
	.common = {
		.tag = HARDWARE_DEVICE_TAG,
		.version = HWVULKAN_DEVICE_API_VERSION_0_1,
		.module = &HAL_MODULE_INFO_SYM.common,
		.close = CloseDevice,
	},
	.EnumerateInstanceExtensionProperties =
		HalEnumerateInstanceExtensionProperties,
	.CreateInstance = HalCreateInstance,
	.GetInstanceProcAddr = HalGetInstanceProcAddr,
};

int OpenDevice(const struct hw_module_t *, const char *id,
	       struct hw_device_t **device)
{
	if (id && strcmp(id, HWVULKAN_DEVICE_0) == 0) {
		*device = &g_device.common;
		return 0;
	}
	return -ENOENT;
}

} // namespace
