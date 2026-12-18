#ifndef OBD2_CMD_CORE_PERIODIC_HPP
#define OBD2_CMD_CORE_PERIODIC_HPP

#include "can_core/bus.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/j1939_transmitter.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/protocol.hpp"
#include "isotp_core/transmitter.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace obd2::cmd {

using PeriodicHandle = std::uint32_t;

using PeriodicAllocate = void* (*)(std::size_t);

inline constexpr std::uint64_t kMicrosecondsPerMillisecond = 1000;

inline constexpr std::uint64_t kMaximumPeriodMs =
    std::numeric_limits<std::uint64_t>::max() / kMicrosecondsPerMillisecond;

struct PeriodicTransfer {

    std::span<const std::uint8_t> payload;
    CanAddressing addressing{};
    std::optional<isotp::TransmitOptions> iso;
    std::uint32_t separation_us{};
    std::optional<j1939::TransmitOptions> j1939{std::nullopt};
};
struct PeriodicInput {

    can::Frame frame{};
    bool generate_pci{false};
    std::uint8_t target{};
};
struct PeriodicDefinition {
    std::uint64_t period_ms{};
    can::Frame frame{};

    ProtocolPreset format{};
    std::optional<PeriodicTransfer> transfer{std::nullopt};
    std::optional<PeriodicInput> input{std::nullopt};
};

struct PeriodicJob {
    PeriodicHandle handle{};
    PeriodicDefinition definition{};
    std::uint64_t registration{};
};

enum class PeriodicStart : std::uint8_t { kImmediately, kAfterPeriod };
enum class PeriodicMissedDeadline : std::uint8_t { kPreservePhase, kDelayFromNow };
struct PeriodicPolicy {
    PeriodicStart start;
    PeriodicMissedDeadline missed;
};

inline constexpr PeriodicPolicy kDefaultPeriodicPolicy{
    .start = PeriodicStart::kImmediately, .missed = PeriodicMissedDeadline::kDelayFromNow};

class PeriodicSink {
  public:
    PeriodicSink() = default;
    PeriodicSink(const PeriodicSink&) = delete;
    PeriodicSink& operator=(const PeriodicSink&) = delete;
    PeriodicSink(PeriodicSink&&) = delete;
    PeriodicSink& operator=(PeriodicSink&&) = delete;
    virtual ~PeriodicSink() = default;
    [[nodiscard]] virtual bool send(const PeriodicJob& job) = 0;

    [[nodiscard]] virtual std::optional<std::uint64_t> service_time_us() const {
        return std::nullopt;
    }
};

enum class PeriodicInsert : std::uint8_t { kAdded, kOutOfMemory, kInvalid };
struct PeriodicAddResult {
    PeriodicInsert result{PeriodicInsert::kInvalid};
    PeriodicHandle handle{};
};

struct PeriodicFrameText {
    std::string_view header;
    std::string_view data;
};

[[nodiscard]] std::optional<can::Frame> periodic_frame(const PeriodicFrameText& text,
                                                       bool extended);

class PeriodicMessages {
  public:
    PeriodicMessages() = default;
    explicit PeriodicMessages(PeriodicAllocate allocate)
        : allocate_(allocate == nullptr ? std::malloc : allocate) {}
    PeriodicMessages(const PeriodicMessages&) = delete;
    PeriodicMessages& operator=(const PeriodicMessages&) = delete;
    PeriodicMessages(PeriodicMessages&& other) noexcept = default;
    PeriodicMessages& operator=(PeriodicMessages&& other) noexcept;
    ~PeriodicMessages();

    [[nodiscard]] PeriodicAddResult add(const PeriodicDefinition& definition);

    [[nodiscard]] PeriodicAddResult add_at(const PeriodicDefinition& definition,
                                           std::uint64_t registered_at_us,
                                           PeriodicStart start = PeriodicStart::kAfterPeriod);

    [[nodiscard]] PeriodicAddResult
    add_segmented_at(const PeriodicDefinition& definition, std::string_view hex_payload,
                     std::uint64_t registered_at_us,
                     PeriodicStart start = PeriodicStart::kAfterPeriod);

    bool reschedule(PeriodicHandle handle, std::uint64_t registration, const PeriodicPolicy& policy,
                    std::uint64_t now_us);
    [[nodiscard]] bool erase(PeriodicHandle handle);
    [[nodiscard]] const PeriodicJob* find(PeriodicHandle handle) const;
    void clear();

    void reset();
    [[nodiscard]] bool empty() const {
        return head_ == nullptr;
    }
    [[nodiscard]] std::size_t size() const;

    [[nodiscard]] std::optional<std::uint64_t> next_deadline_us() const;

    std::size_t poll(std::uint64_t now_us, bool transmit_allowed, const PeriodicPolicy& policy,
                     PeriodicSink& sink);

  private:
    struct Node;
    struct Deleter {
        void operator()(Node* node) const;
    };
    using OwnedNode = std::unique_ptr<Node, Deleter>;
    struct Node {
        PeriodicJob job;
        std::optional<std::uint64_t> next_due_us;
        bool exhausted{false};
        OwnedNode next;
    };
    [[nodiscard]] PeriodicAddResult insert(const PeriodicDefinition& definition,
                                           std::optional<std::uint64_t> first_due_us,
                                           std::string_view hex_payload = {});
    [[nodiscard]] PeriodicHandle next_handle();
    [[nodiscard]] static bool prepare_due(Node& node, std::uint64_t now_us,
                                          const PeriodicPolicy& policy);
    static void advance(Node& node, std::uint64_t serviced_at_us, const PeriodicPolicy& policy);
    OwnedNode head_;
    PeriodicAllocate allocate_{std::malloc};
    PeriodicHandle next_handle_{1};
    std::uint64_t next_registration_{1};
};
}

#endif
