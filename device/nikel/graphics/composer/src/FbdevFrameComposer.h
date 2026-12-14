/*
 * Copyright (C) 2026 The nikel project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef ANDROID_HWC_FBDEFFRAMECOMPOSER_H
#define ANDROID_HWC_FBDEFFRAMECOMPOSER_H

#include <mutex>

#include "Fbdev.h"
#include "FrameComposer.h"

namespace aidl::android::hardware::graphics::composer3::impl {

class Display;
class Layer;

// FrameComposer that presents the SurfaceFlinger client target to /dev/fb0
// and, for YCbCr 4:2:0 layers that SurfaceFlinger marks DEVICE, converts the
// layer buffer directly into the framebuffer.
//
// Panfrost on this device is render-only: there is no KMS/DRM display
// controller.  simplefb drives the panel, so after SurfaceFlinger has composed
// the frame on the GPU (or with a software renderer) the composer copies the
// resulting RGBA buffer into the framebuffer, swapping R and B because fb0 is
// little-endian BGRA.  Video layers can skip the GPU/RenderEngine YUV import
// path entirely: the composer converts their YCbCr planes to BGRA with the CPU
// and blends them at the layer's display frame.
class FbdevFrameComposer : public FrameComposer {
   public:
    FbdevFrameComposer() = default;
    ~FbdevFrameComposer() override;

    HWC3::Error init() override;

    HWC3::Error registerOnHotplugCallback(const HotplugCallback& cb) override;
    HWC3::Error unregisterOnHotplugCallback() override;

    HWC3::Error onDisplayCreate(Display* display) override;
    HWC3::Error onDisplayDestroy(Display* display) override;
    HWC3::Error onDisplayClientTargetSet(Display* display) override;

    HWC3::Error validateDisplay(Display* display, DisplayChanges* outChanges) override;

    HWC3::Error presentDisplay(
        Display* display, ::android::base::unique_fd* outDisplayFence,
        std::unordered_map<int64_t, ::android::base::unique_fd>* outLayerFences) override;

    HWC3::Error onActiveConfigChange(Display* display) override;

   private:
    // These helpers require mMutex to be held.
    HWC3::Error presentClientTargetLocked(Display* display);
    HWC3::Error presentVideoLayersLocked(Display* display);
    bool canPresentLayerAsDevice(Layer* layer) const;

    std::mutex mMutex;
    FbdevInfo mFbdev;
    HotplugCallback mHotplugCallback;
    uint64_t mFrameCount = 0;
    uint64_t mVideoFrameCount = 0;
};

}  // namespace aidl::android::hardware::graphics::composer3::impl

#endif
