#include "cmd_core/iso_text.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/frame_text.hpp"
#include "isotp_core/pci.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
namespace obd2::cmd {
namespace {
void append_data(FrameText& text, const can::Frame& frame, const isotp::Pci& pci, bool spaces) {
    for (std::uint8_t index = 0; index < pci.data_size; ++index) {
        if (index != 0 && spaces) {
            text.character(' ');
        }
        text.hex(frame.data.at(pci.data_offset + index), HexWidth::kByte);
    }
    if (spaces && pci.data_size != 0) {
        text.character(' ');
    }
}
FrameText segmented_line(const can::Frame& frame, const isotp::Pci& pci, bool spaces) {
    FrameText text;
    text.hex(pci.kind == isotp::Kind::kFirst ? 0 : pci.sequence, HexWidth::kNibble);
    text.character(':');
    if (spaces && pci.data_size != 0) {
        text.character(' ');
    }
    append_data(text, frame, pci, spaces);
    return text;
}
void append_message_length(FrameText& text, std::uint32_t length) {

    constexpr std::string_view kHexDigits{"0123456789ABCDEF"};
    constexpr std::uint32_t kNibbleMask = 0xF;
    constexpr unsigned int kNibbleBits = 4;
    constexpr std::size_t kMinimumDigits = 3;
    std::size_t digits = 1;
    for (auto value = length; value > kNibbleMask; value >>= kNibbleBits) {
        ++digits;
    }
    digits = std::max(digits, kMinimumDigits);
    for (auto index = digits; index != 0; --index) {
        const auto kShift = (index - 1) * kNibbleBits;
        text.character(kHexDigits.at((length >> kShift) & kNibbleMask));
    }
}

FrameText flow_line(const can::Frame& frame, bool spaces, std::optional<std::uint8_t> address) {
    FrameText text;
    text.append("FC:");
    if (spaces && frame.dlc != 0) {
        text.character(' ');
    }
    const auto kPci = address ? std::size_t{1} : std::size_t{0};
    const auto kEnd = static_cast<std::size_t>(frame.dlc);
    for (auto index = kPci; index < kEnd; ++index) {
        if (index != kPci && spaces) {
            text.character(' ');
        }
        text.hex(frame.data.at(index), HexWidth::kByte);
    }
    return text;
}
std::optional<IsoLines> header_line(const can::Frame& frame, const Presentation& presentation,
                                    std::size_t data_size) {

    const auto kText = frame_text(frame, presentation, data_size);
    if (!kText) {
        return std::nullopt;
    }
    IsoLines output;
    output.lines.front() = *kText;
    return output;
}
}
IsoText::~IsoText() {
    clear();
}
void IsoText::Deleter::operator()(Node* node) const {
    std::destroy_at(node);

    std::free(node);
}
IsoText::Node* IsoText::find(const can::Frame& frame, std::optional<std::uint8_t> address) const {
    for (auto* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (node->id == frame.id && node->extended == frame.extended && node->address == address) {
            return node;
        }
    }
    return nullptr;
}
bool IsoText::remember(const can::Frame& frame, std::uint32_t remaining,
                       std::optional<std::uint8_t> address) {
    if (auto* node = find(frame, address)) {
        node->remaining = remaining;
        return true;
    }
    void* storage = allocate_(sizeof(Node));
    if (storage == nullptr) {
        return false;
    }
    OwnedNode node{std::construct_at(static_cast<Node*>(storage), Node{.id = frame.id,
                                                                       .extended = frame.extended,
                                                                       .address = address,
                                                                       .remaining = remaining,
                                                                       .next = nullptr})};
    node->next = std::move(head_);
    head_ = std::move(node);
    return true;
}
void IsoText::forget(const can::Frame& frame, std::optional<std::uint8_t> address) {
    for (auto* link = &head_; *link; link = &((*link)->next)) {
        if ((*link)->id == frame.id && (*link)->extended == frame.extended &&
            (*link)->address == address) {
            auto next = std::move((*link)->next);
            *link = std::move(next);
            return;
        }
    }
}
void IsoText::clear() {
    while (head_) {
        auto next = std::move(head_->next);
        head_ = std::move(next);
    }
}
isotp::Pci IsoText::consecutive_data(const can::Frame& frame, const isotp::Pci& pci,
                                     std::optional<std::uint8_t> address) {
    auto data = pci;
    if (auto* node = find(frame, address)) {
        data.data_size =
            static_cast<std::uint8_t>(std::min<std::uint32_t>(pci.data_size, node->remaining));
        node->remaining -= data.data_size;
        if (node->remaining == 0) {
            forget(frame, address);
        }
    }
    return data;
}
std::optional<IsoLines> IsoText::format_first(const can::Frame& frame, const isotp::Pci& pci,
                                              const Presentation& presentation,
                                              std::optional<std::uint8_t> address) {
    IsoLines output;
    if (!remember(frame, pci.message_length - pci.data_size, address)) {
        return std::nullopt;
    }
    if (presentation.headers) {
        return header_line(frame, presentation, frame.dlc);
    }
    output.count = output.lines.size();
    append_message_length(output.lines.at(0), pci.message_length);
    if (presentation.spaces) {
        output.lines.at(0).character(' ');
    }
    output.lines.at(1) = segmented_line(frame, pci, presentation.spaces);
    return output;
}
std::optional<IsoLines> IsoText::format_consecutive(const can::Frame& frame, const isotp::Pci& pci,
                                                    const Presentation& presentation,
                                                    std::optional<std::uint8_t> address) {
    IsoLines output;
    const auto kData = consecutive_data(frame, pci, address);
    if (presentation.headers) {
        return header_line(frame, presentation, std::size_t{kData.data_offset} + kData.data_size);
    }
    output.lines.at(0) = segmented_line(frame, kData, presentation.spaces);
    return output;
}
std::optional<IsoLines> IsoText::format(const can::Frame& frame, const isotp::Pci& pci,
                                        const Presentation& presentation,
                                        std::optional<std::uint8_t> address) {
    IsoLines output;
    switch (pci.kind) {
    case isotp::Kind::kSingle:
        forget(frame, address);
        if (presentation.headers) {
            return header_line(frame, presentation, std::size_t{pci.data_offset} + pci.data_size);
        }
        append_data(output.lines.at(0), frame, pci, presentation.spaces);
        return output;
    case isotp::Kind::kFirst:
        return format_first(frame, pci, presentation, address);
    case isotp::Kind::kConsecutive:
        return format_consecutive(frame, pci, presentation, address);
    case isotp::Kind::kFlow:
        if (presentation.headers) {
            return header_line(frame, presentation, frame.dlc);
        }
        output.lines.at(0) = flow_line(frame, presentation.spaces, address);
        return output;
    default:
        return std::nullopt;
    }
}
}
