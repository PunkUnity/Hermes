/**
 * @file src/platform/linux/vaapi.cpp
 * @brief Definitions for VA-API hardware accelerated capture.
 */
// standard includes
#include <algorithm>
#include <array>
#include <fcntl.h>
#include <format>
#include <sstream>
#include <string>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/pixdesc.h>
#include <va/va.h>
#include <va/va_drm.h>
#if !VA_CHECK_VERSION(1, 9, 0)
  // vaSyncBuffer stub allows Sunshine built against libva <2.9.0 to link against ffmpeg on libva 2.9.0 or later
  VAStatus
    vaSyncBuffer(
      VADisplay dpy,
      VABufferID buf_id,
      uint64_t timeout_ns
    ) {
    return VA_STATUS_ERROR_UNIMPLEMENTED;
  }
#endif
}

// local includes
#include "graphics.h"
#include "hdr10plus_glsl.h"
#include "misc.h"
#include "vaapi.h"
#include "src/config.h"
#include "src/hevc_hdr10plus.h"
#include "src/logging.h"
#include "src/platform/common.h"
#include "src/utility.h"
#include "src/video.h"

using namespace std::literals;

extern "C" struct AVBufferRef;

namespace va {
  constexpr auto SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2 = 0x40000000;
  constexpr auto EXPORT_SURFACE_WRITE_ONLY = 0x0002;
  constexpr auto EXPORT_SURFACE_SEPARATE_LAYERS = 0x0004;

  using VADisplay = void *;
  using VAStatus = int;
  using VAGenericID = unsigned int;
  using VASurfaceID = VAGenericID;

  struct DRMPRIMESurfaceDescriptor {
    // VA Pixel format fourcc of the whole surface (VA_FOURCC_*).
    uint32_t fourcc;

    uint32_t width;
    uint32_t height;

    // Number of distinct DRM objects making up the surface.
    uint32_t num_objects;

    struct {
      // DRM PRIME file descriptor for this object.
      // Needs to be closed manually
      int fd;

      // Total size of this object (may include regions which are not part of the surface)
      uint32_t size;
      // Format modifier applied to this object, not sure what that means
      uint64_t drm_format_modifier;
    } objects[4];

    // Number of layers making up the surface.
    uint32_t num_layers;

    struct {
      // DRM format fourcc of this layer (DRM_FOURCC_*).
      uint32_t drm_format;

      // Number of planes in this layer.
      uint32_t num_planes;

      // references objects --> DRMPRIMESurfaceDescriptor.objects[object_index[0]]
      uint32_t object_index[4];

      // Offset within the object of each plane.
      uint32_t offset[4];

      // Pitch of each plane.
      uint32_t pitch[4];
    } layers[4];
  };

  using display_t = util::safe_ptr_v2<void, VAStatus, vaTerminate>;

  int vaapi_init_avcodec_hardware_input_buffer(platf::avcodec_encode_device_t *encode_device, AVBufferRef **hw_device_buf);

  class va_t: public platf::avcodec_encode_device_t {
  public:
    int init(int in_width, int in_height, file_t &&render_device) {
      file = std::move(render_device);

      if (!gbm::create_device) {
        BOOST_LOG(warning) << "libgbm not initialized"sv;
        return -1;
      }

      this->data = (void *) vaapi_init_avcodec_hardware_input_buffer;

      gbm.reset(gbm::create_device(file.el));
      if (!gbm) {
        char string[1024];
        BOOST_LOG(error) << "Couldn't create GBM device: ["sv << strerror_r(errno, string, sizeof(string)) << ']';
        return -1;
      }

      display = egl::make_display(gbm.get());
      if (!display) {
        return -1;
      }

      auto ctx_opt = egl::make_ctx(display.get());
      if (!ctx_opt) {
        return -1;
      }

      ctx = std::move(*ctx_opt);

      width = in_width;
      height = in_height;

      return 0;
    }

    /**
     * @brief Finds a supported VA entrypoint for the given VA profile.
     * @param profile The profile to match.
     * @return A valid encoding entrypoint or 0 on failure.
     */
    VAEntrypoint select_va_entrypoint(VAProfile profile) {
      std::vector<VAEntrypoint> entrypoints(vaMaxNumEntrypoints(va_display));
      int num_eps;
      auto status = vaQueryConfigEntrypoints(va_display, profile, entrypoints.data(), &num_eps);
      if (status != VA_STATUS_SUCCESS) {
        BOOST_LOG(error) << "Failed to query VA entrypoints: "sv << vaErrorStr(status);
        return (VAEntrypoint) 0;
      }
      entrypoints.resize(num_eps);

      // Sorted in order of descending preference
      VAEntrypoint ep_preferences[] = {
        VAEntrypointEncSliceLP,
        VAEntrypointEncSlice,
        VAEntrypointEncPicture
      };
      for (auto ep_pref : ep_preferences) {
        if (std::find(entrypoints.begin(), entrypoints.end(), ep_pref) != entrypoints.end()) {
          return ep_pref;
        }
      }

      return (VAEntrypoint) 0;
    }

