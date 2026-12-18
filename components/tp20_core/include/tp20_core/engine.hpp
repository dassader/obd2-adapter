#ifndef OBD2_TP20_CORE_ENGINE_HPP
#define OBD2_TP20_CORE_ENGINE_HPP
#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "tp20_core/codec.hpp"
#include "tp20_core/wire_format.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace obd2::tp20 {
enum class ChannelState : std::uint8_t { kAbsent, kOpening, kOpen, kClosing, kRetired };
enum class Delivery : std::uint8_t { kNone, kNotSent, kUnknown, kAcked };
enum class TxState : std::uint8_t { kIdle, kSending, kWaitAck, kReplay };
enum class WireClose : std::uint8_t { kNone, kConfirmed, kUnconfirmed, kPeer };
enum class Timer : std::uint8_t {
    kOpen,
    kSetup,
    kParam,
    kGap,
    kAck,
    kTxTotal,
    kRxProgress,
    kRxTotal,
    kControl,
    kTest,
    kClose,
    kDriver,
    kBarrier,
    kHost,
    kProbe,
    kCleanup,
    kCount
};
struct Deadline {
    std::optional<std::uint64_t> limit;
    std::optional<std::uint64_t> end;
};
struct Failure {
    std::string_view name{"NONE"};
    std::string_view detail{"NONE"};
    std::string_view phase{"ADMISSION"};
    std::string_view cleanup{"NONE"};
    std::uint32_t eid{};
};
struct Message {
    std::array<std::uint8_t, kMessageBytes> bytes{};
    std::array<std::uint8_t, kFirstDataHeaderBytes> header{};
    std::uint16_t length{};
    std::uint32_t number{};
    std::optional<std::uint32_t> transaction;
};
struct Channel {
    ChannelState state{ChannelState::kAbsent};
    std::uint8_t unit{};
    std::uint32_t generation{};
    std::uint16_t tx{};
    std::uint16_t rx{};
    Parameters local;
    Parameters peer;
    bool peer_valid{false};
    std::uint8_t route_claims{};
    TxState tx_state{TxState::kIdle};
    Delivery delivery{Delivery::kNone};
    WireClose wire{WireClose::kNone};
    bool dialog{false};
    bool wait_reply{false};
    bool probe{false};
    bool release{false};
    bool close_submitted{false};
    bool peer_close{false};
    bool setup_pending{false};
    bool parameters_pending{false};
    bool parameters_sent{false};
    std::uint8_t tx_sequence{};
    std::uint8_t rx_sequence{};
    std::uint8_t rx_block{};
    std::uint8_t retries{};
    std::uint32_t transaction{};
    std::uint32_t message_counter{};
    std::uint64_t last_activity{};
    std::uint64_t last_tx{};
    Failure cause;
    std::array<Deadline, static_cast<std::size_t>(Timer::kCount)> timers{};
    std::array<Message, kReceiveSlots> messages{};
    Message assembly;
    std::uint16_t received{};
    std::uint8_t queue_head{};
    std::uint8_t queue_size{};
    bool assembling{false};
    bool rx_ack_pending{false};
    bool message_pending_ack{false};
    std::array<can::Frame, kBlockFrames> history{};
    std::uint8_t history_count{};
    bool history_complete{false};
    std::array<can::Frame, kBlockFrames> controls{};
    std::uint8_t control_count{};
    std::array<can::Frame, kBlockFrames> block{};
    std::uint8_t block_count{};
    std::uint8_t block_position{};
    bool block_final{false};
    std::uint16_t tx_offset{};
    std::uint8_t expected_ack{};
    std::optional<std::uint8_t> last_ack;
    bool ar_confirmed{false};
    bool ack_during_pending{false};
    std::uint16_t dropped{};
    std::uint16_t partial{};
};

class Engine {
  public:
    Engine(can::Bus& bus, can::Clock& clock) noexcept : bus_(&bus), clock_(&clock) {}
    [[nodiscard]] bool submit(std::string_view normalized);
    void poll();
    void cancel();
    void detach();
    void new_owner(bool binding_changed);
    [[nodiscard]] bool owns_bus() const;
    [[nodiscard]] std::uint32_t channel_observation() const;
    [[nodiscard]] bool reply_ready() const {
        return ready_;
    }
    [[nodiscard]] std::string_view reply() const {
        return {output_.data(), output_size_};
    }
    void acknowledge_reply();

