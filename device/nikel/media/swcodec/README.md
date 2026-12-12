# RGBA Codec2 software video decoders for nikel

Status: **AVC and HEVC play in Glimpse, and the 32-bit thumbnail path no longer
crashes.**  Verified at runtime and in a boot-persistent ramdisk: the decoders
and the 32-bit mapper are bound after `sys.boot_completed=1`, then the media
services are restarted (see "Boot-persistent deployment").

* `libcodec2_soft_avcdec.so` — `c2.android.avc.decoder` (H.264)
* `libcodec2_soft_hevcdec.so` — `c2.android.hevc.decoder` (H.265, 8-bit)
* `mapper.nikel.arm32.so` — 32-bit gralloc mapper (`/vendor/lib/hw/mapper.nikel.so`)

VP8/VP9/MPEG-4 decoders are **not** modified (they still allocate YV12 and
still fail on this device).

## Why RGBA for the Surface path

Every Codec2 software video decoder in the GSI allocates output blocks as YV12.
The nikel gralloc rejects YV12, and the experimental YV12 mapper support made
SurfaceFlinger/RenderEngine fail to import the layer.  The camera HAL already
forces RGBA_8888 preview buffers for the same reason.  Delivering RGBA to a
Surface means `CCodec`/`SurfaceFlinger` see an ordinary RGB layer (fmt=1) and
composite it with the GPU.

## Two consumers, two formats

The component chooses the block format from the allocator of the C2 block pool
`CCodec` provides:

| Consumer | C2 block pool | Block format | Decode target |
|---|---|---|---|
| Surface (`SurfaceView`, Glimpse/ExoPlayer) | `C2PlatformAllocatorStore::BUFFERQUEUE` | `HAL_PIXEL_FORMAT_RGBA_8888` | private I420 buffer, then libyuv → RGBA |
| ByteBuffer (`MediaMetadataRetriever`, `MediaPlayer`, thumbnails) | `BASIC_GRAPHIC` / `GRALLOC` | `HAL_PIXEL_FORMAT_YCBCR_420_888` | the block's Y/Cb/Cr planes directly |

This is required because the framework's ByteBuffer path:

* uses the **client-requested** color format (`COLOR_FormatYUV420Flexible` from
  MediaMetadataRetriever) for `ConstGraphicBlockBuffer`/`GraphicView2MediaImageConverter`;
  an RGBA block is rejected ("unrecognized color format ... for RGB layout");
* sizes array-mode client slots at 1.5 bytes/pixel
  (`ConstGraphicBlockBuffer::AllocateEmpty` only special-cases P010), which is
  too small for a 4 B/px RGBA frame;
* maps the block in `ConstGraphicBlockBuffer::Allocate`, so any gralloc block
  needs the gralloc mapper in the **client** process (see below).

`C2StreamMaxBufferSizeInfo::output` does not influence these slots: `CCodec`
subscribes to it, but only the Apex codec client (`hal/client/client.cpp`)
queries it; `FlexOutputBuffers` sizing is the client format/1.5 B/px logic
above.  Advertising it would not change the crash.

The advertised `C2StreamPixelFormatInfo::output` therefore stays
`HAL_PIXEL_FORMAT_YCBCR_420_888`: ByteBuffer clients ask for flexible YUV, and
the Surface path reports `COLOR_FormatSurface` to its client regardless (the
actual Surface block is RGBA).  Strides/sizes always come from the block's
`C2PlanarLayout` (`rowInc`), never from a hardcoded width: RGBA uses
`rowInc = 4 * align16(width)` and the YUV planes use the mapper's
`stride = align16(width)`, `chroma stride = stride/2`.

## The 32-bit mapper crash (root cause of the mediaserver32 abort)

The reported `FlexOutputBuffers::registerBuffer` abort was not a buffer-size
assert.  The tombstone says:

```
Abort message: 'gralloc-mapper is missing'
  #03 libui.so  android::GraphicBufferMapper::GraphicBufferMapper()
  #04 libcodec2_vndk.so  android::C2AllocationGralloc::map(...)
  #08 libsfplugin_ccodec.so  android::ConstGraphicBlockBuffer::Allocate(...)
  #10 libsfplugin_ccodec.so  android::FlexOutputBuffers::registerBuffer(...)
```

`mediaserver32` is a **32-bit** process (MediaPlayer/MediaMetadataRetriever).
`libui` resolves the mapper through the allocator service suffix (`nikel`) and
loads `mapper.nikel.so` from the 32-bit sphal path.  Only
`/vendor/lib64/hw/mapper.nikel.so` existed, so the 32-bit `GraphicBufferMapper`
was null and `LOG_ALWAYS_FATAL` aborted the process the moment a decoder
output block was mapped (the first thumbnail decode).  With YV12 the allocation
failed earlier, so the gap was never hit.

Fix: build the same mapper source for `armeabi-v7a` and install it as
`/vendor/lib/hw/mapper.nikel.so`.  The mapper uses only the stable-C IMapper
ABI and static libc++, so the 32-bit build is self-contained.

## What the patch does

`patches/0001-avcdec-rgba-output.patch` and
`patches/0001-hevcdec-rgba-output.patch` (against
`AOSP/frameworks/av/media/codec2/components/{avc,hevc}`):

1. `ensureDecoderState()` inspects `pool->getAllocatorId()` and fetches
   `mWidth x mHeight` blocks as RGBA_8888 (BufferQueue/Surface) or
   YCBCR_420_888 (ByteBuffer).
2. For Surface output the Ittiam decoder writes into a private, 128-byte
   aligned I420 staging buffer; `finishWork()` converts it to the RGBA block:
   * matrix/range from the decoded VUI color aspects
     (`C2Color::MATRIX_BT601/BT709/BT2020`, `RANGE_LIMITED/FULL`), with the
     standard SD/HD heuristic when unspecified;
   * `libyuv::I420ToARGBMatrix` into a scratch buffer, then
     `libyuv::ARGBToABGR` to match `HAL_PIXEL_FORMAT_RGBA_8888` (libyuv is
     already linked into `libcodec2_soft_common.so`).
3. For ByteBuffer output the decoder writes directly into the YCbCr block's
   planes (no conversion); the client copies it as YUV420.
4. Flush/drain use the same staging buffer or the mapped YUV view, and
   resolution changes reallocate as needed.

One diagnostic line is logged per stream/format:

```
D/C2SoftAvcDec: RGBA conversion: matrix=1 range=1
V/C2SoftAvcDec: provided (1080x1898) required (1080x1898) RGBA   # Surface
V/C2SoftAvcDec: provided (1080x1898) required (1080x1898) YCbCr  # ByteBuffer
```

## Build

```sh
./build-swcodec.sh              # AVC + HEVC -> out/
DECODERS=avc ./build-swcodec.sh # one decoder only
(cd ../../graphics/gralloc && ./build-mapper32.sh)  # 32-bit mapper
```

Requirements: this AOSP tree, platform clang
`AOSP/prebuilts/clang/host/linux-x86/clang-r522817`, NDK r27c, and a connected
device (the platform `.so`s are pulled from the device APEX for linking).

Artifacts tested on 2026-12-11:

| Artifact | SHA-256 | Size |
|---|---|---:|
| `out/libcodec2_soft_avcdec.so` | `fc828b3d47e9c613014951302c221d1d2357d95f3efc666e6f1066df6d33b23c` | 551,072 |
| `out/libcodec2_soft_hevcdec.so` | `39f3eb29820c47015f4450e3c47c65fedb0dcf786ca4f4275a3df5584217a674` | 608,744 |
| `../../graphics/gralloc/out/mapper.nikel.arm32.so` | `7d4622d9802edcc6e0eaa7ebbd4761c7bcfa540e30075a8168d378596dbfc9b5` | 258,972 |

Stock AVC library: `f52af959c0520b4dc383c235fc497fbc08d8a446988b016677f1c89238d1622a`.