    /**
     * @brief Determines if a given VA profile is supported.
     * @param profile The profile to match.
     * @return Boolean value indicating if the profile is supported.
     */
    bool is_va_profile_supported(VAProfile profile) {
      std::vector<VAProfile> profiles(vaMaxNumProfiles(va_display));
      int num_profs;
      auto status = vaQueryConfigProfiles(va_display, profiles.data(), &num_profs);
      if (status != VA_STATUS_SUCCESS) {
        BOOST_LOG(error) << "Failed to query VA profiles: "sv << vaErrorStr(status);
        return false;
      }
      profiles.resize(num_profs);

      return std::find(profiles.begin(), profiles.end(), profile) != profiles.end();
    }

    /**
     * @brief Determines the matching VA profile for the codec configuration.
     * @param ctx The FFmpeg codec context.
     * @return The matching VA profile or `VAProfileNone` on failure.
     */
    VAProfile get_va_profile(AVCodecContext *ctx) {
      if (ctx->codec_id == AV_CODEC_ID_H264) {
        // There's no VAAPI profile for H.264 4:4:4
        return VAProfileH264High;
      } else if (ctx->codec_id == AV_CODEC_ID_HEVC) {
        switch (ctx->profile) {
          case AV_PROFILE_HEVC_REXT:
            switch (av_pix_fmt_desc_get(ctx->sw_pix_fmt)->comp[0].depth) {
              case 10:
                return VAProfileHEVCMain444_10;
              case 8:
                return VAProfileHEVCMain444;
            }
            break;
          case AV_PROFILE_HEVC_MAIN_10:
            return VAProfileHEVCMain10;
          case AV_PROFILE_HEVC_MAIN:
            return VAProfileHEVCMain;
        }
      } else if (ctx->codec_id == AV_CODEC_ID_AV1) {
        switch (ctx->profile) {
          case AV_PROFILE_AV1_HIGH:
            return VAProfileAV1Profile1;
          case AV_PROFILE_AV1_MAIN:
            return VAProfileAV1Profile0;
        }
      }

      BOOST_LOG(error) << "Unknown encoder profile: "sv << ctx->profile;
      return VAProfileNone;
    }

