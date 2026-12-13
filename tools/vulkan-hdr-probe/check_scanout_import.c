// SPDX-License-Identifier: GPL-3.0-only
// Check a GBM scratch buffer with the packed layouts Hermes-KMS exports.
#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <drm_fourcc.h>
#include <gbm.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext_vulkan.h>

static const struct {
    const char *name;
    uint32_t fourcc;
    VkFormat format;
} layouts[] = {
    { "XR24", DRM_FORMAT_XRGB8888, VK_FORMAT_B8G8R8A8_UNORM },
    { "XB24", DRM_FORMAT_XBGR8888, VK_FORMAT_R8G8B8A8_UNORM },
    { "XR30", DRM_FORMAT_XRGB2101010, VK_FORMAT_A2R10G10B10_UNORM_PACK32 },
    { "XB30", DRM_FORMAT_XBGR2101010, VK_FORMAT_A2B10G10R10_UNORM_PACK32 },
};

static bool enabled(const AVVulkanDeviceContext *vk, const char *extension) {
    for (int i = 0; i < vk->nb_enabled_dev_extensions; ++i) {
        if (strcmp(vk->enabled_dev_extensions[i], extension) == 0) {
            return true;
        }
    }
    return false;
}

static bool check_sync_import(const AVVulkanDeviceContext *vk, PFN_vkGetDeviceProcAddr get_proc, int dma_buf) {
    if (!enabled(vk, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME)) {
        fprintf(stderr, "Vulkan device lacks external semaphore FD support\n");
        return false;
    }

    const VkPhysicalDeviceExternalSemaphoreInfo query = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO,
        .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT,
    };
    VkExternalSemaphoreProperties properties = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES };
    PFN_vkGetPhysicalDeviceExternalSemaphoreProperties get_properties =
        (PFN_vkGetPhysicalDeviceExternalSemaphoreProperties) vk->get_proc_addr(
            vk->inst, "vkGetPhysicalDeviceExternalSemaphoreProperties");
    get_properties(vk->phys_dev, &query, &properties);

    PFN_vkImportSemaphoreFdKHR import_fd = (PFN_vkImportSemaphoreFdKHR) get_proc(vk->act_dev, "vkImportSemaphoreFdKHR");
    if (!import_fd || !(properties.externalSemaphoreFeatures & VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT)) {
        fprintf(stderr, "Vulkan device cannot import a Linux sync_file as a binary semaphore\n");
        return false;
    }

    // Snapshot the DMA-BUF producer fences the way the Hermes-KMS driver does
    // for ACQUIRE_FRAME. The scratch buffer normally has no outstanding writes.
    struct dma_buf_export_sync_file export_sync = { .flags = DMA_BUF_SYNC_READ, .fd = -1 };
    int ret;
    do {
        ret = ioctl(dma_buf, DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &export_sync);
    } while (ret < 0 && errno == EINTR);
    if (ret < 0) {
        perror("Export scratch DMA-BUF producer fence");
        return false;
    }

    const VkSemaphoreCreateInfo create = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkSemaphore semaphore = VK_NULL_HANDLE;
    VkResult result = vkCreateSemaphore(vk->act_dev, &create, vk->alloc, &semaphore);
    if (result == VK_SUCCESS) {
        const VkImportSemaphoreFdInfoKHR import = {
            .sType = VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR,
            .semaphore = semaphore,
            .flags = VK_SEMAPHORE_IMPORT_TEMPORARY_BIT,
            .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT,
            .fd = export_sync.fd,
        };
        result = import_fd(vk->act_dev, &import);
        vkDestroySemaphore(vk->act_dev, semaphore, vk->alloc);
    }
    if (result != VK_SUCCESS) {
        close(export_sync.fd);
        fprintf(stderr, "Import producer sync_file failed (%d)\n", result);
        return false;
    }
    return true;
}

