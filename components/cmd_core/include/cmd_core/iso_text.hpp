#ifndef OBD2_CMD_CORE_ISO_TEXT_HPP
#define OBD2_CMD_CORE_ISO_TEXT_HPP
#include "can_core/bus.hpp"
#include "cmd_core/frame_text.hpp"
#include "isotp_core/pci.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
namespace obd2::cmd {
using ReceiveAllocate = void* (*)(std::size_t);
inline constexpr std::size_t kMaximumIsoFrameLines = 2;
struct IsoLines {
    std::array<FrameText, kMaximumIsoFrameLines> lines{};
    std::size_t count{1};
};

class IsoText final {
  public:
    explicit IsoText(ReceiveAllocate allocate = std::malloc)
        : allocate_(allocate == nullptr ? std::malloc : allocate) {}
    IsoText(const IsoText&) = delete;
    IsoText& operator=(const IsoText&) = delete;
    IsoText(IsoText&&) = delete;
    IsoText& operator=(IsoText&&) = delete;
    ~IsoText();
    [[nodiscard]] bool pending() const {
        return head_ != nullptr;
    }
    [[nodiscard]] std::optional<IsoLines>
    format(const can::Frame& frame, const isotp::Pci& pci, const Presentation& presentation,
           std::optional<std::uint8_t> address = std::nullopt);

  private:
    [[nodiscard]] std::optional<IsoLines> format_first(const can::Frame& frame,
                                                       const isotp::Pci& pci,
                                                       const Presentation& presentation,
                                                       std::optional<std::uint8_t> address);
    [[nodiscard]] std::optional<IsoLines> format_consecutive(const can::Frame& frame,
                                                             const isotp::Pci& pci,
                                                             const Presentation& presentation,
                                                             std::optional<std::uint8_t> address);

    struct Node;
    struct Deleter {
        void operator()(Node* node) const;
    };
    using OwnedNode = std::unique_ptr<Node, Deleter>;
    struct Node {
        std::uint32_t id;
        bool extended;
        std::optional<std::uint8_t> address;
        std::uint32_t remaining;
        OwnedNode next;
    };
    [[nodiscard]] Node* find(const can::Frame& frame, std::optional<std::uint8_t> address) const;
    [[nodiscard]] bool remember(const can::Frame& frame, std::uint32_t remaining,
                                std::optional<std::uint8_t> address);
    void forget(const can::Frame& frame, std::optional<std::uint8_t> address);
    [[nodiscard]] isotp::Pci consecutive_data(const can::Frame& frame, const isotp::Pci& pci,
                                              std::optional<std::uint8_t> address);
    void clear();
    OwnedNode head_;
    ReceiveAllocate allocate_;
};
}
#endif
