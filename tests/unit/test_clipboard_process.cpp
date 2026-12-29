/**
 * @file tests/unit/test_clipboard_process.cpp
 * @brief Clipboard helpers must not inherit the host's streaming descriptors.
 */
  #include <array>
  #include <atomic>
  #include <gtest/gtest.h>
  #include <src/platform/linux/clipboard_process.h>
  #include <src/process.h>
  #include <string>
  #include <sys/socket.h>
  #include <thread>

namespace {
  struct inherited_sockets_t {
    std::array<int, 3> sockets {-1, -1, -1};

    bool open() {
      for (int &fd : sockets) {
        const int original = socket(AF_INET, SOCK_DGRAM, 0);
        if (original < 0) {
          return false;
        }
        // Deliberately inheritable descriptors, above the shell's own fds.
        fd = fcntl(original, F_DUPFD, 100);
        close(original);
        if (fd < 0) {
          return false;
        }
      }
      return true;
    }

    ~inherited_sockets_t() {
      for (int fd : sockets) {
        if (fd >= 0) {
          close(fd);
        }
      }
    }

    std::string check_command() const {
      std::string command;
      for (int fd : sockets) {
        command += "if [ -e /proc/self/fd/" + std::to_string(fd) + " ]; then exit 47; fi; ";
      }
      return command;
    }
  };
}  // namespace

TEST(ClipboardProcessTest, WriterClosesAllThreeInheritedSocketsBeforeExec) {
  inherited_sockets_t sockets;
  ASSERT_TRUE(sockets.open());
  const auto command = sockets.check_command() + "cat >/dev/null";
  const char *arguments[] = {"sh", "-c", command.c_str(), nullptr};
  platf::clipboard::pipe_t helper("/bin/sh", arguments, true);
  ASSERT_NE(helper.get(), nullptr);
  EXPECT_TRUE(helper.write("clipboard text"));
  for (int fd : sockets.sockets) {
    EXPECT_NE(fcntl(fd, F_GETFD), -1);  // Parent ownership is preserved.
  }
}

TEST(ClipboardProcessTest, ReaderClosesAllThreeInheritedSocketsBeforeExec) {
  inherited_sockets_t sockets;
  ASSERT_TRUE(sockets.open());
  const auto command = sockets.check_command() + "printf isolated";
  const char *arguments[] = {"sh", "-c", command.c_str(), nullptr};
  platf::clipboard::pipe_t helper("/bin/sh", arguments, false);
  ASSERT_NE(helper.get(), nullptr);
  char content[32] {};
  const auto bytes = fread(content, 1, sizeof(content), helper.get());
  EXPECT_EQ(std::string(content, bytes), "isolated");
  EXPECT_TRUE(helper.finish());
}

TEST(ClipboardProcessTest, WritesTheEntireClipboardLimit) {
  const char *arguments[] = {"sh", "-c", "[ \"$(wc -c)\" = 65536 ]", nullptr};
  platf::clipboard::pipe_t helper("/bin/sh", arguments, true);
  ASSERT_NE(helper.get(), nullptr);
  EXPECT_TRUE(helper.write(std::string(64 * 1024, 'x')));
}

TEST(ClipboardProcessTest, AcceptsAnEmptyClipboard) {
  const char *arguments[] = {"sh", "-c", "[ \"$(wc -c)\" = 0 ]", nullptr};
  platf::clipboard::pipe_t helper("/bin/sh", arguments, true);
  EXPECT_TRUE(helper.write(""));
}

TEST(ClipboardProcessTest, FailedWriterDoesNotRaiseSigpipeOrChangeTheSignalMask) {
  sigset_t previous;
  ASSERT_EQ(pthread_sigmask(SIG_SETMASK, nullptr, &previous), 0);
  const char *arguments[] = {"false", nullptr};
  platf::clipboard::pipe_t helper("/bin/false", arguments, true);
  ASSERT_NE(helper.get(), nullptr);
  EXPECT_FALSE(helper.write(std::string(64 * 1024, 'x')));
  sigset_t current;
  ASSERT_EQ(pthread_sigmask(SIG_SETMASK, nullptr, &current), 0);
  EXPECT_EQ(sigismember(&current, SIGPIPE), sigismember(&previous, SIGPIPE));
}

TEST(ClipboardProcessTest, ReportsAnExecutableThatCannotBeStarted) {
  const char *arguments[] = {"does-not-exist", nullptr};
  platf::clipboard::pipe_t helper("/hermes-test/does-not-exist", arguments, true);
  EXPECT_FALSE(helper.write("clipboard text"));
}

TEST(ClipboardProcessTest, ReportsAReaderThatFails) {
  const char *arguments[] = {"false", nullptr};
  platf::clipboard::pipe_t helper("/bin/false", arguments, false);
  ASSERT_NE(helper.get(), nullptr);
  EXPECT_EQ(fgetc(helper.get()), EOF);
  EXPECT_FALSE(helper.finish());
}

TEST(ClipboardProcessTest, ReadsWhatTheHelperWrites) {
  const char *arguments[] = {"sh", "-c", "printf 'clipboard text'", nullptr};
  EXPECT_EQ(platf::clipboard::pipe_t("/bin/sh", arguments, false).read(64), "clipboard text");
  EXPECT_EQ(platf::clipboard::pipe_t("/bin/sh", arguments, false).read(4), std::nullopt);
}

TEST(ClipboardProcessTest, AReaderThatHangsIsKilled) {
  // A frozen program that owns the clipboard: some of it arrives, never the end.
  const char *arguments[] = {"sh", "-c", "printf part; exec sleep 20", nullptr};
  const auto start = std::chrono::steady_clock::now();
  EXPECT_EQ(platf::clipboard::pipe_t("/bin/sh", arguments, false, std::chrono::milliseconds {200}).read(64), std::nullopt);
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds {10});
}

TEST(ClipboardProcessTest, AWriterThatHangsIsKilled) {
  // More than a pipe holds, to a helper that never reads it.
  const char *arguments[] = {"sleep", "20", nullptr};
  for (const std::size_t size : {std::size_t {4}, std::size_t {1024 * 1024}}) {
    const auto start = std::chrono::steady_clock::now();
    EXPECT_FALSE(platf::clipboard::pipe_t("/bin/sleep", arguments, true, std::chrono::milliseconds {200}).write(std::string(size, 'x')));
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds {10});
  }
}

TEST(ClipboardProcessTest, KeepsTheResultWhileTheAppReaperRuns) {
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