    void init_codec_options(AVCodecContext *ctx, AVDictionary **options, std::size_t fec_fit_bytes) override {
      auto va_profile = get_va_profile(ctx);
      if (va_profile == VAProfileNone || !is_va_profile_supported(va_profile)) {
        // Don't bother doing anything if the profile isn't supported
        return;
      }

      auto va_entrypoint = select_va_entrypoint(va_profile);
      if (va_entrypoint == 0) {
        // It's possible that only decoding is supported for this profile
        return;
      }

      auto vendor = vaQueryVendorString(va_display);

      if (va_entrypoint == VAEntrypointEncSliceLP) {
        BOOST_LOG(info) << "Using LP encoding mode"sv;
        av_dict_set_int(options, "low_power", 1, 0);
      } else {
        BOOST_LOG(info) << "Using normal encoding mode"sv;
      }

      VAConfigAttrib rc_attr = {VAConfigAttribRateControl};
      auto status = vaGetConfigAttributes(va_display, va_profile, va_entrypoint, &rc_attr, 1);
      if (status != VA_STATUS_SUCCESS) {
        // Stick to the default rate control (CQP)
        rc_attr.value = 0;
      }

      VAConfigAttrib slice_attr = {VAConfigAttribEncMaxSlices};
      status = vaGetConfigAttributes(va_display, va_profile, va_entrypoint, &slice_attr, 1);
      if (status != VA_STATUS_SUCCESS) {
        // A driver that does not answer the question is not a ceiling: assuming
        // a single slice here would silently undo both the client's slice
        // request and vaapi_min_slices. Leave the slice count as it was set.
        slice_attr.value = 0;
      }
      // A value of 0 means the driver reported no maximum, which would ask the
      // encoder for no slices at all rather than no limit.
      if (slice_attr.value > 0 && ctx->slices > slice_attr.value) {
        BOOST_LOG(info) << "Limiting slice count to encoder maximum: "sv << slice_attr.value;
        ctx->slices = slice_attr.value;
      }

      // Use VBR with a single frame VBV when the user forces it and for known good cases:
      // - Intel GPUs
      // - AV1
      //
      // VBR ensures the bitstream isn't full of filler data for bitrate undershoots and
      // single frame VBV ensures that we don't have large bitrate overshoots (at least
      // as much as they can be avoided without pre-analysis).
      //
      // When we have to resort to the default 1 second VBV for encoding quality reasons,
      // we stick to CBR in order to avoid encoding huge frames after bitrate undershoots
      // leave headroom available in the RC window.
      const bool amd_or_mesa_vaapi = vendor && (
        strstr(vendor, "AMD") ||
        strstr(vendor, "Mesa") ||
        strstr(vendor, "RADV") ||
        strstr(vendor, "radeonsi")
      );

      // The known good cases, which is what "auto" means: Intel GPUs, AMD and
      // Mesa drivers, and AV1 on any driver.
      const bool detected_strict =
        (vendor && strstr(vendor, "Intel")) ||
        amd_or_mesa_vaapi ||
        ctx->codec_id == AV_CODEC_ID_AV1;

      // "enabled" forces the single frame VBV even on a driver we cannot
      // identify. "disabled" gives the driver its own VBV window back, but only
      // where the option says it applies: H.264 and HEVC on an AMD GPU. It does
      // not undo the AV1 case, where the oversized frames are worse.
      const bool forced_on = config::video.vaapi.strict_rc_buffer == "enabled"sv;
      const bool forced_off =
        config::video.vaapi.strict_rc_buffer == "disabled"sv &&
        amd_or_mesa_vaapi &&
        (ctx->codec_id == AV_CODEC_ID_H264 || ctx->codec_id == AV_CODEC_ID_HEVC);

      if (!forced_off && (forced_on || detected_strict)) {
        ctx->rc_buffer_size = ctx->bit_rate * ctx->framerate.den / ctx->framerate.num;

        // radeonsi accepts the VBV size in VBR but does not hold frames to it:
        // the first key frame and frames after a still stretch came out far
        // over the single-frame budget (39.6x at 2 Mbps on an RX 9070 XT,
        // against 5.7x in CBR). CBR keeps the bound; the filler it pads
        // H.264 and HEVC frames with is removed before sending (video.cpp).
        const bool radeonsi = vendor && strstr(vendor, "radeonsi");

        if (radeonsi && (rc_attr.value & VA_RC_CBR)) {
          BOOST_LOG(info) << "Using CBR with single frame VBV size (radeonsi ignores the VBV in VBR)"sv;
          av_dict_set(options, "rc_mode", "CBR", 0);
        } else if (rc_attr.value & VA_RC_VBR) {
          BOOST_LOG(info) << "Using VBR with single frame VBV size"sv;
          av_dict_set(options, "rc_mode", "VBR", 0);
        } else if (rc_attr.value & VA_RC_CBR) {
          BOOST_LOG(info) << "Using CBR with single frame VBV size"sv;
          av_dict_set(options, "rc_mode", "CBR", 0);
        } else {
          BOOST_LOG(warning) << "Using CQP with single frame VBV size"sv;
          av_dict_set_int(options, "qp", config::video.qp, 0);
        }
      } else if (!(rc_attr.value & (VA_RC_CBR | VA_RC_VBR))) {
        BOOST_LOG(warning) << "Using CQP rate control"sv;
        av_dict_set_int(options, "qp", config::video.qp, 0);
      } else {
        if (forced_off) {
          // video.cpp already sized the buffer to one frame of bits, so say
          // plainly that the user asked for the encoder's own window instead.
          ctx->rc_buffer_size = 0;
          BOOST_LOG(info) << "vaapi_strict_rc_buffer is disabled: leaving the VBV window to the encoder"sv;
        }
        // For VAAPI encoders we do not recognize, or for AMD H.264/HEVC when
        // the strict buffer is turned off, just select a rate control mode.
        if (rc_attr.value & VA_RC_CBR) {
          BOOST_LOG(info) << "Using CBR rate control"sv;
          av_dict_set(options, "rc_mode", "CBR", 0);
        } else if (rc_attr.value & VA_RC_VBR) {
          BOOST_LOG(info) << "Using VBR rate control"sv;
          av_dict_set(options, "rc_mode", "VBR", 0);
        }
      }

      // FEC-fit frame size cap: the caller computed the largest frame that
      // still fits the wire protocol's FEC blocks — four blocks of at most 255
      // shards — at the configured FEC percentage. A frame over that ceiling
      // leaves with 0% FEC, and one lost packet then drops the whole frame,
      // which is the freeze the client waits out with an IDR request. Handing
      // ffmpeg's VAAPI encoder the max_frame_size option keeps frames inside
      // the ceiling; radeonsi enforces it from the second picture of a stream
      // on (the very first frame ignores it). Only where the encoder runs CBR
      // or VBR — ffmpeg rejects the cap under CQP — and only where the driver
      // reports single-pass MaxFrameSize support, which is what ffmpeg itself
      // requires before accepting the option.
      if (fec_fit_bytes > 0 && config::video.vaapi.frame_size_cap != "disabled"sv &&
          (rc_attr.value & (VA_RC_CBR | VA_RC_VBR))) {
        VAConfigAttrib mfs_attr = {VAConfigAttribMaxFrameSize};
        const auto mfs_status = vaGetConfigAttributes(va_display, va_profile, va_entrypoint, &mfs_attr, 1);
        VAConfigAttribValMaxFrameSize mfs_support {};
        mfs_support.value = mfs_attr.value;
        const bool mfs_supported = mfs_status == VA_STATUS_SUCCESS &&
                                   mfs_attr.value != VA_ATTRIB_NOT_SUPPORTED &&
                                   (mfs_support.bits.max_frame_size || !mfs_support.bits.multiple_pass);
        if (mfs_supported || config::video.vaapi.frame_size_cap == "enabled"sv) {
          av_dict_set_int(options, "max_frame_size", static_cast<int>(fec_fit_bytes), 0);
          BOOST_LOG(info) << "Capping encoded frame size at "sv << fec_fit_bytes / 1024 << " KiB to fit FEC"sv;
          if (!mfs_supported) {
            BOOST_LOG(info) << "Driver did not report MaxFrameSize support; frames may still exceed the cap"sv;
          }
        } else {
          BOOST_LOG(info) << "Max frame size cap skipped: driver does not report MaxFrameSize support"sv;
        }
      }
    }

