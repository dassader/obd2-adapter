#ifndef OBD2_CHECKED_OWNER_HPP
#define OBD2_CHECKED_OWNER_HPP

#include <cstddef>
#include <cstdlib>
#include <memory>
#include <type_traits>
#include <utility>

namespace obd2 {
template <typename Value>
struct HeapDelete {
    void operator()(Value* value) const noexcept {
        std::destroy_at(value);

        std::free(value);
    }
};
template <typename Value>
using CheckedOwner = std::unique_ptr<Value, HeapDelete<Value>>;

template <typename Value, typename... Arguments>
[[nodiscard]] CheckedOwner<Value> allocate_owner(Arguments&&... arguments) {
    static_assert(alignof(Value) <= alignof(std::max_align_t));
    static_assert(std::is_nothrow_constructible_v<Value, Arguments...>);
    static_assert(std::is_nothrow_destructible_v<Value>);

    auto* storage = static_cast<Value*>(std::malloc(sizeof(Value)));
    if (storage == nullptr) {
        return {};
    }
    return CheckedOwner<Value>{std::construct_at(storage, std::forward<Arguments>(arguments)...)};
}
}
#endif
