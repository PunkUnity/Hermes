/**
 * @file src/platform/linux/pyrowave_capture.h
 * @brief How each capture hands its frames to PyroWave, which has no capture of its own.
 */
#pragma once

// standard includes
#include <string>
#include <vector>

// local includes
#include "gpu_kind.h"
#include "src/platform/common.h"

namespace pyrowave {

  /**
   * @brief Whether private KWin frames are uploaded to a GPU for PyroWave.
   * @details They are in system memory unless Vulkan captures them. 8-bit
   * streams of a system memory encoder have a CPU conversion to fall back on;
   * VA-API and NVENC have none, and there is none for 10 bits.
   */
  constexpr bool uploads_private_kwin(platf::mem_type_e memory, bool ten_bit) {
    return memory != platf::mem_type_e::vulkan && (ten_bit || memory != platf::mem_type_e::system);
  }

  enum class hermes_route_e {
    refused,  ///< No capture suits the encoder.
    cpu_copy,  ///< Frames are copied to memory the CPU can read.
    zero_copy,  ///< Frames stay in the buffers of the display.
  };

  /**
   * @brief How a Hermes-KMS display is captured.
   * @param force_cpu_copy Copy for VA-API too, for tests.
   * @details PyroWave asks for system memory when the host encodes with Vulkan
   * Video or in software. No other codec can use that here.
   */
  constexpr hermes_route_e hermes_route(platf::mem_type_e memory, bool pyrowave, bool force_cpu_copy) {
    switch (memory) {
      case platf::mem_type_e::cuda:
        return hermes_route_e::cpu_copy;
      case platf::mem_type_e::vaapi:
        return force_cpu_copy ? hermes_route_e::cpu_copy : hermes_route_e::zero_copy;
      case platf::mem_type_e::vulkan:
        return hermes_route_e::zero_copy;
      case platf::mem_type_e::system:
        return pyrowave ? hermes_route_e::cpu_copy : hermes_route_e::refused;
      default:
        return hermes_route_e::refused;
    }
  }

  /**
   * @brief The GPU that imports captured DMA-BUFs.
   * @param capture The render node the buffers come from; empty when unknown.
   * @param adapter The adapter the user configured; empty for none.
   * @param gpus The GPUs of this host, graphics cards first.
   */
  inline std::string import_gpu(const std::string &capture, const std::string &adapter, const std::vector<platf::gpu_node_t> &gpus) {
    if (!capture.empty()) {
      return capture;
    }
    if (!adapter.empty()) {
      return adapter;
    }
    return gpus.empty() ? "/dev/dri/renderD128" : gpus.front().path;
  }

}  // namespace pyrowave