static int check_import(const AVVulkanDeviceContext *vk, struct gbm_bo *buffer, VkFormat format) {
    const VkDevice device = vk->act_dev;
    const uint64_t modifier = gbm_bo_get_modifier(buffer);
    const int planes = gbm_bo_get_plane_count(buffer);
    if (modifier == DRM_FORMAT_MOD_INVALID || planes <= 0 || planes > 4) {
        fprintf(stderr, "GBM did not provide an explicit DRM modifier and plane layout\n");
        return EXIT_FAILURE;
    }

    VkSubresourceLayout plane_layouts[4] = {0};
    const uint32_t allocation = gbm_bo_get_handle_for_plane(buffer, 0).u32;
    for (int i = 0; i < planes; ++i) {
        if (gbm_bo_get_handle_for_plane(buffer, i).u32 != allocation) {
            fprintf(stderr, "GBM planes use separate allocations\n");
            return EXIT_FAILURE;
        }
        plane_layouts[i].offset = gbm_bo_get_offset(buffer, i);
        plane_layouts[i].rowPitch = gbm_bo_get_stride_for_plane(buffer, i);
    }

    if (!enabled(vk, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME) ||
        !enabled(vk, VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME)) {
        fprintf(stderr, "Vulkan device cannot import DRM-modifier DMA-BUF images\n");
        return EXIT_FAILURE;
    }

    const VkPhysicalDeviceImageDrmFormatModifierInfoEXT modifier_info = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT,
        .drmFormatModifier = modifier,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    const VkPhysicalDeviceExternalImageFormatInfo external_query = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
        .pNext = &modifier_info,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
    };
    const VkPhysicalDeviceImageFormatInfo2 image_query = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
        .pNext = &external_query,
        .format = format,
        .type = VK_IMAGE_TYPE_2D,
        .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT,
    };
    VkExternalImageFormatProperties external_properties = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES,
    };
    VkImageFormatProperties2 properties = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,
        .pNext = &external_properties,
    };
    PFN_vkGetPhysicalDeviceImageFormatProperties2 get_format =
        (PFN_vkGetPhysicalDeviceImageFormatProperties2) vk->get_proc_addr(vk->inst, "vkGetPhysicalDeviceImageFormatProperties2");
    VkResult result = get_format(vk->phys_dev, &image_query, &properties);
    if (result != VK_SUCCESS ||
        !(external_properties.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT)) {
        fprintf(stderr, "GPU cannot sample imported Vulkan format %d with DRM modifier 0x%016llx (%d)\n",
                format, (unsigned long long) modifier, result);
        return EXIT_FAILURE;
    }

    const VkImageDrmFormatModifierExplicitCreateInfoEXT explicit_layout = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT,
        .drmFormatModifier = modifier,
        .drmFormatModifierPlaneCount = (uint32_t) planes,
        .pPlaneLayouts = plane_layouts,
    };
    const VkExternalMemoryImageCreateInfo external_image = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
        .pNext = &explicit_layout,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
    };
    const VkImageCreateInfo image_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = &external_image,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = { gbm_bo_get_width(buffer), gbm_bo_get_height(buffer), 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };

    PFN_vkGetDeviceProcAddr get_device_proc =
        (PFN_vkGetDeviceProcAddr) vk->get_proc_addr(vk->inst, "vkGetDeviceProcAddr");
    PFN_vkGetMemoryFdPropertiesKHR get_fd_properties =
        (PFN_vkGetMemoryFdPropertiesKHR) get_device_proc(device, "vkGetMemoryFdPropertiesKHR");
    if (!get_fd_properties) {
        fprintf(stderr, "vkGetMemoryFdPropertiesKHR is unavailable\n");
        return EXIT_FAILURE;
    }

    int fd = gbm_bo_get_fd(buffer);
    if (fd < 0) {
        perror("Export scratch DMA-BUF");
        return EXIT_FAILURE;
    }

    if (!check_sync_import(vk, get_device_proc, fd)) {
        close(fd);
        return EXIT_FAILURE;
    }

    int status = EXIT_FAILURE;
    const char *stage = "Create imported image";
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    result = vkCreateImage(device, &image_info, vk->alloc, &image);
    if (result != VK_SUCCESS) {
        goto done;
    }

    stage = "Read DMA-BUF memory properties";
    VkMemoryFdPropertiesKHR fd_properties = { .sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR };
    result = get_fd_properties(device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd, &fd_properties);
    if (result != VK_SUCCESS) {
        goto done;
    }

    VkMemoryRequirements requirements;
    vkGetImageMemoryRequirements(device, image, &requirements);
    const uint32_t memory_types = requirements.memoryTypeBits & fd_properties.memoryTypeBits;
    if (memory_types == 0) {
        stage = "Find compatible DMA-BUF memory type";
        result = VK_ERROR_INVALID_EXTERNAL_HANDLE;
        goto done;
    }
    uint32_t type = 0;
    while (!(memory_types & (1u << type))) {
        ++type;
    }

    const VkMemoryDedicatedAllocateInfo dedicated = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
        .image = image,
    };
    const VkImportMemoryFdInfoKHR import = {
        .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
        .pNext = &dedicated,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
        .fd = fd,
    };
    const VkMemoryAllocateInfo allocate = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = &import,
        .allocationSize = requirements.size,
        .memoryTypeIndex = type,
    };
    stage = "Import DMA-BUF memory";
    result = vkAllocateMemory(device, &allocate, vk->alloc, &memory);
    if (result != VK_SUCCESS) {
        goto done;
    }
    fd = -1; // Vulkan took ownership.

    stage = "Bind DMA-BUF memory";
    result = vkBindImageMemory(device, image, memory, 0);
    if (result != VK_SUCCESS) {
        goto done;
    }

    printf("Imported %ux%u, VkFormat %d, modifier 0x%016llx, %d plane(s)\n",
           image_info.extent.width, image_info.extent.height, format,
           (unsigned long long) modifier, planes);
    puts("Producer sync_file imported as a temporary Vulkan semaphore");
    printf("Vulkan foreign queue ownership enabled: %s\n",
           enabled(vk, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME) ? "yes" : "no");
    status = EXIT_SUCCESS;

