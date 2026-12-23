/**
 * @file tests/unit/platform/test_hermes_hdr_gpu.cpp
 * @brief Opt-in tests of the real RAM upload and P010 conversion implementation.
 */
#include "../../tests_common.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <src/platform/linux/graphics.h>
#include <src/video_colorspace.h>
#include <vector>

TEST(HermesHdrGpu, PaddedTenBitRgbToP010) {
  const char *node = std::getenv("HERMES_HDR_TEST_RENDER_NODE");
  if (!node || !*node) {
    GTEST_SKIP() << "Set HERMES_HDR_TEST_RENDER_NODE to opt into offscreen GPU testing";
  }
  file_t fd {open(node, O_RDWR | O_CLOEXEC)};
  ASSERT_GE(fd.el, 0);
  ASSERT_EQ(gbm::init(), 0);
  gbm::gbm_t gbm {gbm::create_device(fd.el)};
  ASSERT_TRUE(gbm);
  auto display = egl::make_display(gbm.get());
  ASSERT_TRUE(display);
  auto ctx = egl::make_ctx(display.get());
  ASSERT_TRUE(ctx);
  constexpr int width = 2048, height = 8, stride = width + 3;
  auto target = egl::create_target(width, height, AV_PIX_FMT_P010LE);
  ASSERT_TRUE(target);
  auto sws = egl::sws_t::make(width, height, width, height, AV_PIX_FMT_P010LE);
  ASSERT_TRUE(sws);
  std::vector<uint32_t> input(stride * height, 0xdeadbeefU);
  platf::img_t img;
  img.width = width;
  img.height = height;
  img.pixel_pitch = 4;
  img.row_pitch = stride * 4;
  img.data = reinterpret_cast<uint8_t *>(input.data());
  const auto rgb_at = [](int x, int y) -> std::array<unsigned, 3> {
    if (y < 4) {
      const auto value = static_cast<unsigned>(x / 2);
      return {value, value, value};
    }
    return y < 6 ? std::array<unsigned, 3> {1023, 0, 0} : std::array<unsigned, 3> {0, 0, 1023};
  };
  for (const auto fourcc : {DRM_FORMAT_XRGB2101010, DRM_FORMAT_ARGB2101010, DRM_FORMAT_XBGR2101010, DRM_FORMAT_ABGR2101010}) {
    const bool bgr = fourcc == DRM_FORMAT_XBGR2101010 || fourcc == DRM_FORMAT_ABGR2101010;
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const auto rgb = rgb_at(x, y);
        input[y * stride + x] = 0xc0000000U | rgb[bgr ? 0 : 2] | (rgb[1] << 10) | (rgb[bgr ? 2 : 0] << 20);
      }
    }
    // Exercise restoration of unrelated GL upload state as well as a stride
    // that is not a multiple of the caller's eight-byte unpack alignment.
    gl::ctx.PixelStorei(GL_UNPACK_ALIGNMENT, 8);
    gl::ctx.PixelStorei(GL_UNPACK_ROW_LENGTH, 17);
    ASSERT_EQ(sws->load_ram(img, fourcc), 0);
    GLint alignment, row_length;
    gl::ctx.GetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
    gl::ctx.GetIntegerv(GL_UNPACK_ROW_LENGTH, &row_length);
    EXPECT_EQ(alignment, 8);
    EXPECT_EQ(row_length, 17);
    for (bool full : {false, true}) {
      sws->apply_colorspace({video::colorspace_e::bt2020, full, 10});
      ASSERT_EQ(sws->convert((*target)->buf), 0);
      for (int plane = 0; plane < 2; ++plane) {
        const int rows = height / (plane + 1);
        std::vector<uint16_t> output(width * rows);
        gl::ctx.BindFramebuffer(GL_FRAMEBUFFER, (*target)->buf[plane]);
        gl::ctx.ReadBuffer(GL_COLOR_ATTACHMENT0 + plane);
        gl::ctx.ReadPixels(0, 0, width / (plane + 1), rows, plane ? GL_RG : GL_RED, GL_UNSIGNED_SHORT, output.data());
        ASSERT_EQ(gl::ctx.GetError(), GL_NO_ERROR);
        for (int y = 0; y < rows; ++y) {
          for (int x = 0; x < width; ++x) {
            const auto rgb = rgb_at(plane ? x / 2 * 2 : x, y * (plane + 1));
            const double r = rgb[0] / 1023.0, g = rgb[1] / 1023.0, b = rgb[2] / 1023.0;
            const double luma = .2627 * r + .6780 * g + .0593 * b;
            const double code = plane ? 512 + (full ? 1023 : 896) *
                                                ((x % 2) ? (r - luma) / (2 * (1 - .2627)) : (b - luma) / (2 * (1 - .0593))) :
                                        (full ? 0 : 64) + (full ? 1023 : 876) * luma;
            const int expected = std::clamp(static_cast<int>(std::floor(code + .5)), 0, 1023);
            const auto actual = output[y * width + x];
            ASSERT_EQ(actual & 63, 0) << fourcc << ',' << full << ',' << plane << ',' << x << ',' << y;
            ASSERT_LE(std::abs(static_cast<int>(actual >> 6) - expected), 1)
              << fourcc << ',' << full << ',' << plane << ',' << x << ',' << y;
            if (y * (plane + 1) < 4 && (plane || x < 2 || x >= width - 2)) {
              ASSERT_EQ(actual >> 6, expected);
            }
          }
        }
      }
    }
  }
}