    int set_frame(AVFrame *frame, AVBufferRef *hw_frames_ctx_buf) override {
      auto hw_frames_ctx = (AVHWFramesContext *) hw_frames_ctx_buf->data;
      auto frame_width = frame->width;
      auto frame_height = frame->height;

      // Keep a target surface for every encode job that can be in flight, plus
      // the one being rendered into. Sharing a single surface makes the color
      // conversion of the next frame wait for the encoder to release it.
      auto target_count = std::max(1, config::video.vaapi.async_depth) + 1;

      targets.clear();
      targets.reserve((std::size_t) target_count);

      for (int x = 0; x < target_count; ++x) {
        // The caller hands over ownership of the first frame only.
        frame_t target {x == 0 ? frame : av_frame_alloc()};
        if (!target) {
          BOOST_LOG(error) << "Couldn't allocate hwframe for VAAPI"sv;
          return -1;
        }

        if (!target->buf[0] && av_hwframe_get_buffer(hw_frames_ctx_buf, target.get(), 0)) {
          BOOST_LOG(error) << "Couldn't get hwframe for VAAPI"sv;
          return -1;
        }

        auto nv12_opt = import_target(target.get());
        if (!nv12_opt) {
          return -1;
        }

        targets.push_back(va_target_t {std::move(target), std::move(*nv12_opt)});
      }

      // PQ needs 10 bits on its way to the tone map.
      auto sws_opt = egl::sws_t::make(width, height, frame_width, frame_height, sdr_tone_map_peak_nits > 0 ? AV_PIX_FMT_P010 : hw_frames_ctx->sw_format);
      if (!sws_opt) {
        return -1;
      }

      this->sws = std::move(*sws_opt);
      this->target_index = 0;
      this->frame = targets[0].frame.get();

      return 0;
    }

    // Move to the next target surface and make it the frame that gets encoded.
    void next_target() {
      if (targets.size() > 1) {
        auto &previous = *targets[target_index].frame;
        target_index = (target_index + 1) % targets.size();
        auto &next = *targets[target_index].frame;

        // IDR/normal requests are made against the frame we last encoded, so the
        // pending picture-type request travels along with the rotation.
        next.pict_type = previous.pict_type;
        if (previous.flags & AV_FRAME_FLAG_KEY) {
          next.flags |= AV_FRAME_FLAG_KEY;
        } else {
          next.flags &= ~AV_FRAME_FLAG_KEY;
        }

        this->frame = &next;
      }
    }

    egl::nv12_img_t *current_target() {
      return targets[target_index].nv12.operator->();
    }

    std::optional<egl::nv12_t> import_target(AVFrame *frame) {
      va::DRMPRIMESurfaceDescriptor prime;
      va::VASurfaceID surface = (std::uintptr_t) frame->data[3];

      auto status = vaExportSurfaceHandle(
        this->va_display,
        surface,
        va::SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2,
        va::EXPORT_SURFACE_WRITE_ONLY | va::EXPORT_SURFACE_SEPARATE_LAYERS,
        &prime
      );
      if (status) {
        BOOST_LOG(error) << "Couldn't export va surface handle: ["sv << (int) surface << "]: "sv << vaErrorStr(status);

        return std::nullopt;
      }

      // Keep track of file descriptors
      std::array<file_t, egl::nv12_img_t::num_fds> fds;
      for (int x = 0; x < prime.num_objects; ++x) {
        fds[x] = prime.objects[x].fd;
      }

      if (prime.num_layers != 2) {
        BOOST_LOG(error) << "Invalid layer count for VA surface: expected 2, got "sv << prime.num_layers;
        return std::nullopt;
      }

      egl::surface_descriptor_t sds[2] = {};
      for (int plane = 0; plane < 2; ++plane) {
        auto &sd = sds[plane];
        auto &layer = prime.layers[plane];

        sd.fourcc = layer.drm_format;

        // UV plane is subsampled
        sd.width = prime.width / (plane == 0 ? 1 : 2);
        sd.height = prime.height / (plane == 0 ? 1 : 2);

        // The modifier must be the same for all planes
        sd.modifier = prime.objects[layer.object_index[0]].drm_format_modifier;

        std::fill_n(sd.fds, 4, -1);
        for (int x = 0; x < layer.num_planes; ++x) {
          sd.fds[x] = prime.objects[layer.object_index[x]].fd;
          sd.pitches[x] = layer.pitch[x];
          sd.offsets[x] = layer.offset[x];
        }
      }

      auto nv12_opt = egl::import_target(display.get(), std::move(fds), sds[0], sds[1]);
      if (!nv12_opt) {
        return std::nullopt;
      }

      return std::move(*nv12_opt);
    }

