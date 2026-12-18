#ifndef OBD2_CMD_CORE_FILTER_HPP
#define OBD2_CMD_CORE_FILTER_HPP

#include "can_core/bus.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>

namespace obd2::cmd {
inline constexpr std::size_t kMaximumFilterBytes = 5;

using FilterAllocate = void* (*)(std::size_t);

struct MessageFilter {
    std::array<std::uint8_t, kMaximumFilterBytes> pattern{};
    std::array<std::uint8_t, kMaximumFilterBytes> mask{};
    std::size_t size{};
};
[[nodiscard]] bool matches_filter(const MessageFilter& filter, const can::Frame& frame);
[[nodiscard]] std::optional<MessageFilter> message_filter(std::string_view arguments);

class FilterList {
  public:
    FilterList() = default;
    explicit FilterList(FilterAllocate allocate)
        : allocate_(allocate == nullptr ? std::malloc : allocate) {}
    FilterList(const FilterList&) = delete;
    FilterList& operator=(const FilterList&) = delete;
    FilterList(FilterList&& other) noexcept = default;
    FilterList& operator=(FilterList&& other) noexcept;
    ~FilterList();
    [[nodiscard]] bool add(const MessageFilter& filter);
    [[nodiscard]] bool matches(const can::Frame& frame) const;

    [[nodiscard]] bool overlaps(const MessageFilter& known) const;
    void clear();
    [[nodiscard]] bool empty() const {
        return head_ == nullptr;
    }

  private:
    struct Node;
    struct Deleter {
        void operator()(Node* node) const;
    };
    using OwnedNode = std::unique_ptr<Node, Deleter>;
    struct Node {
        MessageFilter filter;
        OwnedNode next;
    };
    OwnedNode head_;
    FilterAllocate allocate_{std::malloc};
};
}
#endif