namespace {
  double pq_from_nits(double nits) {
    const double y = std::pow(nits / 10000, 2610.0 / 16384);
    return std::pow((3424.0 / 4096 + 2413.0 / 128 * y) / (1 + 2392.0 / 128 * y), 2523.0 / 32);
  }

  double nits_from_pq(double pq) {
    const double p = std::pow(pq, 32.0 / 2523);
    return 10000 * std::pow(std::max(p - 3424.0 / 4096, 0.0) / (2413.0 / 128 - 2392.0 / 128 * p), 16384.0 / 2610);
  }

  /// PQ BT.2020 to sRGB-coded BT.709, rolled off from `source` nits (BT.2390).
  std::array<double, 3> sdr_reference(const std::array<double, 3> &pq, double source) {
    constexpr double white = 203;
    const double r = nits_from_pq(pq[0]), g = nits_from_pq(pq[1]), b = nits_from_pq(pq[2]);
    std::array<double, 3> light {
      std::max(1.6605 * r - .5876 * g - .0728 * b, 0.0),
      std::max(-.1246 * r + 1.1329 * g - .0083 * b, 0.0),
      std::max(-.0182 * r - .1006 * g + 1.1187 * b, 0.0),
    };
    const double peak = std::max({light[0], light[1], light[2]});
    const double source_pq = pq_from_nits(source), white_pq = pq_from_nits(white);
    double scale = 1;
    if (peak > 0 && source_pq > white_pq) {
      const double level = std::min(pq_from_nits(std::min(peak, 10000.0)) / source_pq, 1.0);
      const double top = white_pq / source_pq, knee = std::max(1.5 * top - .5, 0.0);
      if (level > knee) {
        const double t = (level - knee) / (1 - knee), t2 = t * t, t3 = t2 * t;
        const double mapped = (2 * t3 - 3 * t2 + 1) * knee + (t3 - 2 * t2 + t) * (1 - knee) + (3 * t2 - 2 * t3) * top;
        scale = nits_from_pq(mapped * source_pq) / peak;
      }
    }
    for (auto &c : light) {
      const double l = std::clamp(c * scale / white, 0.0, 1.0);
      c = l <= .0031308 ? 12.92 * l : 1.055 * std::pow(l, 1 / 2.4) - .055;
    }
    return light;
  }
}  // namespace