Note: CFI/LTO links are not byte-reproducible across build directories (the
code and size are stable), so a fresh rebuild may hash differently.  The
hashes above are the exact artifacts tested and shipped in `out/`.

## ABI / compatibility notes

This is a **system APEX library**, not a vendor kernel module.  There are no
`module_layout`/CRC concerns: it is loaded by `mediaswcodec` from
`/apex/com.android.media.swcodec/lib64/` in that process' linker namespace and
only talks to platform libraries.

* Built with platform clang r522817, platform libc++ (`__1`),
  `-fno-rtti -fno-exceptions`.
* Linked with `-Wl,--no-undefined` against libraries pulled from the running
  device APEX; same SONAME, same/less `DT_NEEDED`.
* Built with **cross-DSO CFI** exactly like Soong (`-flto -fsanitize=cfi
  -fsanitize-cfi-cross-dso`, platform `cfi_blocklist.txt`, `cfi_exports.map`);
  exports `__cfi_check` like the stock library.
* C2 ABI checked against `libcodec2_vndk.so` (e.g. `C2GraphicView::layout()`
  returns the 188-byte `C2PlanarLayout` by value in both).
* The 32-bit mapper implements the same stable-C `AIMapper` v5 ABI; the
  64-bit `libui` and 32-bit `libui` both load it via the allocator's
  `getIMapperLibrarySuffix()`.

## Deploy

### Test (current boot, reversible)

```sh
# 32-bit mapper (once per boot; /vendor is tmpfs)
adb root
adb shell mkdir -p /vendor/lib/hw
adb push ../../graphics/gralloc/out/mapper.nikel.arm32.so /vendor/lib/hw/mapper.nikel.so
adb shell chmod 644 /vendor/lib/hw/mapper.nikel.so
adb shell setprop ctl.restart media

# decoders: push, bind-mount over the APEX paths, restart media.swcodec
./deploy-swcodec.sh
./deploy-swcodec.sh rollback   # unmount + restart the stock service
./deploy-swcodec.sh status
```

Nothing under `/system`, `/cust`, the boot ramdisk or p21 is written by the
scripts.  The mounts and the 32-bit mapper disappear on reboot.

Caveat: the bind-mounted libraries keep their source label
(`shell_data_file` from `/data/local/tmp`).  This device is permissive, so it
works; on an enforcing build the test mount needs
`allow mediacodec shell_data_file:file { open read getattr map execute };`
(or stage the files under a vendor-labeled path).

### Boot-persistent deployment

The stable ramdisk `50a97f3d…` has no nikel-swcodec directory.  The
boot-persistent candidate is built from it with only five added files:

* `lib64/nikel-swcodec/libcodec2_soft_avcdec.so` (`fc828b3d…`)
* `lib64/nikel-swcodec/libcodec2_soft_hevcdec.so` (`39f3eb29…`)
* `lib32/nikel-swcodec/mapper.nikel.arm32.so` (`7d4622d9…`)
* `etc/init/nikel-swcodec-rgba.rc`
* `bin/nikel-swcodec-shutdown.sh`

Build/repack (host only):

```sh
./device/nikel/media/swcodec/repack-boot-ramdisk.sh \
    handoff/2026-12-10-camera-fix/kexec/ramdisk-video.cpio.zst \
    handoff/2026-12-11-swcodec-boot/ramdisk.cpio.zst
```

**Both** the decoders and the 32-bit mapper are bound after
`sys.boot_completed=1`, never during boot, then `media` and `media.swcodec`
are restarted:

```
on property:apexd.status=ready
    write /dev/kmsg NIKEL_SWCODEC_APEX_READY

on property:sys.boot_completed=1
    mount none /vendor/lib64/nikel-swcodec/libcodec2_soft_avcdec.so /apex/com.android.media.swcodec/lib64/libcodec2_soft_avcdec.so bind
    mount none /vendor/lib64/nikel-swcodec/libcodec2_soft_hevcdec.so /apex/com.android.media.swcodec/lib64/libcodec2_soft_hevcdec.so bind
    mkdir /vendor/lib/hw 0755 root root
    write /vendor/lib/hw/mapper.nikel.so 0
    mount none /vendor/lib32/nikel-swcodec/mapper.nikel.arm32.so /vendor/lib/hw/mapper.nikel.so bind
    restart media
    restart media.swcodec

on shutdown
    stop media
    stop media.swcodec
    exec - root root -- /system/bin/sh /vendor/bin/nikel-swcodec-shutdown.sh
```