  private:
    enum class Purpose : std::uint8_t { kSetup, kParameters, kData, kControl, kProbe, kClose };
    struct Pending {
        std::size_t channel;
        Purpose purpose;
        can::Frame frame;
        std::uint64_t started;
    };
    struct ErrorRecord {
        Failure failure;
        std::uint8_t unit{};
        std::uint32_t generation{};
        Delivery delivery{Delivery::kNone};
        std::optional<can::Frame> frame;
        std::array<std::uint8_t, kEvidenceBytes> raw{};
        std::uint8_t raw_size{};
        bool truncated{false};
    };
    void finish_release();
    void poll_driver();
    void poll_receive();
    [[nodiscard]] Deadline timer_snapshot(const Channel& channel, Timer timer) const;
    void emit_timers(Channel& channel, std::uint64_t now);
    void emit_partial(Channel& channel);
    void parameters(Channel& channel, const can::Frame& frame);
    bool start_assembly(Channel& channel, const can::Frame& frame);
    bool accept_sequence(Channel& channel, const can::Frame& frame);
    void data_completed(Channel& channel, const Pending& pending, std::uint64_t timestamp);
    void control_completed(Channel& channel, const Pending& pending, std::uint64_t timestamp);
    void cancel_pending(Channel& channel);
    void expire_close(Channel& channel, std::uint64_t now);
    std::size_t release_contexts();
    void fault_bus(std::string_view detail);
    void emit_error_record(const ErrorRecord& record);
    void reuse(Channel& channel);
    void finish_payload(Channel& channel, CommandKind kind);
    void receive_channel(Channel& channel, const can::Frame& frame);
    void finish_retired(Channel& channel, CommandKind kind);
    void append(std::string_view value);
    void hex(std::uint64_t value, HexWidth digits);
    void ok();
    void error(Failure failure, Channel* channel = nullptr, bool rejected_payload = false);
    void identity();
    void status();
    void settings(const Command& command);
    void open(std::uint8_t unit);
    [[nodiscard]] bool open_allowed(std::uint8_t unit);
    void select(std::uint8_t unit);
    void payload(const Command& command);
    void receive();
    void done();
    void probe();
    void close(bool all, bool reset);
    void close_record(Channel& channel);
    void finish_foreground();
    void received(const can::Frame& frame);
    void setup_reply(Channel& channel, const can::Frame& frame);
    void control(Channel& channel, const can::Frame& frame);
    void data(Channel& channel, const can::Frame& frame);
    void acknowledgment(Channel& channel, const can::Frame& frame);
    void commit_message(Channel& channel);
    void queue_control(Channel& channel, const can::Frame& frame);
    void start_close(Channel& channel, Failure failure, bool release);
    void finish_close(Channel& channel);
    void fault(Channel& channel, Failure failure, const can::Frame* frame = nullptr);
    void record_error(Channel& channel, Failure& failure, const can::Frame* frame);
    void expire(Channel& channel, std::uint64_t now);
    void schedule();
    bool schedule_close(Channel& channel, std::uint64_t now);
    bool schedule_closing(std::uint64_t now);
    bool schedule_control(std::uint64_t now);
    void schedule_channel(Channel& channel, std::uint64_t now);
    void transmit(Channel& channel, const can::Frame& frame, Purpose purpose);
    void completed(const Pending& pending, std::uint64_t timestamp);
    void build_block(Channel& channel);
    void start_probe(Channel& channel);
    void arm(Channel& channel, Timer timer, std::uint64_t duration, std::uint64_t from);
    static void disarm(Channel& channel, Timer timer);
    [[nodiscard]] static bool due(const Channel& channel, Timer timer, std::uint64_t now);
    [[nodiscard]] Channel* selected();
    [[nodiscard]] Channel* find(std::uint8_t unit);
    [[nodiscard]] bool guard(Channel& channel, bool dialog);
    [[nodiscard]] bool route_available(std::uint16_t identifier) const;
    void restore_bus();
    [[nodiscard]] bool reserve_open_routes(Channel& channel);
    void release_routes(Channel& channel, std::uint64_t until);
    void begin_open(Channel& channel, SetupRequest request);
    void emit_channel_state(Channel& channel);
    void emit_configuration();
    void finish_data_frame(Channel& channel, bool ack, bool end);
    bool configure_parameters(const Command& command);
    void reset_defaults();
    void control_status(Channel& channel, const can::Frame& frame);
    void closing_reply(Channel& channel, const can::Frame& frame);
    static void accept_parameters(Channel& channel, const Parameters& peer,
                                  std::uint64_t received_us);
    bool data_allowed(Channel& channel, const can::Frame& frame);
    void finish_active(Channel& channel, CommandKind kind);
    void aggregate_close_error(const Channel& channel);
    void confirm_block(Channel& channel, const can::Frame& frame);
    bool expire_protocol_timers(Channel& channel, std::uint64_t now);
    void received_event(const can::Frame& frame);
    [[nodiscard]] std::optional<std::size_t> next_control() const;
    void schedule_opening(Channel& channel);
    void close_empty();
    void emit_context(Channel& channel, std::uint64_t now);
    void emit_message(Channel& channel);
    void emit_identity(Channel& channel);
    void emit_parameters(const Parameters& parameters);
    void dispatch(const Command& command);

    can::Bus* bus_;
    can::Clock* clock_;
    std::array<Channel, kContexts> channels_{};
    std::array<std::uint64_t, kIdentifierCount> quarantine_{};
    std::array<std::uint8_t, kMessageBytes> payload_{};
    std::uint16_t payload_size_{};
    std::array<char, kOutputBytes> output_{};
    std::size_t output_size_{};
    std::array<ErrorRecord, kErrorRecords> errors_{};
    std::size_t error_count_{};
    std::size_t error_head_{};
    std::uint32_t error_lost_{};
    std::uint32_t next_error_{};
    std::uint32_t next_generation_{};
    Parameters local_;
    std::uint16_t host_wait_{kDefaultHostWaitMs};
    std::uint16_t probe_period_{kDefaultProbePeriodMs};
    std::optional<std::uint8_t> selection_;
    std::optional<Pending> pending_;
    std::optional<CommandKind> foreground_;
    std::optional<std::uint8_t> target_;
    std::size_t round_robin_{};
    bool managed_{false};
    bool bus_fault_{false};
    bool ready_{false};
    bool resetting_{false};
    bool detached_{false};
    Failure aggregate_failure_;
    std::uint16_t failed_count_{};
};
}

#endif
