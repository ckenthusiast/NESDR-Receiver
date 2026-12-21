#pragma once

#include <string>

namespace nesdr {

// Holds a Freeview channel until the DVB frontend is ready to play it.
struct TvPlayRetry {
    std::string pending;

    void arm(const std::string& channel) { pending = channel; }
    void clear() { pending.clear(); }

    // Returns the channel to play once the frontend is ready and no switch is running.
    std::string takeIfReady(bool frontendReady, bool switching) {
        if (pending.empty() || switching || !frontendReady) return {};
        std::string channel = pending;
        pending.clear();
        return channel;
    }
};

}  // namespace nesdr
