#ifndef OBD2_TP_SERVICE_INTERNAL_HPP
#define OBD2_TP_SERVICE_INTERNAL_HPP
#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "checked_owner.hpp"
#include "cmd_core/command_extension.hpp"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"

#include <array>
#include <atomic>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::tp_service_detail {
class TpService final : public cmd::CommandExtension {
    class StartupTransaction {
      public:
        explicit StartupTransaction(TpService& owner) : owner_(&owner) {}
        StartupTransaction(const StartupTransaction&) = delete;
        StartupTransaction& operator=(const StartupTransaction&) = delete;
        StartupTransaction(StartupTransaction&&) = delete;
        StartupTransaction& operator=(StartupTransaction&&) = delete;
        ~StartupTransaction() {
            if (owner_ != nullptr) {
                owner_->release_startup();
            }
        }
        void commit() {
            owner_ = nullptr;
        }

      private:
        TpService* owner_;
    };

  public:
    [[nodiscard]] cmd::ExtensionSyntax syntax() const override;
    [[nodiscard]] bool permits_command(std::string_view token,
                                       const cmd::State& state) const override;
    esp_err_t start(can::Bus& bus, can::Clock& clock);
    bool execute(std::string_view command, cmd::Input& input, cmd::Output& output,
                 const cmd::State& state) override;
    [[nodiscard]] bool owns_bus() const override;
    [[nodiscard]] bool binding_busy() const override {
        return owns_bus() || has_contexts_.load() || detaching_.load();
    }
    void binding_changed() override {
        binding_changed_ = true;
        detach();
    }
    void detach() override;
    [[nodiscard]] bool consume_input(std::span<const char> bytes) override;

  private:
    esp_err_t create_queues();
    esp_err_t create_scheduler();
    void release_startup();
    static void discard_early_input(cmd::Input& input);
    bool read_foreground_input(cmd::Input& input);
    std::optional<std::string_view> await_reply(cmd::Input& input);
    static void run(void* owner);
    static void wake(void* owner);
    struct WorkerState {
        bool published{false};
        bool detaching{false};
    };
    void service_requests(WorkerState& state);
    void publish_reply(WorkerState& state);
    void loop();
    CheckedOwner<tp20::Engine> engine_;
    std::array<char, tp20::kLineBytes> command_{};
    QueueHandle_t requests_{nullptr};
    QueueHandle_t replies_{nullptr};
    TaskHandle_t worker_{nullptr};
    esp_timer_handle_t timer_{nullptr};
    std::atomic<bool> binding_changed_{false};
    std::atomic<bool> has_contexts_{false};
    std::atomic<bool> active_{false};
    std::atomic<bool> foreground_{false};
    std::atomic<bool> consumed_{false};
    std::atomic<bool> cancelled_{false};
    std::atomic<bool> detach_requested_{false};
    std::atomic<bool> detaching_{false};
};
TpService& service();
}
#endif
