#include "launcher.hpp"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <iterator>
#include <string>

int main(int argc, char** argv) {
    using namespace obd2::link::detail;
    assert(argc == 2);
    const std::string list{std::istreambuf_iterator<char>{std::cin}, {}};
    assert(list.size() <= obd2::config::kMaxAppBytes);
    std::string page(kAppPageSize, '\0');
    auto load = [&](std::span<char> apps) {
        std::ranges::copy(list, apps.begin());
        apps[list.size()] = '\0';
        return list != "!";
    };
    page.resize(render_app(page, argv[1], load));
    std::cout << page;
}
