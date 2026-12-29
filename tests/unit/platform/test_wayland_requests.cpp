/**
 * @file tests/unit/platform/test_wayland_requests.cpp
 * @brief What wlr-screencopy capture asks of the compositor, read from the connection.
 *
 * No compositor answers here, so these need no display.
 */
#include "../../tests_common.h"

#ifdef HERMES_BUILD_WAYLAND

  #include <array>
  #include <cstdint>
  #include <cstring>
  #include <src/platform/linux/wayland.h>
  #include <sys/socket.h>
  #include <unistd.h>

namespace {
  class WaylandRequests: public ::testing::Test {
  protected:
    void SetUp() override {
      ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets.data()), 0);
      ASSERT_TRUE(display.init_from_fd(sockets[0]));
      registry = wl_display_get_registry(display.get());
      screencopy = static_cast<zwlr_screencopy_manager_v1 *>(wl_registry_bind(registry, 1, &zwlr_screencopy_manager_v1_interface, 3));
      dmabuf_interface = static_cast<zwp_linux_dmabuf_v1 *>(wl_registry_bind(registry, 2, &zwp_linux_dmabuf_v1_interface, 3));
      output = static_cast<wl_output *>(wl_registry_bind(registry, 3, &wl_output_interface, 1));
      sent(0, 0);
    }

    void TearDown() override {
      wl_output_destroy(output);
      zwp_linux_dmabuf_v1_destroy(dmabuf_interface);
      zwlr_screencopy_manager_v1_destroy(screencopy);
      wl_registry_destroy(registry);
      close(sockets[1]);
    }

    template<class Object>
    static std::uint32_t id(Object *object) {
      return wl_proxy_get_id(reinterpret_cast<wl_proxy *>(object));
    }

    /// How often this request was sent to the object since the last call.
    int sent(std::uint32_t object, std::uint32_t opcode) {
      wl_display_flush(display.get());
      std::array<std::uint8_t, 4096> bytes;
      const auto size = recv(sockets[1], bytes.data(), bytes.size(), MSG_DONTWAIT);
      int count = 0;
      for (ssize_t at = 0; at + 8 <= size;) {
        std::uint32_t header[2];
        std::memcpy(header, bytes.data() + at, sizeof(header));
        if (header[0] == object && (header[1] & 0xffff) == opcode) {
          ++count;
        }
        at += header[1] >> 16;
      }
      return count;
    }

    std::array<int, 2> sockets {-1, -1};
    wl::display_t display;
    wl_registry *registry {};
    zwlr_screencopy_manager_v1 *screencopy {};
    zwp_linux_dmabuf_v1 *dmabuf_interface {};
    wl_output *output {};
  };
}  // namespace

TEST_F(WaylandRequests, AFrameTheCompositorStillOwesIsNotAskedForAgain) {
  wl::dmabuf_t dmabuf;
  dmabuf.listen(screencopy, dmabuf_interface, output, false);
  EXPECT_EQ(sent(id(screencopy), ZWLR_SCREENCOPY_MANAGER_V1_CAPTURE_OUTPUT), 1);

  // The snapshot timed out and the next one starts.
  dmabuf.listen(screencopy, dmabuf_interface, output, false);
  EXPECT_EQ(sent(id(screencopy), ZWLR_SCREENCOPY_MANAGER_V1_CAPTURE_OUTPUT), 0);

  dmabuf.status = wl::dmabuf_t::READY;
  dmabuf.listen(screencopy, dmabuf_interface, output, false);
  EXPECT_EQ(sent(id(screencopy), ZWLR_SCREENCOPY_MANAGER_V1_CAPTURE_OUTPUT), 1);
}

TEST_F(WaylandRequests, TheBufferParametersOfAFrameAreDestroyed) {
  wl::dmabuf_t dmabuf;
  auto *frame = zwlr_screencopy_manager_v1_capture_output(screencopy, 0, output);
  zwlr_screencopy_frame_v1_set_user_data(frame, &dmabuf);

  auto *created = zwp_linux_dmabuf_v1_create_params(dmabuf_interface);
  auto *buffer = zwp_linux_buffer_params_v1_create_immed(created, 1, 1, 0, 0);
  const auto created_id = id(created);
  sent(0, 0);
  wl::dmabuf_t::buffer_params_created(frame, created, buffer);
  EXPECT_EQ(sent(created_id, ZWP_LINUX_BUFFER_PARAMS_V1_DESTROY), 1);

  auto *failed = zwp_linux_dmabuf_v1_create_params(dmabuf_interface);
  const auto failed_id = id(failed);
  sent(0, 0);
  wl::dmabuf_t::buffer_params_failed(frame, failed);
  EXPECT_EQ(sent(failed_id, ZWP_LINUX_BUFFER_PARAMS_V1_DESTROY), 1);
}

#endif
