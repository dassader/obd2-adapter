#include "cmd_core/flow_pairs.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/numbers.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
namespace obd2::cmd {
namespace {
constexpr std::size_t kStandardDigits = 3;
constexpr std::size_t kExtendedDigits = 8;
constexpr std::size_t kAddressDigits = 2;
std::optional<FlowAddress> endpoint(std::string_view text) {
    const bool kExtended =
        text.size() == kExtendedDigits || text.size() == kExtendedDigits + kAddressDigits;
    const auto kDigits = kExtended ? kExtendedDigits : kStandardDigits;
    if (text.size() != kDigits && text.size() != kDigits + kAddressDigits) {
        return std::nullopt;
    }
    const auto kId = hex_number(text.substr(0, kDigits));
    const auto kMask = kExtended ? can::kExtendedIdMask : can::kStandardIdMask;
    if (!kId || *kId > kMask) {
        return std::nullopt;
    }
    std::optional<std::uint8_t> address;
    if (text.size() != kDigits) {
        const auto kByte = hex_number(text.substr(kDigits));
        if (!kByte) {
            return std::nullopt;
        }
        address = static_cast<std::uint8_t>(*kByte);
    }
    return FlowAddress{.id = *kId, .extended = kExtended, .extension = address};
}
bool same_address(const FlowAddress& lhs, const FlowAddress& rhs) {
    return lhs.id == rhs.id && lhs.extended == rhs.extended && lhs.extension == rhs.extension;
}
bool same_identifier(const FlowAddress& address, const can::Frame& frame) {
    return address.id == frame.id && address.extended == frame.extended;
}
bool matches_extension(const FlowAddress& address, const can::Frame& frame) {
    return !address.extension || (frame.dlc != 0 && frame.data.front() == *address.extension);
}
bool matches_receive(const FlowAddress& address, const can::Frame& frame,
                     std::optional<std::uint8_t> extension) {
    return same_identifier(address, frame) &&
           address.extension.has_value() == extension.has_value() &&
           matches_extension(address, frame);
}

}
std::optional<FlowPair> flow_pair(std::string_view argument) {
    const auto kComma = argument.find(',');
    if (kComma == std::string_view::npos) {
        return std::nullopt;
    }
    const auto kTx = argument.substr(0, kComma);
    const auto kRx = argument.substr(kComma + 1);

    if (kTx.size() != kRx.size()) {
        return std::nullopt;
    }
    const auto kTransmit = endpoint(kTx);
    const auto kReceive = endpoint(kRx);
    return kTransmit && kReceive
               ? std::optional{FlowPair{.transmit = *kTransmit, .receive = *kReceive}}
               : std::nullopt;
}
FlowPairList& FlowPairList::operator=(FlowPairList&& other) noexcept {
    if (this != &other) {
        clear();
        head_ = std::move(other.head_);
        allocate_ = other.allocate_;
    }
    return *this;
}
FlowPairList::~FlowPairList() {
    clear();
}
void FlowPairList::Deleter::operator()(Node* node) const {
    std::destroy_at(node);

    std::free(node);
}
bool FlowPairList::contains(const FlowPair& pair) const {
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (same_address(node->pair.transmit, pair.transmit) &&
            same_address(node->pair.receive, pair.receive)) {
            return true;
        }
    }
    return false;
}
PairInsert FlowPairList::add(const FlowPair& pair) {
    if (contains(pair)) {
        return PairInsert::kDuplicate;
    }
    void* storage = allocate_(sizeof(Node));
    if (storage == nullptr) {
        return PairInsert::kOutOfMemory;
    }
    OwnedNode node{
        std::construct_at(static_cast<Node*>(storage), Node{.pair = pair, .next = nullptr})};
    node->next = std::move(head_);
    head_ = std::move(node);
    return PairInsert::kAdded;
}
PairMatch FlowPairList::find(const can::Frame& received,
                             std::optional<std::uint8_t> default_extension, bool user_data) const {
    PairMatch result;
    if (!can::valid_frame(received) || received.remote) {
        return result;
    }
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        const auto& receive = node->pair.receive;
        if (!matches_receive(receive, received, default_extension)) {
            continue;
        }
        auto candidate = node->pair.transmit;
        if (user_data) {
            candidate.extension.reset();
        }
        if (result.transmit && !same_address(*result.transmit, candidate)) {
            return {.transmit = std::nullopt, .ambiguous = true};
        }
        result.transmit = candidate;
    }
    return result;
}
ReceivePairMatch FlowPairList::find_receive(const FlowAddress& transmit) const {
    ReceivePairMatch result;
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        const auto& candidate = node->pair.transmit;
        if (!same_address(candidate, transmit)) {
            continue;
        }
        if (result.receive && !same_address(*result.receive, node->pair.receive)) {
            return {.receive = std::nullopt, .ambiguous = true};
        }
        result.receive = node->pair.receive;
    }
    return result;
}
void FlowPairList::clear() {
    while (head_) {
        auto next = std::move(head_->next);
        head_ = std::move(next);
    }
}
}
