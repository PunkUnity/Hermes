/**
 * @file src/capture_clients.h
 * @brief The clients one capture serves.
 */
#pragma once

// standard includes
#include <algorithm>
#include <utility>
#include <vector>

namespace video {
  /**
   * @brief Bring the list of clients up to date before the display is opened for them.
   *
   * The display is opened with the settings of the first client in the list,
   * except for the frame rate; see highest_framerate().
   * Clients come and go while capture waits for a display, so this drops the ones
   * that left and takes in the ones that wait. With nobody left it waits for the
   * next client.
   *
   * @param clients The clients being served, in the order they came.
   * @param waiting The queue new clients arrive in. It stops when the last stream is over.
   * @return False when the queue stopped; the list can be empty then.
   */
  template<class Client, class Queue>
  bool update_capture_clients(std::vector<Client> &clients, Queue &waiting) {
    while (waiting.running()) {
      while (waiting.peek()) {
        if (auto client = waiting.pop()) {
          clients.emplace_back(std::move(*client));
        }
      }
      std::erase_if(clients, [](const Client &client) {
        return !client.images->running();
      });
      if (!clients.empty()) {
        return true;
      }
      if (auto client = waiting.pop()) {
        clients.emplace_back(std::move(*client));
      }
    }
    return false;
  }

  /**
   * @brief The frame rate the display is opened with: the highest any client asked for.
   *
   * Each client's own encoder keeps a slower client at its rate. Clients that only
   * send input get no captured pictures and count only when there are no others.
   */
  template<class Client>
  int highest_framerate(const std::vector<Client> &clients) {
    int framerate = 0;
    for (const auto &client : clients) {
      if (!client.config.input_only) {
        framerate = std::max(framerate, client.config.framerate);
      }
    }
    return framerate == 0 && !clients.empty() ? clients.front().config.framerate : framerate;
  }
}  // namespace video