    bool enable_sdr_tone_map(float source_peak_nits) override {
      sdr_tone_map_peak_nits = source_peak_nits;
      return true;
    }

    void apply_colorspace() override {
      sws.apply_colorspace(colorspace);
      if (sdr_tone_map_peak_nits > 0) {
        sws.apply_sdr_tone_map(sdr_tone_map_peak_nits);
      }
    }

    va::display_t::pointer va_display;
    file_t file;

    gbm::gbm_t gbm;
    egl::display_t display;
    egl::ctx_t ctx;

    struct va_target_t {
      frame_t frame;
      egl::nv12_t nv12;
    };

    // This must be destroyed before display_t to ensure the GPU
    // driver is still loaded when vaDestroySurfaces() is called.
    std::vector<va_target_t> targets;
    std::size_t target_index {0};

    egl::sws_t sws;
    float sdr_tone_map_peak_nits {};  ///< 0 without a tone map.

    int width, height;
  };

  class va_ram_t: public va_t {
  public:
    int convert(platf::img_t &img) override {
      next_target();

      sws.load_ram(img);

      sws.convert(current_target()->buf);
      return 0;
    }
  };

  class va_vram_t: public va_t {
  public:
    ~va_vram_t() override {
      if (statistics_program) {
        gl::ctx.DeleteProgram(statistics_program);
      }
      for (auto &slot: statistics_slots) {
        if (slot.fence) {
          gl::ctx.DeleteSync(slot.fence);
        }
        if (slot.buffer) {
          gl::ctx.DeleteBuffers(1, &slot.buffer);
        }
      }
    }

    int convert(platf::img_t &img) override {
      auto &descriptor = (egl::img_descriptor_t &) img;

      next_target();

      if (descriptor.sequence == 0) {
        // For dummy images, use a blank RGB texture instead of importing a DMA-BUF
        rgb = egl::create_blank(img);
      } else if (descriptor.sequence > sequence) {
        sequence = descriptor.sequence;

        rgb = egl::rgb_t {};

        auto rgb_opt = egl::import_source(display.get(), descriptor.sd);

        if (!rgb_opt) {
          return -1;
        }

        rgb = std::move(*rgb_opt);
      }

      sws.load_vram(descriptor, offset_x, offset_y, rgb->tex[0]);

      if (statistics_ready) {
        if (descriptor.sequence) {
          collect_pq_statistics();
        } else {
          // The blank first picture can be sent before real capture arrives.
          hdr10plus.clear();
          if (collect_dolby_vision) {
            dolby_vision_scene = video::dolby_vision::scene_t {0, 2081, 819};
          }
        }
      }
      sws.convert(current_target()->buf);
      return 0;
    }

    int init(int in_width, int in_height, file_t &&render_device, int offset_x, int offset_y, bool pq_rgb10) {
      if (va_t::init(in_width, in_height, std::move(render_device))) {
        return -1;
      }

      sequence = 0;

      this->offset_x = offset_x;
      this->offset_y = offset_y;
      this->pq_rgb10 = pq_rgb10;
      return 0;
    }

    bool enable_game_hdr_mapping(std::uint16_t source_peak, std::uint16_t target_peak) override {
      if (!pq_rgb10) {
        return false;
      }
      game_hdr_source_peak_nits = source_peak;
      game_hdr_output_peak_nits = target_peak;
      return true;
    }

    void apply_colorspace() override {
      va_t::apply_colorspace();
      if (game_hdr_output_peak_nits) {
        sws.apply_game_hdr_mapping(game_hdr_source_peak_nits, game_hdr_output_peak_nits);
      }
    }

    bool enable_dynamic_hdr_metadata(bool dolby_vision) override {
      if (!pq_rgb10 || sws.in_width != sws.out_width || sws.in_height != sws.out_height) {
        BOOST_LOG(info) << "Dynamic HDR metadata requires unscaled full-range RGB10 PQ capture on Hermes-KMS.";
        return false;
      }
      if (!gl::ctx.VERSION_4_3) {
        BOOST_LOG(info) << "PQ statistics require OpenGL 4.3 on the encoding GPU.";
        return false;
      }
      collect_dolby_vision = dolby_vision;
      return init_pq_statistics();
    }

