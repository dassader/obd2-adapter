#ifndef OBD2_HOST_LINK_REMOTE_HPP
#define OBD2_HOST_LINK_REMOTE_HPP

#include <span>
#include <string>
#include <string_view>

namespace obd2::link {
[[nodiscard]] bool configure_remote(std::string_view value);
[[nodiscard]] std::string remote_status();
[[nodiscard]] std::string remote_stats();

class RemoteChannel {
  public:
    RemoteChannel() = default;
    virtual ~RemoteChannel() = default;
    RemoteChannel(const RemoteChannel&) = delete;
    RemoteChannel& operator=(const RemoteChannel&) = delete;
    RemoteChannel(RemoteChannel&&) = delete;
    RemoteChannel& operator=(RemoteChannel&&) = delete;
    [[nodiscard]] virtual bool active() const = 0;
    // Positive byte count, zero if idle, negative on disconnect.
    [[nodiscard]] virtual int receive(std::span<char> bytes) = 0;
    [[nodiscard]] virtual bool send(std::span<char> bytes) = 0;
    [[nodiscard]] virtual bool wait(unsigned timeout_us) const = 0;
};
}
#endif
