#include "command_stream.hpp"

#include "cmd_core/input.hpp"
#include "command_transport.hpp"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"

#include <algorithm>
#include <optional>
#include <span>
#include <string_view>

namespace obd2 {
bool CommandOutput::write(std::span<const char> bytes) {
    return std::ranges::all_of(bytes, [this](char byte) {
        if (length_ == pending_.size() && !flush()) {
            return false;
        }
        pending_.at(length_++) = byte;
        return true;
    });
}
bool CommandOutput::flush() {
    const auto kLength = length_;
    length_ = 0;
    return kLength == 0 ||
           transport_->write(std::string_view{pending_.data(), kLength}, session_) == ESP_OK;
}
bool CommandInput::connected() const {
    return session_ == transport_->session();
}
std::optional<cmd::InputResult> CommandInput::next_packet() {
    if (xQueuePeek(queue_, &packet_, 0) != pdTRUE) {
        return connected() ? cmd::InputResult::kEmpty : cmd::InputResult::kDisconnected;
    }

    if (!connected()) {
        return cmd::InputResult::kDisconnected;
    }
    if (xQueueReceive(queue_, &packet_, 0) != pdTRUE) {
        return cmd::InputResult::kEmpty;
    }
    offset_ = packet_.session == session_ ? 0 : packet_.length;
    return std::nullopt;
}
cmd::InputResult CommandInput::read(char& byte) {
    if (!connected()) {
        return cmd::InputResult::kDisconnected;
    }
    while (offset_ >= packet_.length) {
        if (const auto kResult = next_packet()) {
            return *kResult;
        }
    }
    byte = packet_.bytes.at(offset_++);
    return cmd::InputResult::kByte;
}
}
