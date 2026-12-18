#ifndef OBD2_HOST_LINK_LAUNCHER_HPP
#define OBD2_HOST_LINK_LAUNCHER_HPP

#include "app_routes.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>

namespace obd2::link::detail {
// Only direct /apps/{id} requests need an NVS lookup. Keep the record inert
// until both the iframe title and URL can be assigned through DOM properties.
inline constexpr std::string_view kBefore = R"html(<!doctype html><html lang=en>
<meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1">
<meta name=theme-color content="#101214"><link rel=icon href=data:,>
<style>:root,iframe{color-scheme:dark;background:#101214}iframe{position:fixed;inset:0;width:100%;height:100%;border:0}</style>
<body><script type=text/plain id=record>)html";
inline constexpr std::string_view kAfter = R"html(</script><script>
const [title,url]=document.getElementById('record').textContent.replaceAll('\f','<').split('\t');
const frame=document.createElement('iframe');
document.title=frame.title=title;
frame.name=location.origin;
frame.referrerPolicy='no-referrer';
frame.sandbox='allow-scripts allow-forms allow-top-navigation-by-user-activation';
const entry=new URL(url);
if(entry.pathname.toLowerCase().endsWith('.js')){
  const base=document.createElement('base'),script=document.createElement('script');
  base.href=new URL('.',entry).href;
  script.src=entry.href;
  script.defer=true;
  script.setAttribute('onerror',"document.getElementById('retry').hidden=false");
  frame.srcdoc='<!doctype html><html lang=en style="color-scheme:dark;background:#101214">'+
    base.outerHTML+'<div id=root><button hidden id=retry onclick="location.reload()">Retry</button></div>'+script.outerHTML;
}else{
  frame.sandbox.add('allow-same-origin');
  frame.allow='local-network; loopback-network; local-network-access';
  frame.src=url;
}
document.body.append(frame);
</script>)html";
inline constexpr auto kAppPageSize = kBefore.size() + config::kMaxAppBytes + kAfter.size();

inline std::size_t render_app(std::span<char> page, std::string_view path, auto load) {
    if (!path.starts_with(kAppPrefix) || path.size() != kAppPrefix.size() + kIdLength) {
        return 0;
    }
    auto apps = page.subspan<kBefore.size(), config::kMaxAppBytes + 1>();
    if (!load(apps)) {
        return 0;
    }
    const auto kSize =
        select_row(std::string_view{apps.data()}, apps, path.substr(kAppPrefix.size()));
    if (!kSize) {
        return 0;
    }
    // Form feed is forbidden in the saved list. Escape every possible script terminator.
    std::ranges::replace(apps.first(*kSize), '<', '\f');
    std::ranges::copy(kBefore, page.begin());
    std::ranges::copy(kAfter, page.subspan(kBefore.size() + *kSize).begin());
    return kBefore.size() + *kSize + kAfter.size();
}
}
#endif
