#pragma once

#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include "crec_history.h"

namespace crec {

static constexpr uint16_t ESP_LOG_PORT = 19843;
static constexpr uint32_t MMI_REPLY_TTL_MS = 65000U;

// IPv4 addresses in network byte order. A confirmed PORT response is required
// on this station connection. EspLog.java only connects and reads; no commands.
struct LogAccess {
  uint32_t local, peer, confirmedAt;
  static LogAccess station(uint32_t local, uint32_t target, uint32_t gateway,
                           uint32_t confirmedAt) {
    if (target != gateway || local == target) return {};
    return {local, target, confirmedAt};
  }
  bool allowed(uint32_t now) const {
    return local && peer && now-confirmedAt < MMI_REPLY_TTL_MS;
  }
};

class LogServer {
 public:
  LogServer() = default;
  LogServer(const LogServer&) = delete;
  LogServer& operator=(const LogServer&) = delete;
  ~LogServer() { stop(); }

  // At most one accept and one small nonblocking send per call.
  void poll(History& history, const LogAccess& access, uint32_t now) {
    history.expire(now);
    if (!access.allowed(now)) {
      stop();
      return;
    }
    if (local_ != access.local || peer_ != access.peer) {
      stop();
      local_ = access.local;
      peer_ = access.peer;
      retryAt_ = now;
    }
    if (listener_ < 0) {
      if (static_cast<int32_t>(now-retryAt_) < 0) return;
      retryAt_ = now + 3000U;
      if (!start()) return;
    }
    if (client_ < 0) {
      sockaddr_in remote{};
      socklen_t len = sizeof(remote);
      int fd = ::accept(listener_, reinterpret_cast<sockaddr*>(&remote), &len);
      if (fd < 0) {
        if (!temporaryError()) closeFd(listener_);
        return;
      }
      if (remote.sin_family != AF_INET || remote.sin_addr.s_addr != peer_ || !nonblocking(fd)) {
        closeFd(fd);
        return;
      }
#ifdef SO_NOSIGPIPE
      int yes = 1;
      setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
      reader_ = history.snapshot(now);
      started_ = now;
      client_ = fd;
      offset_ = length_ = 0;
    }
    if (now-started_ >= LOG_SEND_MS) {
      closeFd(client_);
      return;
    }
    if (offset_ == length_) {
      length_ = offset_ = 0;
      while (!reader_.finished && sizeof(buffer_)-length_ >= History::LineBytes) {
        size_t n = history.line(reader_, buffer_+length_, sizeof(buffer_)-length_);
        if (!n) {
          closeFd(client_);
          return;
        }
        length_ += n;
      }
    }
#ifdef MSG_NOSIGNAL
    constexpr int flags = MSG_NOSIGNAL;
#else
    constexpr int flags = 0;
#endif
    const auto sent = ::send(client_, buffer_+offset_, length_-offset_, flags);
    if (sent <= 0) {
      if (!sent || !temporaryError()) closeFd(client_);
      return;
    }
    offset_ += size_t(sent);
    if (reader_.finished && offset_ == length_) closeFd(client_);
  }

 private:
  static bool temporaryError() {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
  }
  static bool nonblocking(int fd) {
    return fcntl(fd, F_SETFL, O_NONBLOCK) == 0;
  }
  static void closeFd(int& fd) {
    if (fd >= 0) ::close(fd);
    fd = -1;
  }
  void stop() {
    closeFd(client_);
    closeFd(listener_);
    local_ = peer_ = 0;
  }
  bool start() {
    listener_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener_ < 0) return false;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(ESP_LOG_PORT);
    local.sin_addr.s_addr = local_;
    int yes = 1;
    setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    if (!nonblocking(listener_) ||
        ::bind(listener_, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0 ||
        ::listen(listener_, 1) < 0) {
      closeFd(listener_);
      return false;
    }
    return true;
  }
  int listener_ = -1, client_ = -1;
  uint32_t local_ = 0, peer_ = 0, started_ = 0, retryAt_ = 0;
  History::Reader reader_{};
  char buffer_[1024];
  size_t offset_ = 0, length_ = 0;
};
}  // namespace crec
