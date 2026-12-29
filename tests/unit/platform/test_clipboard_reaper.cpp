/**
 * @file tests/unit/platform/test_clipboard_reaper.cpp
 * @brief A clipboard helper keeps its result while Hermes reaps children.
 */
#include "../../tests_common.h"

#include <src/platform/linux/clipboard_process.h>
#include <src/process.h>

#include <atomic>
#include <thread>

TEST(ClipboardReaperTest, KeepsTheResultWhileTheAppReaperRuns) {
  // The stream loop reaps stray children for every control message.
  std::atomic<bool> stop {false};
  std::thread reaper([&stop]() {
    while (!stop) {
      proc::proc.running();
      std::this_thread::yield();
    }
  });

  const char *reader[] = {"sh", "-c", "printf 'clipboard text'", nullptr};
  const char *writer[] = {"sh", "-c", "cat >/dev/null", nullptr};
  int lost = 0;
  for (int i = 0; i < 50; ++i) {
    lost += platf::clipboard::pipe_t("/bin/sh", reader, false).read(64) != "clipboard text";
    lost += !platf::clipboard::pipe_t("/bin/sh", writer, true).write("clipboard text");
  }
  stop = true;
  reaper.join();

  EXPECT_EQ(lost, 0);
}
