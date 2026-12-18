#ifndef OBD2_CMD_TRANSPORT_ROUTES_HPP
#define OBD2_CMD_TRANSPORT_ROUTES_HPP
#include "can_core/bus.hpp"

#include <array>
#include <cstddef>
#include <optional>
namespace obd2::cmd {
struct State;
struct FlowPair;
struct FlowControl;
inline constexpr std::size_t kRequestRouteCount = 20;
struct RouteProposal {
    std::optional<can::Route> request{std::nullopt};
    std::optional<can::Route> receive{std::nullopt};
    const FlowPair* pair{nullptr};
    const FlowControl* control{nullptr};
};
struct TransportRoutes {
    std::array<can::Route, kRequestRouteCount> routes{};
    std::size_t count{};
    bool complete{true};
};
[[nodiscard]] TransportRoutes iso_routes(const State& state, RouteProposal proposal = {});
void synchronize_routes(const State& state, can::Bus* bus);
}
#endif
