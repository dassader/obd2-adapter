#include "recovery.hpp"

#include <cassert>
#include <chrono>

int main() {
    using namespace obd2::link::detail;
    using namespace std::chrono_literals;
    RecoveryWindow window;
    assert(window.allows(0, 0s));
    window.reserve(42, 5s);
    assert(!window.allows(0, 6s));
    assert(!window.allows(41, 6s));
    assert(window.allows(42, 6s));
    assert(!window.allows(0, 14999ms));
    assert(window.allows(0, 15s));
    window.reserve(77, 16s);
    assert(!window.allows(42, 17s));
    window.clear();
    assert(window.allows(0, 17s));
    assert(recovery_navigation("document", "", "navigate"));
    assert(recovery_navigation("", "", ""));
    assert(!recovery_navigation("image", "", "no-cors"));
    assert(!recovery_navigation("document", "prefetch", "navigate"));
    assert(!recovery_navigation("iframe", "", "navigate"));
    assert(!recovery_navigation("empty", "", "cors"));
}
