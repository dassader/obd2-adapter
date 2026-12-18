#ifndef OBD2_CMD_CORE_FLOW_PAIRS_HPP
#define OBD2_CMD_CORE_FLOW_PAIRS_HPP
#include "can_core/bus.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>
namespace obd2::cmd {
struct FlowAddress {
    std::uint32_t id{};
    bool extended{false};
    std::optional<std::uint8_t> extension;
};
struct FlowPair {
    FlowAddress transmit;
    FlowAddress receive;
};
[[nodiscard]] std::optional<FlowPair> flow_pair(std::string_view argument);
enum class PairInsert : std::uint8_t { kAdded, kDuplicate, kOutOfMemory };
struct PairMatch {
    std::optional<FlowAddress> transmit;
    bool ambiguous{false};
};
struct ReceivePairMatch {
    std::optional<FlowAddress> receive;
    bool ambiguous{false};
};

using PairAllocate = void* (*)(std::size_t);
class FlowPairList {
  public:
    FlowPairList() = default;
    explicit FlowPairList(PairAllocate allocate)
        : allocate_(allocate == nullptr ? std::malloc : allocate) {}
    FlowPairList(const FlowPairList&) = delete;
    FlowPairList& operator=(const FlowPairList&) = delete;
    FlowPairList(FlowPairList&& other) noexcept = default;
    FlowPairList& operator=(FlowPairList&& other) noexcept;
    ~FlowPairList();
    [[nodiscard]] PairInsert add(const FlowPair& pair);
    [[nodiscard]] PairMatch find(const can::Frame& received,
                                 std::optional<std::uint8_t> default_extension,
                                 bool user_data = false) const;
    [[nodiscard]] ReceivePairMatch find_receive(const FlowAddress& transmit) const;
    void clear();
    [[nodiscard]] bool empty() const {
        return head_ == nullptr;
    }
    template <typename Visitor>
    [[nodiscard]] bool visit(const Visitor& visitor) const {
        for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
            if (!visitor(node->pair)) {
                return false;
            }
        }
        return true;
    }

  private:
    struct Node;
    struct Deleter {
        void operator()(Node* node) const;
    };
    using OwnedNode = std::unique_ptr<Node, Deleter>;
    struct Node {
        FlowPair pair;
        OwnedNode next;
    };
    [[nodiscard]] bool contains(const FlowPair& pair) const;
    OwnedNode head_;
    PairAllocate allocate_{std::malloc};
};
}
#endif