// Runs on Mesa's software renderer too, so it needs no GPU.
TEST(SdrToneMap, ConversionMatchesTheReference) {
  constexpr EGLenum platform_surfaceless = 0x31DD;
  if (!eglGetPlatformDisplay && (!gladLoaderLoadEGL(EGL_NO_DISPLAY) || !eglGetPlatformDisplay)) {
    GTEST_SKIP() << "No EGL library";
  }
  egl::display_t display {eglGetPlatformDisplay(platform_surfaceless, nullptr, nullptr)};
  int major, minor;
  if (!display || !eglInitialize(display.get(), &major, &minor)) {
    GTEST_SKIP() << "No EGL display without a screen";
  }
  auto ctx = egl::make_ctx(display.get());
  if (!ctx) {
    GTEST_SKIP() << "No OpenGL context without a screen";
  }

  // Every grey, then colours, each in 2x2 blocks: one chroma sample.
  constexpr int width = 2048, height = 8;
  std::vector<uint32_t> input(width * height);
  const auto rgb_at = [](int x, int y) -> std::array<unsigned, 3> {
    const unsigned v = x / 2;
    switch (y / 2) {
      case 0:
        return {v, v, v};
      case 1:
        return {v, 0, 0};
      case 2:
        return {v / 2, v, 1023 - v};
      default:
        return {0, v / 3, v};
    }
  };
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const auto rgb = rgb_at(x, y);
      input[y * width + x] = 0xc0000000U | rgb[2] | (rgb[1] << 10) | (rgb[0] << 20);
    }
  }
  platf::img_t img;
  img.width = width;
  img.height = height;
  img.pixel_pitch = 4;
  img.row_pitch = width * 4;
  img.data = reinterpret_cast<uint8_t *>(input.data());

  // 0: no tone map, which must leave the conversion as it was.
  for (const double source : {0.0, 203.0, 400.0, 1000.0, 4000.0}) {
    auto target = egl::create_target(width, height, AV_PIX_FMT_NV12);
    ASSERT_TRUE(target);
    auto sws = egl::sws_t::make(width, height, width, height, AV_PIX_FMT_P010);
    ASSERT_TRUE(sws);
    ASSERT_EQ(sws->load_ram(img, DRM_FORMAT_XRGB2101010), 0);
    sws->apply_colorspace({video::colorspace_e::rec709, false, 8});
    if (source > 0) {
      sws->apply_sdr_tone_map(source);
    }
    ASSERT_EQ(sws->convert((*target)->buf), 0);
    for (int plane = 0; plane < 2; ++plane) {
      const int rows = height / (plane + 1);
      std::vector<uint8_t> output(width * rows);
      gl::ctx.PixelStorei(GL_PACK_ALIGNMENT, 1);
      gl::ctx.BindFramebuffer(GL_FRAMEBUFFER, (*target)->buf[plane]);
      gl::ctx.ReadBuffer(GL_COLOR_ATTACHMENT0 + plane);
      gl::ctx.ReadPixels(0, 0, width / (plane + 1), rows, plane ? GL_RG : GL_RED, GL_UNSIGNED_BYTE, output.data());
      ASSERT_EQ(gl::ctx.GetError(), GL_NO_ERROR);
      for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < width; ++x) {
          const auto code = rgb_at(plane ? x / 2 * 2 : x, y * (plane + 1));
          std::array<double, 3> rgb {code[0] / 1023.0, code[1] / 1023.0, code[2] / 1023.0};
          if (source > 0) {
            rgb = sdr_reference(rgb, source);
          }
          const double luma = .2126 * rgb[0] + .7152 * rgb[1] + .0722 * rgb[2];
          const double value = !plane ? 16 + 219 * luma :
                                        128 + 224 * ((x % 2) ? (rgb[0] - luma) / (2 * (1 - .2126)) : (rgb[2] - luma) / (2 * (1 - .0722)));
          const int expected = std::clamp(static_cast<int>(std::floor(value + .5)), 0, 255);
          ASSERT_LE(std::abs(output[y * width + x] - expected), 1)
            << "source " << source << " plane " << plane << " at " << x << ',' << y;
        }
      }
    }
  }
}

#ifdef HERMES_BUILD_CUDA
  #include <src/platform/linux/cuda.h>
extern "C" {
  #include <libavcodec/avcodec.h>
  #include <libavutil/mastering_display_metadata.h>
}

