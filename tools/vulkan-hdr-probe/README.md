# Hermes-KMS Vulkan import development

`check_scanout_import.c` checks whether the Vulkan device derived from an
explicit DRM render node can bind a sampled GPU image to a GBM DMA-BUF.
The scratch buffer uses the same packed layouts as Hermes-KMS SDR and HDR
capture. The tool reports the exact DRM modifier and whether FFmpeg enabled
foreign queue ownership on that Vulkan device. It also exports the scratch
DMA-BUF write fence with `DMA_BUF_IOCTL_EXPORT_SYNC_FILE` and imports it as
a temporary binary Vulkan semaphore, matching the sync-file handoff used by
Hermes-KMS for acquired frames. An empty compute-queue submission waits on
that semaphore and signals a second semaphore. The probe exports the second
semaphore as a sync file, then attaches it to the scratch DMA-BUF as a read
fence for implicit writers. A driver can report an already completed
submission by returning a signalled sync payload without an FD.

Build with the system GBM, libdrm, Vulkan and FFmpeg development packages.
Use an FFmpeg build that enables Vulkan and libdrm.

```sh
cc -std=gnu17 -Wall -Wextra -Werror tools/vulkan-hdr-probe/check_scanout_import.c \
  $(pkg-config --cflags --libs gbm libdrm vulkan libavutil) -o check_scanout_import
./check_scanout_import /dev/dri/renderD128 XR24
./check_scanout_import /dev/dri/renderD128 XR30
```

Repeat with XB24 and XB30 to cover both red/blue packing orders. The check
allocates a scratch buffer and binds it without submitting an image layout
transition or any GPU reads. A passing result verifies import and binding
for that device and modifier and exercises the Vulkan synchronization
round trip. The scratch buffer normally has no pending producer writes.
Live scanout ownership and compositor buffer reuse, color conversion and
encoder submission need separate hardware validation.
`hermes_video.comp` contains the NV12 and P010 conversion experiments.
