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

static bool check_sync_round_trip(const AVVulkanDeviceContext *vk, PFN_vkGetDeviceProcAddr get_proc, int dma_buf) {
    const VkDevice device = vk->act_dev;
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

    PFN_vkImportSemaphoreFdKHR import_fd = (PFN_vkImportSemaphoreFdKHR) get_proc(device, "vkImportSemaphoreFdKHR");
    PFN_vkGetSemaphoreFdKHR export_fd = (PFN_vkGetSemaphoreFdKHR) get_proc(device, "vkGetSemaphoreFdKHR");
    const VkExternalSemaphoreFeatureFlags required =
        VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT | VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT;
    if (!import_fd || !export_fd || (properties.externalSemaphoreFeatures & required) != required) {
        fprintf(stderr, "Vulkan device cannot both import and export Linux sync_files\n");
        return false;
    }

    VkQueue queue = VK_NULL_HANDLE;
    for (int i = 0; i < vk->nb_qf; ++i) {
        if (vk->qf[i].num > 0 && (vk->qf[i].flags & VK_QUEUE_COMPUTE_BIT)) {
            vkGetDeviceQueue(device, vk->qf[i].idx, 0, &queue);
            break;
        }
    }
    if (queue == VK_NULL_HANDLE) {
        fprintf(stderr, "The selected Vulkan device has no enabled compute queue\n");
        return false;
    }

    // Snapshot the producer writes as ACQUIRE_FRAME does on live Hermes-KMS.
    struct dma_buf_export_sync_file producer = { .flags = DMA_BUF_SYNC_READ, .fd = -1 };
    int ret;
    do {
        ret = ioctl(dma_buf, DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &producer);
    } while (ret < 0 && errno == EINTR);
    if (ret < 0) {
        perror("Export scratch DMA-BUF producer fence");
        return false;
    }

    VkSemaphore ready = VK_NULL_HANDLE;
    VkSemaphore done = VK_NULL_HANDLE;
    int completion_fd = -1;
    bool submitted = false;
    bool ok = false;

    const VkSemaphoreCreateInfo create = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    const char *stage = "Create producer semaphore";
    VkResult result = vkCreateSemaphore(device, &create, vk->alloc, &ready);
    if (result != VK_SUCCESS) {
        goto cleanup;
    }

    const VkImportSemaphoreFdInfoKHR import = {
        .sType = VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR,
        .semaphore = ready,
        .flags = VK_SEMAPHORE_IMPORT_TEMPORARY_BIT,
        .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT,
        .fd = producer.fd,
    };
    stage = "Import producer sync_file";
    result = import_fd(device, &import);
    if (result != VK_SUCCESS) {
        goto cleanup;
    }
    producer.fd = -1; // Vulkan took ownership.

    const VkExportSemaphoreCreateInfo export_type = {
        .sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT,
    };
    const VkSemaphoreCreateInfo create_done = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        .pNext = &export_type,
    };
    stage = "Create completion semaphore";
    result = vkCreateSemaphore(device, &create_done, vk->alloc, &done);
    if (result != VK_SUCCESS) {
        goto cleanup;
    }

    // A queue submission without command buffers tests the semaphore chain
    // while leaving scratch image contents and ownership untouched.
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    const VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &ready,
        .pWaitDstStageMask = &wait_stage,
        .signalSemaphoreCount = 1,
        .pSignalSemaphores = &done,
    };
    stage = "Queue producer wait and completion signal";
    result = vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE);
    if (result != VK_SUCCESS) {
        goto cleanup;
    }
    submitted = true;

    const VkSemaphoreGetFdInfoKHR export_info = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR,
        .semaphore = done,
        .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT,
    };
    stage = "Export Vulkan completion sync_file";
    result = export_fd(device, &export_info, &completion_fd);
    if (result != VK_SUCCESS) {
        goto cleanup;
    }

    // A successful export may report -1 when the device is already done.
    // Otherwise install the reader's fence in the scratch DMA-BUF reservation
    // so later implicit writers have to wait for it.
    if (completion_fd >= 0) {
        struct dma_buf_import_sync_file consumer = { .flags = DMA_BUF_SYNC_READ, .fd = completion_fd };
        do {
            ret = ioctl(dma_buf, DMA_BUF_IOCTL_IMPORT_SYNC_FILE, &consumer);
        } while (ret < 0 && errno == EINTR);
        if (ret < 0) {
            perror("Attach Vulkan completion fence to scratch DMA-BUF");
            goto cleanup;
        }
    }
    ok = true;

cleanup:
    if (result != VK_SUCCESS) {
        fprintf(stderr, "%s failed (%d)\n", stage, result);
    }
    if (submitted) {
        result = vkQueueWaitIdle(queue);
        if (result != VK_SUCCESS) {
            fprintf(stderr, "Wait for scratch Vulkan submission failed (%d)\n", result);
            ok = false;
        }
    }
    if (done != VK_NULL_HANDLE) {
        vkDestroySemaphore(device, done, vk->alloc);
    }
    if (ready != VK_NULL_HANDLE) {
        vkDestroySemaphore(device, ready, vk->alloc);
    }
    if (producer.fd >= 0) {
        close(producer.fd);
    }
    if (completion_fd >= 0) {
        close(completion_fd);
    }
    if (ok) {
        puts(completion_fd >= 0 ? "Vulkan queue imported the producer fence and returned a reader fence"
                               : "Vulkan queue imported the producer fence and completed before export");
    }
    return ok;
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

    if (!check_sync_round_trip(vk, get_device_proc, fd)) {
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