  private:
    bool init_pq_statistics() {
      auto compiled = gl::shader_t::compile(egl::hdr10plus_compute_shader, GL_COMPUTE_SHADER);
      if (compiled.has_right()) {
        BOOST_LOG(warning) << "Couldn't compile PQ statistics shader: " << compiled.right();
        return false;
      }
      statistics_program = gl::ctx.CreateProgram();
      const auto shader = compiled.left().handle();
      gl::ctx.AttachShader(statistics_program, shader);
      gl::ctx.LinkProgram(statistics_program);
      GLint linked = GL_FALSE;
      gl::ctx.GetProgramiv(statistics_program, GL_LINK_STATUS, &linked);
      if (linked != GL_TRUE) {
        BOOST_LOG(warning) << "Couldn't link the PQ statistics shader.";
        return false;
      }
      gl::ctx.DetachShader(statistics_program, shader);
      for (auto &slot: statistics_slots) {
        gl::ctx.GenBuffers(1, &slot.buffer);
        if (slot.buffer == 0) {
          BOOST_LOG(warning) << "Couldn't allocate the PQ statistics buffer.";
          return false;
        }
      }
      statistics_ready = true;
      return true;
    }

    /// Queue the statistics pass for this frame and publish the result of the
    /// previous one. Reading the buffer back in the same call stalls the
    /// frame on the GPU work we just queued, so the payload lags one frame;
    /// a frame of tone metadata is not something a display can notice.
    void collect_pq_statistics() {
      if (!harvest_statistics()) {
        // Nothing ready yet: keep the payload from the last frame that had
        // one instead of dropping dynamic metadata for a single frame.
        return;
      }

      auto &slot = statistics_slots[statistics_index];
      if (slot.fence && gl::ctx.ClientWaitSync(slot.fence, 0, 0) == GL_TIMEOUT_EXPIRED) {
        // Two frames of GPU work are still unfinished; reusing the previous
        // payload beats blocking the capture thread.
        return;
      }
      if (slot.fence) {
        gl::ctx.DeleteSync(slot.fence);
        slot.fence = {};
      }

      video::hdr10plus::pq_statistics_t stats {};
      static_assert(sizeof(stats) == (video::hdr10plus::pq_levels + 3) * sizeof(std::uint32_t));
      gl::ctx.BindBuffer(GL_SHADER_STORAGE_BUFFER, slot.buffer);
      gl::ctx.BufferData(GL_SHADER_STORAGE_BUFFER, sizeof(stats), &stats, GL_STREAM_READ);
      gl::ctx.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, slot.buffer);
      gl::ctx.UseProgram(statistics_program);
      gl::ctx.BindTexture(GL_TEXTURE_2D, sws.loaded_texture);

      // One thread per pixel up to a cap. The shader grid-strides over
      // whatever is left, so the old fixed 16x16 grid serialized the whole
      // picture onto 256 threads at any resolution.
      constexpr GLint max_groups_per_axis {512};
      const auto groups_x = std::clamp((sws.out_width + 15) / 16, 1, max_groups_per_axis);
      const auto groups_y = std::clamp((sws.out_height + 15) / 16, 1, max_groups_per_axis);
      gl::ctx.DispatchCompute(groups_x, groups_y, 1);

