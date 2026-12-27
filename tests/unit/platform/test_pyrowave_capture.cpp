/**
 * @file tests/unit/platform/test_pyrowave_capture.cpp
 * @brief Tests for how each capture hands its frames to PyroWave.
 */
#include "../../tests_common.h"

#ifdef __linux__

  #include "src/platform/linux/pyrowave_capture.h"

using platf::gpu_kind_e;
using platf::mem_type_e;
using pyrowave::hermes_route;
using pyrowave::hermes_route_e;

TEST(PyrowaveCapture, PrivateKwinServesHardwareEncodersInEightBit) {
  EXPECT_TRUE(pyrowave::uploads_private_kwin(mem_type_e::vaapi, false));
  EXPECT_TRUE(pyrowave::uploads_private_kwin(mem_type_e::cuda, false));
}

TEST(PyrowaveCapture, PrivateKwinKeepsItsOtherConversions) {
  EXPECT_FALSE(pyrowave::uploads_private_kwin(mem_type_e::system, false));
  EXPECT_FALSE(pyrowave::uploads_private_kwin(mem_type_e::vulkan, false));
  EXPECT_FALSE(pyrowave::uploads_private_kwin(mem_type_e::vulkan, true));
  for (const auto memory : {mem_type_e::system, mem_type_e::vaapi, mem_type_e::cuda}) {
    EXPECT_TRUE(pyrowave::uploads_private_kwin(memory, true));
  }
}

TEST(PyrowaveCapture, HermesKmsServesPyrowaveInSystemMemory) {
  EXPECT_EQ(hermes_route(mem_type_e::system, true, false), hermes_route_e::cpu_copy);
}

TEST(PyrowaveCapture, HermesKmsRefusesSystemMemoryForOtherCodecs) {
  EXPECT_EQ(hermes_route(mem_type_e::system, false, false), hermes_route_e::refused);
  EXPECT_EQ(hermes_route(mem_type_e::unknown, true, false), hermes_route_e::refused);
}

TEST(PyrowaveCapture, HermesKmsKeepsTheRoutesOfHardwareEncoders) {
  for (const bool pyrowave : {false, true}) {
    EXPECT_EQ(hermes_route(mem_type_e::cuda, pyrowave, false), hermes_route_e::cpu_copy);
    EXPECT_EQ(hermes_route(mem_type_e::vaapi, pyrowave, false), hermes_route_e::zero_copy);
    EXPECT_EQ(hermes_route(mem_type_e::vaapi, pyrowave, true), hermes_route_e::cpu_copy);
    EXPECT_EQ(hermes_route(mem_type_e::vulkan, pyrowave, false), hermes_route_e::zero_copy);
  }
}

TEST(PyrowaveCapture, ImportsOnTheGpuTheBuffersComeFrom) {
  const std::vector<platf::gpu_node_t> gpus {{"card", gpu_kind_e::card}, {"built-in", gpu_kind_e::built_in}};
  EXPECT_EQ(pyrowave::import_gpu("built-in", "", gpus), "built-in");
  EXPECT_EQ(pyrowave::import_gpu("built-in", "adapter", gpus), "built-in");
}

TEST(PyrowaveCapture, ImportsOnTheAdapterOrBestGpuWhenTheSourceIsUnknown) {
  const std::vector<platf::gpu_node_t> gpus {{"card", gpu_kind_e::card}, {"built-in", gpu_kind_e::built_in}};
  EXPECT_EQ(pyrowave::import_gpu("", "adapter", gpus), "adapter");
  EXPECT_EQ(pyrowave::import_gpu("", "", gpus), "card");
}

#endif
