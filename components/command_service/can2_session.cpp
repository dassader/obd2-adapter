#include "can2_session.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/command_extension.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/interpreter.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/session.hpp"
#include "config_nvs/nvs_store.hpp"
#include "device_clock.hpp"
#include "esp_err.h"
#include "host_link/remote.hpp"
#include "host_link/wireless.hpp"
#include "lwip/sockets.h"
#include "session_settings.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <span>
#include <sys/select.h>

namespace obd2 {
namespace {
DeviceClock& session_clock() {
    static DeviceClock clock;
    return clock;
}
class SocketStream final : public cmd::Input, public cmd::Output {
  public:
    explicit SocketStream(link::TcpConnection connection) : connection_(connection) {}
    [[nodiscard]] bool connected() const override {
        if (!link::tcp_network_active(connection_.generation)) {
            return false;
        }
        if (connection_.remote != nullptr) {
            return connection_.remote->active();
        }
        char byte{};
        const int kCount = recv(connection_.socket, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
        return kCount > 0 || (kCount < 0 && would_block());
    }
    cmd::InputResult read(char& byte) override {
        if (!link::tcp_network_active(connection_.generation) ||
            (connection_.remote != nullptr && !connection_.remote->active())) {
            return cmd::InputResult::kDisconnected;
        }
        if (offset_ == length_) {
            const int kCount = receive();
            if (kCount <= 0) {
                return kCount == 0 ? cmd::InputResult::kEmpty : cmd::InputResult::kDisconnected;
            }
            length_ = static_cast<std::size_t>(kCount);
            offset_ = 0;
        }
        byte = buffer_.at(offset_++);
        return cmd::InputResult::kByte;
    }
    bool write(std::span<const char> bytes) override {
        return std::ranges::all_of(bytes, [this](char byte) {
            if (pending_ == output_.size() && !flush()) {
                return false;
            }
            output_.at(pending_++) = byte;
            return true;
        });
    }
    bool flush() override {
        auto bytes = std::span{output_}.first(pending_);
        pending_ = 0;
        if (connection_.remote != nullptr) {
            return connection_.remote->send(bytes);
        }
        while (!bytes.empty() && link::tcp_network_active(connection_.generation)) {
            const int kCount = send(connection_.socket, bytes.data(), bytes.size(), 0);
            if (kCount <= 0) {
                return false;
            }
            bytes = bytes.subspan(static_cast<std::size_t>(kCount));
        }
        return bytes.empty();
    }
    [[nodiscard]] bool wait_for_input(unsigned timeout_us) const {
        if (connection_.remote != nullptr) {
            return connection_.remote->wait(timeout_us);
        }
        fd_set reads{};
        FD_ZERO(&reads);
        FD_SET(connection_.socket, &reads);
        timeval timeout{.tv_sec = 0,
                        .tv_usec = static_cast<decltype(timeval::tv_usec)>(timeout_us)};
        return select(connection_.socket + 1, &reads, nullptr, nullptr, &timeout) >= 0;
    }

  private:
    int receive() {
        if (connection_.remote != nullptr) {
            return connection_.remote->receive(buffer_);
        }
        const int kCount = recv(connection_.socket, buffer_.data(), buffer_.size(), MSG_DONTWAIT);
        if (kCount == 0) {
            return -1;
        }
        return kCount < 0 && would_block() ? 0 : kCount;
    }
    static bool would_block() {
        return errno == EAGAIN || errno == EWOULDBLOCK;
    }
    link::TcpConnection connection_;
    static constexpr std::size_t kBufferSize = 512;
    std::array<char, kBufferSize> buffer_{};
    std::array<char, kBufferSize> output_{};
    std::size_t pending_{};
    std::size_t offset_{};
    std::size_t length_{};
};

class Client {
  public:
    void run(can::Bus& bus, SocketStream& stream) {
        interpreter_.attach_bus(bus);
        interpreter_.attach_protocol_storage(settings_);
        interpreter_.attach_identity_storage(settings_);
        interpreter_.attach_clock(session_clock());
        interpreter_.attach_waiter(session_clock());
        periodic_.attach(interpreter_.state(), interpreter_.periodic_messages(), bus,
                         session_clock());
        periodic_.set_policy(cmd::kDefaultPeriodicPolicy);
        interpreter_.attach_periodic(periodic_);
        while (stream.connected() && session_.receive(stream, stream) && stream.flush()) {
            bus.poll();
            const auto kSent = periodic_.poll_idle();
            constexpr unsigned kMaxWaitUs = 10000;
            const auto kNow = session_clock().now_us();
            const auto kDue = periodic_.next_deadline_us(false).value_or(kNow + kMaxWaitUs);
            auto wait = std::uint64_t{kMaxWaitUs};
            if (kDue > kNow) {
                wait = std::min(wait, kDue - kNow);
            } else if (kSent != 0) {
                wait = 1;
            }
            if (!stream.wait_for_input(static_cast<unsigned>(wait))) {
                break;
            }
        }
    }

  private:
    config::NvsStore board_;
    SessionSettings settings_{board_};
    cmd::Interpreter interpreter_;
    cmd::CommandExtensions extensions_{{}};
    cmd::Session session_{interpreter_, extensions_, session_clock()};
    cmd::PeriodicService periodic_;
};

ParallelBus& factory() {
    static ParallelBus value{};
    return value;
}
void serve(link::TcpConnection connection) {
    const auto kAcquire = factory();
    auto* bus = kAcquire();
    if (bus == nullptr) {
        return;
    }
    std::unique_ptr<Client> client{new (std::nothrow) Client{}};
    if (client) {
        SocketStream stream{connection};
        client->run(*bus, stream);
        static_cast<void>(bus->close());
    }
}
}
esp_err_t initialize_can2_session(ParallelBus acquire) {
    factory() = acquire;
    const auto kResult = session_clock().initialize();
    if (kResult == ESP_OK) {
        link::register_parallel_client(serve);
    }
    return kResult;
}
}