done:
    if (status != EXIT_SUCCESS) {
        fprintf(stderr, "%s failed (%d)\n", stage, result);
    }
    if (image != VK_NULL_HANDLE) {
        vkDestroyImage(device, image, vk->alloc);
    }
    if (memory != VK_NULL_HANDLE) {
        vkFreeMemory(device, memory, vk->alloc);
    }
    if (fd >= 0) {
        close(fd);
    }
    return status;
}

int main(int argc, char **argv) {
    unsigned layout = 0;
    if (argc == 3) {
        for (; layout < sizeof(layouts) / sizeof(layouts[0]); ++layout) {
            if (strcmp(argv[2], layouts[layout].name) == 0) {
                break;
            }
        }
    }
    if (argc != 3 || layout == sizeof(layouts) / sizeof(layouts[0]) ||
        strncmp(argv[1], "/dev/dri/renderD", 16) != 0) {
        fprintf(stderr, "Usage: %s /dev/dri/renderDNNN XR24|XB24|XR30|XB30\n", argv[0]);
        return EXIT_FAILURE;
    }

    const int fd = open(argv[1], O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        perror("Open render node");
        return EXIT_FAILURE;
    }

    AVBufferRef *drm = NULL;
    AVBufferRef *device = NULL;
    int status = EXIT_FAILURE;
    struct gbm_device *gbm = gbm_create_device(fd);
    struct gbm_bo *buffer = gbm ? gbm_bo_create(gbm, 128, 128, layouts[layout].fourcc, GBM_BO_USE_RENDERING) : NULL;
    if (!buffer) {
        fprintf(stderr, "Unable to allocate a %s scratch buffer on %s\n", layouts[layout].name, argv[1]);
        goto done;
    }

    int error = av_hwdevice_ctx_create(&drm, AV_HWDEVICE_TYPE_DRM, argv[1], NULL, 0);
    if (error >= 0) {
        error = av_hwdevice_ctx_create_derived(&device, AV_HWDEVICE_TYPE_VULKAN, drm, 0);
    }
    if (error < 0) {
        fprintf(stderr, "Select the Vulkan device for %s: %s\n", argv[1], av_err2str(error));
        goto done;
    }

    const AVHWDeviceContext *hw_device = (const AVHWDeviceContext *) device->data;
    status = check_import(hw_device->hwctx, buffer, layouts[layout].format);

done:
    av_buffer_unref(&device);
    av_buffer_unref(&drm);
    if (buffer) {
        gbm_bo_destroy(buffer);
    }
    if (gbm) {
        gbm_device_destroy(gbm);
    }
    close(fd);
    return status;
}
