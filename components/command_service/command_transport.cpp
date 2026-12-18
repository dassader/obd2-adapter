#include "command_transport.hpp"

#include "esp_err.h"
#include "host_link/wireless.hpp"

#include <cstdint>
#include <string_view>

namespace obd2 {
namespace {
class SelectedTransport final : public CommandTransport {
  public:
    esp_err_t start(ReceiveBytes handler) override {
        return link::start(handler);
    }
    [[nodiscard]] std::uint32_t session() const override {
        return link::session();
    }
    esp_err_t write(std::string_view text, std::uint32_t session) override {
        return link::write(text, session);
    }
    [[nodiscard]] std::uint32_t input_queue_wait_ms() const override {
        constexpr std::uint32_t kSocketBackpressureMs = 2000;
        return kSocketBackpressureMs;
    }
};
}
CommandTransport& selected_command_transport() {
    static SelectedTransport transport;
    return transport;
}
}
