// 2.0.6: the settings from the Driver Display page in the launcher (the helper, bin/driver-display-helper.exe), not
// the addon settings list. The page saves config.json in the helper's data folder; the build copies it into this
// addon's game folder (swofty/addons/sedz.driver-display/), and the page also writes it there at once, so a running
// game picks a change up within 2 s (dd_cfg::poll from the frame callback).
//
// {"screen": "classic" | "custom:<id>" | ..., "settings": {"verbose": false, "wear_amber": 40, "shift_lights": "all", ...}}
//
// DD_SETTING keeps SWOFTY_SETTING's shape (a value read with its name, its default when the file or the key is
// missing), so the code that reads the settings didn't change.
#pragma once

#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <type_traits>
#include <deque>

#include <swofty/json.hpp>
#include <swofty/storage.hpp>

namespace dd_cfg {

inline std::mutex g_mu;
inline swofty::json::Value g_settings; // the "settings" object of the last config.json read
inline std::deque<std::string> g_strings; // the text values handed out as string_views (kept: a reload adds, never frees)
inline std::string g_text;
inline double g_poll = 1e9;

template <class T> struct setting {
    using type = T;
    const char *id;
    T fallback;

    T get() const
    {
        std::lock_guard<std::mutex> lk(g_mu);
        const swofty::json::Value &all = g_settings; // const: a missing key reads as null, nothing is added
        const swofty::json::Value &v = all[id];
        if constexpr (std::is_same_v<T, bool>) {
            return v.is_bool() ? v.as_bool() : fallback;
        } else if constexpr (std::is_integral_v<T>) {
            return v.is_number() ? T(v.as_double() + (v.as_double() < 0 ? -0.5 : 0.5)) : fallback;
        } else {
            if (!v.is_string())
                return fallback;
            std::string_view s = v.as_string();
            for (auto &k : g_strings)
                if (k == s)
                    return k;
            g_strings.emplace_back(s);
            return g_strings.back();
        }
    }

    operator T() const { return get(); }
    friend bool operator==(const setting &s, T v) { return s.get() == v; }
};

inline void parse(const std::string &text)
{
    swofty::json::Error err;
    swofty::json::Value v = swofty::json::parse(text, &err);
    if (!err.ok() || !v.is_object()) {
        swofty::log("[driver-display] config.json is not valid JSON (%s); keeping the previous page settings", err.message.c_str());
        return;
    }
    const swofty::json::Value &cv = v;
    size_t n = cv["settings"].is_object() ? cv["settings"].size() : 0;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_settings = cv["settings"].is_object() ? cv["settings"] : swofty::json::Value::object();
    }
    swofty::log("[driver-display] page settings read: screen %s, %zu setting(s)", std::string(cv["screen"].as_string("?")).c_str(), n);
}

// the flow thread, every frame: config.json read again every 2 s (at once the first time)
inline void poll(double dt)
{
    if ((g_poll += dt) < 2.0)
        return;
    g_poll = 0;
    std::string text;
    if (swofty::storage::read("config.json", text) != swofty::storage::Result::ok)
        text.clear();
    if (text == g_text)
        return;
    g_text = text;
    if (text.empty()) {
        std::lock_guard<std::mutex> lk(g_mu);
        g_settings = swofty::json::Value::object();
        return;
    }
    parse(text);
}

} // namespace dd_cfg

#define DD_SETTING(type, id, fallback) inline const ::dd_cfg::setting<type> id{#id, fallback}
