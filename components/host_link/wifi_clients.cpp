#include "host_link/wireless.hpp"
#include "wifi_state.hpp"

#include <atomic>
#include <freertos/projdefs.h>
#include <freertos/task.h>

namespace obd2::link::detail {
namespace {
struct Worker {
    std::atomic_flag busy;
    TcpConnection connection{};
};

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
bool dispatch_client(TcpConnection connection) {
    static Worker primary;
    static Worker parallel;
    constexpr unsigned kReceiveStack = 4096;
    constexpr unsigned kCommandStack = 8192;
    if (claim_client(connection, false)) {
        return start<serve_primary>(primary, connection, "cmd_rx", kReceiveStack);
    }
    return wifi_state().parallel_handler != nullptr && wifi_state().client.load() >= 0 &&
           wifi_state().client_generation.load() == connection.generation &&
           tcp_network_active(connection.generation) &&
           start<serve_parallel>(parallel, connection, "can_session", kCommandStack);
}
}