Why not the early bind: the `fc828b3d/39f3eb29` build bound at
`apexd.status=ready` **stalls boot before `sys.boot_completed`** (the older
`0d991935/0c2ac756` build booted from the same ramdisk).  The new build adds
the ByteBuffer/YCbCr path and needs the 32-bit mapper; binding the codecs
early while the mapper is deferred leaves a window where a 32-bit boot-time
thumbnail decode hits the missing mapper.  Deferring both and restarting the
media services matches the runtime `deploy-swcodec.sh` sequence that was
verified.  See `docs/PLAYBACK-RGBA-CODEC2-2026-12-11.md`.

SELinux (only matters when enforcing): `allow init system_lib_file:file
mounton;` and `allow mediacodec vendor_file:file { open read getattr map
execute };` (the mapper already has the `vendor_file` label).

The stable rollback is
`/mnt/cust/kexec/.rollback-2026-12-11/ramdisk.cpio.zst` (`50a97f3d…`) on p26
and `handoff/2026-12-10-camera-fix/kexec/ramdisk-video.cpio.zst` on the host;
the 64-bit mapper stays `14df2d37…`.  The boot-persistent verification is in
`handoff/2026-12-11-swcodec-boot/REPORT.md`.

## Test results (2026-12-11, device `nikel-6.6`)

Reproduction before the fix: opening Glimpse's grid (thumbnail generation in
32-bit `mediaserver32`) aborted with `gralloc-mapper is missing`; the
tombstone pointed at `FlexOutputBuffers::registerBuffer`.

After the fix (new libs + 32-bit mapper):

| Test | Result |
|---|---|
| Glimpse grid, all videos | **no crash**; AVC/HEVC thumbnails generated with correct colors (VP8/VP9/MPEG4 still have no thumbnail) |
| H.264 1080x1898 recording, Glimpse playback | plays, correct portrait geometry/colors; blocks `RGBA`; `RGBA conversion: matrix=1 range=1` |
| H.264 320x240 Surface (`com.test.dec`) | 33 frames, `DONE` |
| H.264 320x240 ByteBuffer | 33 frames, `DONE`, output `color-format=19`, `stride=320` |
| HEVC 640x480 Surface | 91 frames, `DONE` |
| HEVC 640x480 ByteBuffer | 91 frames, `DONE` |
| seek/scrub (flush + drain) | works, decoder recovers |
| ~90 s looping 1080p | media.swcodec RSS ~97 MB stable |
| SurfaceFlinger / RenderEngine / panfrost | no errors |
| `Fatal signal` / `SIGABRT` / CFI abort / crash buffer | none |

Performance: 1080p AVC software decode is ~15-20 fps on MT6797
(45-75 ms/frame plus a few ms conversion); 320x240 is smooth.

## Limitations

* VP8/VP9/MPEG-4 decoders unchanged (still YV12); their thumbnails/playback
  still fail.  The same pattern applies (`vpx`/`mpeg4` already convert into
  the output buffer via `convertYUV420Planar8ToYV12`).
* 8-bit only (the GSI components here are 8-bit).
* 1080p playback is below 30 fps on this SoC.
* ByteBuffer output is YUV (not RGBA) by design; an app that insists on RGBA
  byte buffers is not supported.

## Rollback

* Running device: `./deploy-swcodec.sh rollback`, `rm
  /vendor/lib/hw/mapper.nikel.so`, `setprop ctl.restart media`; or reboot.
* Boot-persistent change: restore `/mnt/cust/kexec/ramdisk.cpio.zst`
  (`50a97f3d…`) / the previous boot image.  The 64-bit mapper
  (`14df2d37…`) is not touched.
