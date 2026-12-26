/**
 * @file src/platform/linux/vaapi.h
 * @brief Declarations for VA-API hardware accelerated capture.
 */
#pragma once

// local includes
#include "misc.h"
#include "src/platform/common.h"

namespace egl {
  struct surface_descriptor_t;
}

namespace va {
  /**
   * Width --> Width of the image
   * Height --> Height of the image
   * offset_x --> Horizontal offset of the image in the texture
   * offset_y --> Vertical offset of the image in the texture
   * file_t card --> The file descriptor of the render device used for encoding
   */
  std::unique_ptr<platf::avcodec_encode_device_t> make_avcodec_encode_device(int width, int height, bool vram);
  std::unique_ptr<platf::avcodec_encode_device_t> make_avcodec_encode_device(int width, int height, int offset_x, int offset_y, bool vram);
  std::unique_ptr<platf::avcodec_encode_device_t> make_avcodec_encode_device(int width, int height, file_t &&card, int offset_x, int offset_y, bool vram, bool pq_rgb10 = false);

  // Ensure the render device pointed to by fd is capable of encoding h264 with the hevc_mode configured
  bool validate(int fd);

  /**
   * @brief What the GPU behind fd can encode, for choosing between GPUs.
   */
  struct encode_caps_t {
    /// 0 when it cannot encode H.264 through VAAPI at all; otherwise 1 for
    /// H.264, plus 2 for HEVC, 4 for HEVC Main10 and 8 for AV1.
    int codecs {0};
    /// Largest frame the encoder accepts, as the driver reports it. 0 when the
    /// driver does not say, which is not the same as "it takes no frames".
    int max_width {0};
    int max_height {0};
  };

  /**
   * @brief Rank what the GPU behind fd can encode, and how large a frame it
   * takes. Nothing is logged: this is asked of every GPU, including ones that
   * are not meant to encode.
   */
  encode_caps_t encode_capability(int fd);
}  // namespace va
