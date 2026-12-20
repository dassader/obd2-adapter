#include "esp_timer.h"
#include "host_link/wireless.hpp"
#include "remote.hpp"
#include "wifi_state.hpp"

#include <atomic>
#include <cstdint>
#include <freertos/projdefs.h>
#include <freertos/task.h>

namespace obd2::link::detail {
namespace {
struct Worker {
    std::atomic_flag busy;
    TcpConnection connection{};
};

Worker& parallel_worker() {
    static Worker parallel;
    return parallel;
}

template <auto Serve>
void run(void* argument) {
    auto& worker = *static_cast<Worker*>(argument);
    Serve(worker.connection);
    worker.busy.clear();
    vTaskDelete(nullptr);
}

template <auto Serve>
bool start(Worker& worker, TcpConnection connection, const char* name, unsigned stack) {
    if (worker.busy.test_and_set()) {
        return false;
    }
    worker.connection = connection;
    constexpr unsigned kPriority = 3;
    if (xTaskCreate(run<Serve>, name, stack, &worker, kPriority, nullptr) != pdPASS) {
        worker.busy.clear();
        return false;
    }
    return true;
}
}
// Called only by the Wi-Fi controller. Remote and incoming secondary TCP
// share the same worker reservation and therefore never share a CAN interpreter.
void refresh_remote() {
    static std::int64_t retry_at{};
    static std::uint32_t previous{};
    const auto kRevision = remote_revision();
    if (kRevision == 0 || mode() != Mode::kStation || !ready() ||
        wifi_state().parallel_handler == nullptr || parallel_worker().busy.test()) {
        return;
    }
    const auto kNow = esp_timer_get_time();
    if (previous == kRevision && kNow < retry_at) {
        return;
    }
    previous = kRevision;
    constexpr std::int64_t kRetryUs = 5000000;
    retry_at = kNow + kRetryUs;
    constexpr unsigned kRemoteStack = 12288;
    const TcpConnection kConnection{.socket = -1, .generation = wifi_state().generation.load()};
    static_cast<void>(start<serve_remote>(parallel_worker(), kConnection, "remote", kRemoteStack));
}

bool dispatch_client(TcpConnection connection) {
    static Worker primary;
    constexpr unsigned kReceiveStack = 4096;
    constexpr unsigned kCommandStack = 8192;
    if (claim_client(connection, false)) {
        return start<serve_primary>(primary, connection, "cmd_rx", kReceiveStack);
    }
    return wifi_state().parallel_handler != nullptr && wifi_state().client.load() >= 0 &&
           wifi_state().client_generation.load() == connection.generation &&
           tcp_network_active(connection.generation) &&
           start<serve_parallel>(parallel_worker(), connection, "can_session", kCommandStack);
}
}