TEST(HermesHdrCuda, CpuUploadToCudaAndNvencMain10) {
  if (!std::getenv("HERMES_HDR_TEST_CUDA")) {
    GTEST_SKIP() << "Set HERMES_HDR_TEST_CUDA=1 for synthetic CUDA/NVENC HDR testing on CUDA device 0";
  }
  constexpr int width = 128, height = 64;
  // The CPU-copy path's converter for DRM_FORMAT_XRGB2101010 scanout.
  auto converter = cuda::make_avcodec_encode_device(width, height, false, cuda::pixel::layout_e::rgb10);
  ASSERT_TRUE(converter);
  const auto unref = [](AVBufferRef *p) {
    av_buffer_unref(&p);
  };
  AVBufferRef *raw_device = nullptr;
  ASSERT_EQ(av_hwdevice_ctx_create(&raw_device, AV_HWDEVICE_TYPE_CUDA, "0", nullptr, 1 /* primary context */), 0);
  std::unique_ptr<AVBufferRef, decltype(unref)> device {raw_device, unref};
  std::unique_ptr<AVBufferRef, decltype(unref)> frames {av_hwframe_ctx_alloc(device.get()), unref};
  ASSERT_TRUE(frames);
  auto *frame_ctx = reinterpret_cast<AVHWFramesContext *>(frames->data);
  frame_ctx->format = AV_PIX_FMT_CUDA;
  frame_ctx->sw_format = AV_PIX_FMT_P010LE;
  frame_ctx->width = width;
  frame_ctx->height = height;
  ASSERT_EQ(av_hwframe_ctx_init(frames.get()), 0);
  frame_t frame {av_frame_alloc()};
  ASSERT_TRUE(frame);
  frame->width = width;
  frame->height = height;
  frame->format = AV_PIX_FMT_CUDA;
  frame->color_primaries = AVCOL_PRI_BT2020;
  frame->color_trc = AVCOL_TRC_SMPTE2084;
  frame->colorspace = AVCOL_SPC_BT2020_NCL;
  frame->color_range = AVCOL_RANGE_MPEG;
  auto *mastering = av_mastering_display_metadata_create_side_data(frame.get());
  ASSERT_TRUE(mastering);
  mastering->max_luminance = {1000, 1};
  mastering->min_luminance = {1, 10000};
  mastering->display_primaries[0][0] = {34000, 50000};
  mastering->display_primaries[0][1] = {16000, 50000};
  mastering->display_primaries[1][0] = {13250, 50000};
  mastering->display_primaries[1][1] = {34500, 50000};
  mastering->display_primaries[2][0] = {7500, 50000};
  mastering->display_primaries[2][1] = {3000, 50000};
  mastering->white_point[0] = {15635, 50000};
  mastering->white_point[1] = {16450, 50000};
  mastering->has_luminance = mastering->has_primaries = 1;
  auto *light = av_content_light_metadata_create_side_data(frame.get());
  ASSERT_TRUE(light);
  light->MaxCLL = 1000;
  light->MaxFALL = 400;
  ASSERT_EQ(converter->set_frame(frame.release(), frames.get()), 0);
  converter->colorspace = {video::colorspace_e::bt2020, false, 10};
  converter->apply_colorspace();
  std::vector<uint32_t> pixels(width * height);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const uint32_t v = x < width / 2 ? 0 : 1023;
      pixels[y * width + x] = v | (v << 10) | (v << 20) | 0xc0000000U;
    }
  }
  platf::img_t image;
  image.width = width;
  image.height = height;
  image.pixel_pitch = 4;
  image.row_pitch = width * 4;
  image.data = reinterpret_cast<uint8_t *>(pixels.data());
  ASSERT_EQ(converter->convert(image), 0);
  frame_t cpu {av_frame_alloc()};
  ASSERT_TRUE(cpu);
  ASSERT_EQ(av_hwframe_transfer_data(cpu.get(), converter->frame, 0), 0);
  for (int y = 0; y < height; ++y) {
    const auto *row = reinterpret_cast<const uint16_t *>(cpu->data[0] + y * cpu->linesize[0]);
    for (int x = 0; x < width; ++x) {
      ASSERT_EQ(row[x], (x < width / 2 ? 64 : 940) << 6);
    }
  }
  for (int y = 0; y < height / 2; ++y) {
    const auto *row = reinterpret_cast<const uint16_t *>(cpu->data[1] + y * cpu->linesize[1]);
    for (int x = 0; x < width; ++x) {
      ASSERT_EQ(row[x], 512 << 6);
    }
  }
  const AVCodec *codec = avcodec_find_encoder_by_name("hevc_nvenc");
  ASSERT_TRUE(codec);
  const auto free_codec = [](AVCodecContext *p) {
    avcodec_free_context(&p);
  };
  std::unique_ptr<AVCodecContext, decltype(free_codec)> encoder {avcodec_alloc_context3(codec), free_codec};
  ASSERT_TRUE(encoder);
  encoder->width = width;
  encoder->height = height;
  encoder->pix_fmt = AV_PIX_FMT_CUDA;
  encoder->profile = AV_PROFILE_HEVC_MAIN_10;
  encoder->time_base = {1, 60};
  encoder->framerate = {60, 1};
  encoder->gop_size = 1;
  encoder->max_b_frames = 0;
  encoder->bit_rate = 2000000;
  encoder->color_primaries = AVCOL_PRI_BT2020;
  encoder->color_trc = AVCOL_TRC_SMPTE2084;
  encoder->colorspace = AVCOL_SPC_BT2020_NCL;
  encoder->color_range = AVCOL_RANGE_MPEG;
  encoder->hw_frames_ctx = av_buffer_ref(frames.get());
  ASSERT_EQ(avcodec_open2(encoder.get(), codec, nullptr), 0);
  converter->frame->pts = 0;
  ASSERT_EQ(avcodec_send_frame(encoder.get(), converter->frame), 0);
  ASSERT_EQ(avcodec_send_frame(encoder.get(), nullptr), 0);
  const auto free_packet = [](AVPacket *p) {
    av_packet_free(&p);
  };
  std::unique_ptr<AVPacket, decltype(free_packet)> packet {av_packet_alloc(), free_packet};
  ASSERT_TRUE(packet);
  ASSERT_EQ(avcodec_receive_packet(encoder.get(), packet.get()), 0);
  ASSERT_GT(packet->size, 0);
  // The pinned FFmpeg build deliberately omits decoders. Keep the sample in
  // the test build directory for independent ffprobe metadata verification.
  const auto bitstream = std::filesystem::path {HERMES_TEST_BIN_DIR} / "hermes-hdr-nvenc.hevc";
  std::ofstream output {bitstream, std::ios::binary | std::ios::trunc};
  ASSERT_TRUE(output);
  output.write(reinterpret_cast<const char *>(packet->data), packet->size);
  output.close();
  ASSERT_TRUE(output);
  RecordProperty("hdr_bitstream", bitstream.string());
}
#endif
