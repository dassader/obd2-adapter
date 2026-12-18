#include "bus_commands.hpp"
#include "bus_manager/can_session.hpp"
#include "can_twai/transmit_guard.hpp"
#include "can_twai/twai_bus.hpp"
#include "hardware.hpp"
#include "led_pattern.hpp"
#include "leds.hpp"
#include "lin_commands/commands.hpp"
#include "lin_rmt/port.hpp"
#include "nvs.h"
#include "parse_frame.hpp"
#include "profile.hpp"
#include "pulse.hpp"
#include "wireless_commands.hpp"

#include <array>
#include <cassert>
#include <iostream>

namespace {
using namespace obd2;
using can::BusResult;
using can::PhysicalSelection;

class MockCan final : public can::Bus {
  public:
    explicit MockCan(unsigned hz) : clock(hz) {}
    std::optional<can::BusCounters> counters() const override {
        return can::BusCounters{.received = 1, .transmitted = 2, .ack_errors = 3,
                                .bit_errors = 4, .bus_off = 4294967295U, .submitted = 5, .tx_error_capture = 3};
    }
    std::uint32_t clock_hz() const override {
        return clock;
    }
    BusResult open(const can::BusOptions&) override {
        opened = true;
        return open_result;
    }
    BusResult close() override {
        if (close_result == BusResult::kOk) {
            opened = false;
        }
        return close_result;
    }
    bool is_open() const override {
        return opened;
    }
    BusResult send(const can::Frame& frame, std::uint32_t, bool, can::Cancellation*) override {
        last_id = frame.id;
        return BusResult::kOk;
    }
    BusResult receive(can::Frame&, std::uint32_t, can::Cancellation*) override {
        return BusResult::kTimeout;
    }
    std::optional<can::BusStatus> status() const override {
        return can::BusStatus{.transmit_pending = pending};
    }
    void discard_received() override {}
    void poll() override {}
    unsigned clock;
    unsigned last_id{};
    bool opened{};
    bool pending{};
    BusResult open_result{BusResult::kOk};
    BusResult close_result{BusResult::kOk};
};

void transmit_guard() {
    can::twai_detail::TransmitGuard guard;
    guard.begin();
    guard.cancel();
    assert(!guard.completed(true));
    guard.begin();
    assert(!guard.completed(false));
    guard.begin();
    assert(guard.completed(true));
    guard.begin();
    guard.cancel();
    assert(!guard.completed(true));
}

void profiles() {
    using board::parse_profile;
    const auto defaults = parse_profile(board::kDefaults);
    assert(defaults && defaults->can_count == 2 && defaults->lin_count == 0);
    assert(defaults->can[0].tx == 21 && defaults->can[0].rx == 17);
    assert(defaults->can[1].tx == 18 && defaults->can[1].rx == 19);
    const auto full = parse_profile("RMT,1,23;TWAI,21,17;RMT,22,20;TWAI,18,19");
    assert(full && full->can_count == 2 && full->lin_count == 2);
    assert(full->lin[1].rx == 20 && full->can[0].tx == 21);
    assert(parse_profile("RMT,1,16")->can_count == 0);
    assert(parse_profile("TWAI,16,1")->can_count == 1);
    for (auto invalid : {"", "RMT", "RMT,1", "TWAI,17,17", "TWAI,21,17;RMT,17,18",
                         "TWAI,17,18;TWAI,19,20;TWAI,21,22", "RMT,17,18;RMT,19,20;RMT,21,22",
                         "SPI,21,17", "RMT,1,16;", "RMT,1,16,17", "RMT,0,1", "TWAI,1,2", "RMT,3,16",
                         "RMT,14,16", "RMT,12,13", "RMT,-1,21", "TWAI,21,99999999999"}) {
        assert(!parse_profile(invalid));
    }
}

void indicators() {
    using namespace board;
    assert(parse_profile(kDefaults)->led_count == 0);
    assert(parse_profile("TWAI,21,17;PWM,22")->led_count == 1);
    assert(parse_profile("RMT,18,19;PWM,22;PWM,23")->led_count == 2);
    const auto configured = parse_profile("TWAI,21,17;PWM,22;PWM,23;PWM,20");
    assert(configured && configured->led_count == 3);
    assert((configured->leds == LedPins{22, 23, 20}));
    for (auto invalid :
         {"PWM,22", "TWAI,21,17;PWM,22;PWM,23;PWM,20;PWM,19", "TWAI,21,17;PWM,21",
          "PWM,17;TWAI,21,17", "PWM,20;RMT,18,20", "RMT,18,19;PWM,22;PWM,22", "TWAI,21,17;PWM,1",
          "TWAI,21,17;PWM,0", "TWAI,21,17;PWM,22,23", "TWAI,21,17;PWM,22,", "TWAI,21,17;PWM,"}) {
        assert(!parse_profile(invalid));
    }
    Animation sequence;
    assert(sequence.sample(0, {}, 0) == Levels{});
    assert(sequence.sample(kLedCount + 1, {}, 0) == Levels{});
    constexpr Indicators waiting_state{.online = true};
    constexpr Indicators client{.online = true, .client = true};
    constexpr Indicators fault{.online = true, .client = true, .traffic = true, .fault = true};
    constexpr auto start = UINT32_MAX - 475U;
    unsigned elapsed = 0;
    for (auto index : {0, 1, 2, 1, 0}) {
        const auto level = sequence.sample(3, waiting_state, start + elapsed);
        assert(level[index] == kLedPeak);
        if (elapsed != 0) {
            const auto trail = level[index == 1 ? (elapsed == 450 ? 0 : 2) : 1];
            assert(trail > kLedIdle && trail < kLedPeak / 3);
        }
        elapsed += kSweepStepMs;
    }
    assert(network(1, Scene::kWaiting, 625)[0] == kLedPeak);
    assert(network(2, Scene::kWaiting, 450)[0] == kLedPeak);
    assert(network(2, Scene::kWaiting, 1150)[1] == kLedPeak);
    for (std::size_t count = 1; count <= kLedCount; ++count) {
        for (auto mode : {Scene::kSearch, Scene::kWaiting, Scene::kConnected,
                          Scene::kAccessPoint, Scene::kFault}) {
            for (unsigned ms = 0; ms < 5000; ms += 25) {
                const auto levels = network(count, mode, ms);
                assert(levels[0] >= kLedIdle);
                for (std::size_t i = 0; i < kLedCount; ++i) {
                    assert(levels[i] <= kLedPeak);
                    if (i >= count) assert(levels[i] == 0);
                }
            }
        }
        Animation anim;
        anim.sample(count, waiting_state, 100);
        anim.sample(count, client, 1234);
        for (unsigned i = 0; i < count; ++i) {
            assert(network(count, Scene::kSearch, 375 + i * kSearchMs / count)[i] == kLedPeak);
            assert(network(count, Scene::kAccessPoint, 1050)[i] == kLedPeak);
            assert(anim.sample(count, client, 1234 + 100 + i * 175)[i] == kLedPeak);
        }
        const auto beat = count == 1 ? 0 : 1;
        const auto base = 1234 + kWelcomeMs;
        assert(anim.sample(count, client, base + 75)[beat] == kLedPeak);
        assert(anim.sample(count, client, base + 300)[beat] == kLedIdle);
        const auto echo = anim.sample(count, client, base + 375)[beat];
        assert(echo > kLedIdle && echo < kLedPeak);
        assert(anim.sample(count, client, base + 750)[beat] > kLedIdle);
        assert(anim.sample(count, client, base + 775)[beat] == kLedIdle);
        assert(anim.sample(count, {.online=true, .client=true, .traffic=true}, 3100)[count - 1] == kLedPeak);
        assert(anim.sample(count, fault, 3137)[count - 1] == kLedPeak);
        assert(anim.sample(count, fault, 3287)[count - 1] == kLedIdle);
        assert(anim.sample(count, fault, 3387)[count - 1] == kLedPeak);
        assert(anim.sample(count, fault, 3600)[count - 1] == kLedIdle);
        assert(anim.sample(count, waiting_state, 5200) == network(count, Scene::kWaiting, 0));
    }
    Activity activity;
    assert(!activity.sample({.ms = 0, .frames = 0}));
    assert(activity.sample({.ms = UINT32_MAX - 50, .frames = 1}));
    assert(activity.sample({.ms = 0, .frames = 1}));
    assert(!activity.sample({.ms = 50, .frames = 2}));
    assert(activity.sample({.ms = 150, .frames = 3}));
    assert(!activity.sample({.ms = 350, .frames = 3}));
    assert(!activity.fault());
    assert(!activity.sample({.ms = UINT32_MAX - 99, .frames = 3, .errors = 1}));
    assert(activity.fault());
    assert(!activity.sample({.ms = kFaultMs - 101, .frames = 3, .errors = 1}));
    assert(activity.fault());
    assert(!activity.sample({.ms = kFaultMs - 100, .frames = 3, .errors = 1}));
    assert(!activity.fault());
}

void sessions() {
    constexpr auto idle = PhysicalSelection::kIdleOnly;
    constexpr auto replace = PhysicalSelection::kReplaceProtocol;
    bus::CanSession empty{{}};
    assert(empty.physical_count() == 0 && empty.clock_hz() == 0);
    assert(empty.open({}) == BusResult::kInvalid);
    MockCan a{40000000}, b{16000000}, c{8000000};
    bus::CanPort ports[]{{&a, "A", {}}, {&b, "B", {}}, {&c, "C", {}}};
    bus::CanSession primary{ports}, parallel{ports};
    assert(primary.physical_count() == 3);
    assert(primary.select_physical(0, idle) == BusResult::kInvalid);
    assert(primary.select_physical(4, idle) == BusResult::kInvalid);
    assert(primary.open({}) == BusResult::kOk);
    assert(parallel.open({}) == BusResult::kBusy);
    assert(primary.select_physical(2, idle) == BusResult::kBusy);
    assert(parallel.select_physical(2, idle) == BusResult::kOk);
    assert(parallel.clock_hz() == b.clock && parallel.open({}) == BusResult::kOk);
    assert(primary.select_physical(2, replace) == BusResult::kBusy);
    assert(primary.send({.id = 42}, 0, false, nullptr) == BusResult::kOk);
    assert(a.last_id == 42 && b.last_id == 0);
    a.pending = true;
    assert(primary.select_physical(3, replace) == BusResult::kBusy);
    a.pending = false;
    assert(primary.select_physical(3, replace) == BusResult::kOk);
    assert(primary.clock_hz() == c.clock && !a.opened);
    c.open_result = BusResult::kFailure;
    assert(primary.open({}) == BusResult::kFailure && !c.opened);
    assert(parallel.select_physical(3, replace) == BusResult::kOk);
    c.open_result = BusResult::kOk;
    assert(parallel.open({}) == BusResult::kOk);
    c.close_result = BusResult::kFailure;
    assert(parallel.close() == BusResult::kFailure && primary.open({}) == BusResult::kBusy);
    c.close_result = BusResult::kOk;
    assert(parallel.close() == BusResult::kOk);
    assert(primary.open({}) == BusResult::kOk && primary.close() == BusResult::kOk);
}

void lin_frames() {
    using namespace lin;
    assert(pid(0x3c) == 0x3c && pid(0x3d) == 0x7d && pid(0x12) == 0x92);
    const auto master = Role::kMaster;
    assert(parse_frame("12,1234,C", master, true)->bytes[2] == 0xb9);
    assert(parse_frame("12,1234,E", master, true)->bytes[2] == 0x27);
    assert(!parse_frame("3C,8", master, false));
    assert(!parse_frame("3D,8,E", master, false));
    assert(parse_frame("3D,8", master, false));
    assert(parse_frame("3C,8", Role::kSlave, false));
    assert(!parse_frame("3E,1", master, false));
    assert(!parse_frame("01,9", master, false));
    assert(!parse_frame("01,XYZ", master, true));
    for (unsigned baud : {1000U, 2400U, 9600U, 10400U, 19200U, 20000U}) {
        const rmt::Timing timing{rmt::pulse_clock(baud), baud};
        rmt::Symbols symbols{};
        auto tx = *parse_frame("12,00FF55AA11223344", master, true);
        auto rx = *parse_frame("12,8", master, false);
        const auto count = rmt::encode(symbols, tx, timing, true);
        assert(count == 56);
        assert((symbols[0].val & 0xffff) == (14 * timing.clock + baud / 2) / baud);
        const auto stream = std::span{symbols}.first(count);
        assert(rmt::decode(stream, rx, baud) == Result::kOk && rx.bytes == tx.bytes);
        tx.bytes[8] ^= 1;
        assert(rmt::encode(symbols, tx, timing, true) == count);
        assert(rmt::decode(stream, rx, baud) == Result::kChecksum);
        const auto header = rmt::encode(symbols, rx, timing, true);
        assert(header == 11 && rmt::decode(stream.first(header), rx, baud) == Result::kNoData);
        assert(rmt::encode(symbols, tx, timing, false) == 45);
    }
}
}
// Only the board factory, storage API and session boundary are emulated.
// Use the real board loader, manager, profile validation and command replies.
namespace obd2::board {
bool mock_leds{};
std::optional<std::uint32_t> led_duty(std::size_t index) {
    constexpr Levels outputs{213, 96, 0};
    if (!mock_leds || index >= outputs.size()) return std::nullopt;
    return outputs.at(index);
}
}
namespace obd2::can {
std::array<MockCan, 2> controllers{MockCan{40000000}, MockCan{40000000}};
unsigned configured{};
Bus* twai_bus(std::size_t index, int, int) {
    ++configured;
    return &controllers.at(index);
}
}
namespace obd2::lin {
struct Scheduler {};
Runtime::Runtime() = default;
Runtime::~Runtime() = default;
void Runtime::close() {
    role_ = Role::kClosed;
}
struct MockLin final : Bus {
    Capabilities capabilities() const override {
        return {};
    }
    bool open(Role, unsigned, Connection) override {
        return true;
    }
    void close() override {}
    Result transfer(Frame&) override {
        return Result::kOk;
    }
    void register_frame(const Frame&) override {}
    std::optional<Frame> dequeue() override {
        return {};
    }
};
std::array<MockLin, 2> controllers;
Bus* rmt_bus(std::size_t index, int, int) {
    return &controllers.at(index);
}
cmd::Execution command(Runtime& port, Connection, std::string_view, cmd::Replies& replies) {
    auto index = &port.driver() == &controllers.front() ? 1 : 2;
    return {.kind = cmd::ReplyKind::kData, .delivered = replies.decimal(index)};
}
}
namespace obd2 {
std::optional<cmd::Execution> wireless_command(const cmd::Command&, cmd::Replies&) {
    return std::nullopt;
}
}
namespace {
class TextOutput final : public cmd::Output {
  public:
    bool write(std::span<const char> bytes) override {
        text.append(bytes.data(), bytes.size());
        return true;
    }
    std::string text;
};
void board_commands(std::string_view mode) {
    if (mode == "led") {
        fake_nvs::saved = "TWAI,21,17;PWM,22;PWM,23;PWM,20";
    }
    if (mode == "corrupt") {
        fake_nvs::saved = "TWAI,1,1";
    }
    if (mode == "lin") {
        fake_nvs::saved = "RMT,22,23;RMT,20,16";
    }
    if (mode == "mixed") {
        fake_nvs::saved = "TWAI,17,21;RMT,22,23;RMT,20,16";
    }
    auto* manager = board::initialize_hardware();
    assert(manager);
    const auto query = [&](std::string_view token) {
        cmd::State state{};
        state.linefeeds = false;
        TextOutput out;
        cmd::Replies replies{out, state};
        const auto result = bus_command(*manager, {}, cmd::Command{token}, replies);
        assert(result && result->delivered);
        return out.text;
    };
    if (mode == "led") {
        assert(can::configured == 1 && manager->lin_ports().empty());
        assert(query("AT+BUSLIST?") == "CAN1,TWAI\r");
        assert(query("AT+HW?") == "TWAI,21,17;PWM,22;PWM,23;PWM,20\r");
        assert(query("AT+LED?") == "ERROR\r");
        board::mock_leds = true;
        assert(query("AT+LED?") == "LED1,213\rLED2,96\rLED3,0\r");
        assert(query("AT+HW=TWAI,21,17") == "OK\r");
        assert(query("AT+HWSAVED?") == "TWAI,21,17\r");
        assert(query("AT+HW?") == "TWAI,21,17;PWM,22;PWM,23;PWM,20\r");
        return;
    }
    if (mode == "lin" || mode == "mixed") {
        const bool only_lin = mode == "lin";
        assert((manager->parallel() == nullptr) == only_lin);
        assert(query("AT+BUSLIST?") ==
               std::string(only_lin ? "" : "CAN1,TWAI\r") + "LIN1,RMT\rLIN2,RMT\r");
        assert(query("AT+LINBUS?") == "1\r");
        assert(query("LTI") == "1\r");
        assert(query("AT+LINBUS=2") == "OK\r");
        assert(query("AT+LINBUS=3") == "?\r");
        assert(query("LTI") == "2\r");
        manager->detach();
        assert(query("AT+LINBUS?") == "1\r");
        return;
    }
    const std::string initial = "TWAI,21,17;TWAI,18,19\r";
    assert(query("AT+LED?") == "OFF\r");
    const auto stats = query("AT+CANSTATS?");
    assert(stats.starts_with("CAN1,RX=1\rCAN1,TX=2\rCAN1,ACK_ERR=3\rCAN1,BIT_ERR=4\r"));
    assert(stats.find("CAN1,SUBMIT=5\rCAN1,TX_ECC=3\r") != std::string::npos);
    assert(stats.ends_with("CAN2,BUS_OFF=4294967295\r"));
    assert(query("AT+HW?") == initial && query("AT+HWSAVED?") == initial);
    assert(query("AT+LINBUS?") == "?\r");
    assert(query("AT+HW=RMT,1,1") == "ERROR\r" && fake_nvs::writes == 0);
    fake_nvs::fail_commit = true;
    assert(query("AT+HW=RMT,1,16") == "ERROR\r");
    fake_nvs::fail_commit = false;
    assert(query("AT+HW=TWAI,17,21;RMT,22,23;RMT,20,16") == "OK\r");
    assert(query("AT+HWSAVED?") == "TWAI,17,21;RMT,22,23;RMT,20,16\r");
    assert(query("AT+HW?") == initial);
    assert(query("AT+HWDRIVERS?") == "CAN,TWAI,2;LIN,RMT,2;LED,PWM,3\r");
    assert(query("AT+HW=TWAI,21,17;PWM,22;PWM,23;PWM,20") == "OK\r");
    assert(query("AT+HW=TWAI,21,17;PWM,17") == "ERROR\r");
    assert(query("AT+HWSAVED?") == "TWAI,21,17;PWM,22;PWM,23;PWM,20\r");
    assert(query("AT+HW?") == initial);
    assert(can::configured == 2 && manager->lin_ports().empty());
    assert(query("AT+BUSLIST?") == "CAN1,TWAI\rCAN2,TWAI\r");
}
}
int main(int argc, char** argv) {
    board_commands(argc > 1 ? argv[1] : "");
    if (argc > 1) {
        return 0;
    }
    transmit_guard();
    profiles();
    indicators();
    sessions();
    lin_frames();
    std::cout << "OK: board profiles, LED patterns, CAN ownership, LIN frames and RMT codec\n";
}