      gl::ctx.MemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
      slot.fence = gl::ctx.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
      gl::ctx.BindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, 0);
      gl::ctx.BindTexture(GL_TEXTURE_2D, 0);
      if (gl::ctx.GetError() != GL_NO_ERROR) {
        BOOST_LOG(warning) << "The PQ statistics pass failed to launch.";
      }
      statistics_index = (statistics_index + 1) % statistics_slots.size();
    }

    /// True when the pending statistics were ready and turned into a payload.
    bool harvest_statistics() {
      const auto previous = (statistics_index + statistics_slots.size() - 1) % statistics_slots.size();
      auto &slot = statistics_slots[previous];
      if (!slot.fence) {
        return false;
      }
      if (gl::ctx.ClientWaitSync(slot.fence, 0, 0) == GL_TIMEOUT_EXPIRED) {
        return false;
      }
      gl::ctx.DeleteSync(slot.fence);
      slot.fence = {};

      video::hdr10plus::pq_statistics_t stats {};
      gl::ctx.BindBuffer(GL_SHADER_STORAGE_BUFFER, slot.buffer);
      gl::ctx.GetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof(stats), &stats);
      gl::ctx.BindBuffer(GL_SHADER_STORAGE_BUFFER, 0);

      const auto pixels = std::uint64_t(width) * height;
      if (collect_dolby_vision) {
        dolby_vision_scene = video::dolby_vision::summarize(stats, pixels);
      } else {
        hdr10plus = video::hdr10plus::make_profile_a(stats, pixels);
      }
      if (hdr10plus.empty() && !dolby_vision_scene) {
        // A single empty result is normal (a black frame, an oversized
        // picture); only a run of them means the pass is broken for this
        // stream. Disabling it after one failure used to be permanent.
        if (++statistics_failures == statistics_failure_limit) {
          BOOST_LOG(warning) << "PQ frame statistics keep failing; streaming the HDR10 base layer.";
        }
        return false;
      }
      statistics_failures = 0;
      return true;
    }

    bool collect_dolby_vision {false};
    bool statistics_ready {false};
    GLuint statistics_program {};

    /// Ping-pong so a frame never reads back a buffer it just wrote.
    struct statistics_slot_t {
      GLuint buffer {};
      GLsync fence {};
    };

    static constexpr std::size_t statistics_failure_limit {30};
    std::array<statistics_slot_t, 2> statistics_slots {};
    std::size_t statistics_index {0};
    std::size_t statistics_failures {0};
    std::uint64_t sequence;
    egl::rgb_t rgb;

    int offset_x, offset_y;
    bool pq_rgb10 {false};
    std::uint16_t game_hdr_source_peak_nits {};
  };

  /**
   * This is a private structure of FFmpeg, I need this to manually create
   * a VAAPI hardware context
   *
   * xdisplay will not be used internally by FFmpeg
   */
  typedef struct VAAPIDevicePriv {
    union {
      void *xdisplay;
      int fd;
    } drm;

    int drm_fd;
  } VAAPIDevicePriv;

  /**
   * VAAPI connection details.
   *
   * Allocated as AVHWDeviceContext.hwctx
   */
  typedef struct AVVAAPIDeviceContext {
    /**
     * The VADisplay handle, to be filled by the user.
     */
    va::VADisplay display;
    /**
     * Driver quirks to apply - this is filled by av_hwdevice_ctx_init(),
     * with reference to a table of known drivers, unless the
     * AV_VAAPI_DRIVER_QUIRK_USER_SET bit is already present.  The user
     * may need to refer to this field when performing any later
     * operations using VAAPI with the same VADisplay.
     */
    unsigned int driver_quirks;
  } AVVAAPIDeviceContext;

  static void __log(void *level, const char *msg) {
    BOOST_LOG(*(boost::log::sources::severity_logger<int> *) level) << msg;
  }

  static void vaapi_hwdevice_ctx_free(AVHWDeviceContext *ctx) {
    auto hwctx = (AVVAAPIDeviceContext *) ctx->hwctx;
    auto priv = (VAAPIDevicePriv *) ctx->user_opaque;

    vaTerminate(hwctx->display);
    close(priv->drm_fd);
    av_freep(&priv);
  }

  int vaapi_init_avcodec_hardware_input_buffer(platf::avcodec_encode_device_t *base, AVBufferRef **hw_device_buf) {
    auto va = (va::va_t *) base;
    auto fd = dup(va->file.el);

    auto *priv = (VAAPIDevicePriv *) av_mallocz(sizeof(VAAPIDevicePriv));
    priv->drm_fd = fd;

    auto fg = util::fail_guard([fd, priv]() {
      close(fd);
      av_free(priv);
    });

    va::display_t display {vaGetDisplayDRM(fd)};
    if (!display) {
      BOOST_LOG(error) << "Couldn't open a va display from DRM on the encoding GPU"sv;
      return -1;
    }

    va->va_display = display.get();

    vaSetErrorCallback(display.get(), __log, &error);
    vaSetInfoCallback(display.get(), __log, &info);

    int major, minor;
    auto status = vaInitialize(display.get(), &major, &minor);
    if (status) {
      BOOST_LOG(error) << "Couldn't initialize va display: "sv << vaErrorStr(status);
      return -1;
    }

    BOOST_LOG(info) << "vaapi vendor: "sv << vaQueryVendorString(display.get());
    platf::note_vaapi_encode_gpu(fd);

    *hw_device_buf = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_VAAPI);
    auto ctx = (AVHWDeviceContext *) (*hw_device_buf)->data;
    auto hwctx = (AVVAAPIDeviceContext *) ctx->hwctx;

    // Ownership of the VADisplay and DRM fd is now ours to manage via the free() function
    hwctx->display = display.release();
    ctx->user_opaque = priv;
    ctx->free = vaapi_hwdevice_ctx_free;
    fg.disable();

    auto err = av_hwdevice_ctx_init(*hw_device_buf);
    if (err) {
      char err_str[AV_ERROR_MAX_STRING_SIZE] {0};
      BOOST_LOG(error) << "Failed to create FFMpeg hardware device context: "sv << av_make_error_string(err_str, AV_ERROR_MAX_STRING_SIZE, err);

      return err;
    }

    return 0;
  }

  static bool query(display_t::pointer display, VAProfile profile) {
    std::vector<VAEntrypoint> entrypoints;
    entrypoints.resize(vaMaxNumEntrypoints(display));

    int count;
    auto status = vaQueryConfigEntrypoints(display, profile, entrypoints.data(), &count);
    if (status) {
      BOOST_LOG(error) << "Couldn't query entrypoints: "sv << vaErrorStr(status);
      return false;
    }
    entrypoints.resize(count);

    for (auto entrypoint : entrypoints) {
      if (entrypoint == VAEntrypointEncSlice || entrypoint == VAEntrypointEncSliceLP) {
        return true;
      }
    }

    return false;
  }

  bool validate(int fd) {
    va::display_t display {vaGetDisplayDRM(fd)};
    if (!display) {
      char string[1024];

      auto bytes = readlink(std::format("/proc/self/fd/{}", fd).c_str(), string, sizeof(string));

      std::string_view render_device {string, (std::size_t) bytes};

      BOOST_LOG(error) << "Couldn't open a va display from DRM with device: "sv << render_device;
      return false;
    }

    int major, minor;
    auto status = vaInitialize(display.get(), &major, &minor);
    if (status) {
      BOOST_LOG(error) << "Couldn't initialize va display: "sv << vaErrorStr(status);
      return false;
    }

    if (!query(display.get(), VAProfileH264Main)) {
      return false;
    }

    if (video::active_hevc_mode > 1 && !query(display.get(), VAProfileHEVCMain)) {
      return false;
    }

    if (video::active_hevc_mode > 2 && !query(display.get(), VAProfileHEVCMain10)) {
      return false;
    }

    // AV1Profile0 covers both 8 and 10 bit 4:2:0, so one question is enough.
    // Asked only when the user pinned AV1 on, the same as HEVC above.
    if (video::active_av1_mode > 1 && !query(display.get(), VAProfileAV1Profile0)) {
      BOOST_LOG(error) << "This GPU cannot encode AV1, which av1_mode requires"sv;
      return false;
    }

    return true;
  }

  encode_caps_t encode_capability(int fd) {
    va::display_t display {vaGetDisplayDRM(fd)};
    if (!display) {
      return {};
    }
    // libva reports its driver search on stderr; a ranking pass is not the
    // place for it.
    vaSetErrorCallback(display.get(), nullptr, nullptr);
    vaSetInfoCallback(display.get(), nullptr, nullptr);

    int major, minor;
    if (vaInitialize(display.get(), &major, &minor) != VA_STATUS_SUCCESS) {
      return {};
    }

    const auto encode_entrypoint = [&](VAProfile profile) -> int {
      std::vector<VAEntrypoint> entrypoints(vaMaxNumEntrypoints(display.get()));
      int count = 0;
      if (vaQueryConfigEntrypoints(display.get(), profile, entrypoints.data(), &count) != VA_STATUS_SUCCESS) {
        return 0;
      }
      entrypoints.resize(count);
      const auto found = std::ranges::find_if(entrypoints, [](VAEntrypoint entrypoint) {
        return entrypoint == VAEntrypointEncSlice || entrypoint == VAEntrypointEncSliceLP;
      });
      return found == entrypoints.end() ? 0 : (int) *found;
    };

    const auto encodes = [&](VAProfile profile) {
      return encode_entrypoint(profile) != 0;
    };

    if (!encodes(VAProfileH264Main) && !encodes(VAProfileH264High)) {
      return {};
    }
    encode_caps_t caps;
    caps.codecs = 1;
    if (encodes(VAProfileHEVCMain)) {
      caps.codecs |= 2;
    }
    if (encodes(VAProfileHEVCMain10)) {
      caps.codecs |= 4;
    }
    if (encodes(VAProfileAV1Profile0)) {
      caps.codecs |= 8;
    }

    // The largest frame this encoder will take. Codec support alone is not
    // enough to choose between two GPUs: an old integrated GPU can encode
    // everything at 1080p and nothing at 4K, which is worth knowing even when
    // it does not decide the ranking.
    if (const auto entrypoint = encode_entrypoint(VAProfileH264High); entrypoint) {
      std::array<VAConfigAttrib, 2> attrs {
        VAConfigAttrib {VAConfigAttribMaxPictureWidth},
        VAConfigAttrib {VAConfigAttribMaxPictureHeight},
      };
      if (vaGetConfigAttributes(display.get(), VAProfileH264High, (VAEntrypoint) entrypoint, attrs.data(), (int) attrs.size()) == VA_STATUS_SUCCESS) {
        // A driver that has no opinion reports 0, or every bit set.
        const auto usable = [](unsigned int value) {
          return value > 0 && value != ~0U && value <= 0xFFFFU ? (int) value : 0;
        };
        caps.max_width = usable(attrs[0].value);
        caps.max_height = usable(attrs[1].value);
      }
    }
    return caps;
  }

  std::unique_ptr<platf::avcodec_encode_device_t> make_avcodec_encode_device(int width, int height, file_t &&card, int offset_x, int offset_y, bool vram, bool pq_rgb10) {
    if (vram) {
      auto egl = std::make_unique<va::va_vram_t>();
      if (egl->init(width, height, std::move(card), offset_x, offset_y, pq_rgb10)) {
        return nullptr;
      }

      return egl;
    }

    else {
      auto egl = std::make_unique<va::va_ram_t>();
      if (egl->init(width, height, std::move(card))) {
        return nullptr;
      }

      return egl;
    }
  }

  std::unique_ptr<platf::avcodec_encode_device_t> make_avcodec_encode_device(int width, int height, int offset_x, int offset_y, bool vram) {
    file_t file {platf::open_encode_render_node()};
    if (file.el < 0) {
      BOOST_LOG(error) << "Couldn't open a GPU to encode on"sv;
      return nullptr;
    }

    return make_avcodec_encode_device(width, height, std::move(file), offset_x, offset_y, vram);
  }

  std::unique_ptr<platf::avcodec_encode_device_t> make_avcodec_encode_device(int width, int height, bool vram) {
    return make_avcodec_encode_device(width, height, 0, 0, vram);
  }
}  // namespace va
