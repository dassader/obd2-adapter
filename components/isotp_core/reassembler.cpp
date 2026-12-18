#include "isotp_core/reassembler.hpp"

#include "can_core/bus.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/pci.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
namespace obd2::isotp {
namespace {
constexpr std::uint8_t kSequenceMask = 0xF;
}
bool Reassembler::matches(const can::Frame& frame) const {
    return matches_address(address_, frame);
}
bool Reassembler::valid_start(const can::Frame& frame, const Pci& pci) const {

    return frame.dlc == can::kMaximumDataLength ||
           (pci.kind == Kind::kSingle && !options_.require_padding);
}
Reception Reassembler::accept(const can::Frame& frame) {
    if (!matches(frame)) {
        return {};
    }
    const auto kPci = decode(frame, address_.extension.has_value(), options_.zero_single);
    if (!kPci) {
        return {.event = ReceiveEvent::kMalformed};
    }
    switch (kPci->kind) {
    case Kind::kSingle:
    case Kind::kFirst:
        return valid_start(frame, *kPci) ? start(frame, *kPci)
                                         : Reception{.event = ReceiveEvent::kMalformed};
    case Kind::kConsecutive:
        return consecutive(frame, *kPci);
    case Kind::kFlow:
    default:
        return {};
    }
}
Reception Reassembler::start(const can::Frame& frame, const Pci& pci) {
    const bool kReplaced = active();
    abort();
    if (pci.message_length > storage_.size()) {
        return {.event = ReceiveEvent::kOverflow, .replaced = kReplaced};
    }
    message_length_ = pci.message_length;
    append(frame, pci, pci.data_size);
    complete_ = received_ == message_length_;
    return {.event = complete_ ? ReceiveEvent::kComplete : ReceiveEvent::kStarted,
            .replaced = kReplaced};
}
Reception Reassembler::consecutive(const can::Frame& frame, const Pci& pci) {
    if (!active()) {
        return {};
    }
    const auto kRemaining = std::size_t{message_length_} - received_;
    const auto kRequired = std::min(kRemaining, can::kMaximumDataLength - pci.data_offset);
    if (pci.data_size < kRequired && !options_.require_padding) {

        return {};
    }
    if (pci.sequence != expected_sequence_) {
        abort();
        return {.event = ReceiveEvent::kSequenceError};
    }
    if (options_.require_padding && frame.dlc != can::kMaximumDataLength) {
        abort();
        return {.event = ReceiveEvent::kLengthError};
    }
    append(frame, pci, kRequired);
    expected_sequence_ = static_cast<std::uint8_t>((expected_sequence_ + 1) & kSequenceMask);
    complete_ = received_ == message_length_;
    return {.event = complete_ ? ReceiveEvent::kComplete : ReceiveEvent::kProgress};
}
void Reassembler::append(const can::Frame& frame, const Pci& pci, std::size_t size) {

    const auto kSource = std::span{frame.data}.subspan(pci.data_offset, size);
    std::ranges::copy(kSource, storage_.subspan(received_).begin());
    received_ += size;
}
void Reassembler::abort() {
    message_length_ = 0;
    received_ = 0;
    expected_sequence_ = 1;
    complete_ = false;
}
}
