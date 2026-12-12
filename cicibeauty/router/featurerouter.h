// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace CiciRoute {

struct FeatureRoute {
    std::u8string raw;
    std::u8string domain;
    std::vector<std::u8string> pathSegments;
    std::map<std::u8string, std::u8string, std::less<>> query;

    bool isValid() const {
        return !domain.empty();
    }

    std::u8string queryValue(std::u8string_view key) const;
    std::optional<uint64_t> queryUInt64(std::u8string_view key) const;
};

bool parseFeatureRoute(std::u8string_view uri, FeatureRoute& out);

class FeatureRouter {
public:
    // Return true if the route was handled immediately, or false if the target is
    // not ready yet and should be retried once flushPending() is called.
    using Handler = std::function<bool(const FeatureRoute&)>;

    void registerHandler(std::u8string domain, Handler handler);
    bool navigate(std::u8string_view uri, std::u8string_view source = {});
    void flushPending();
    void clearPending();
    bool hasPending() const {
        return pending_.has_value();
    }

private:
    std::map<std::u8string, Handler, std::less<>> handlers_;
    std::optional<FeatureRoute> pending_;
};

} // namespace CiciRoute
