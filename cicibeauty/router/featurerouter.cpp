// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "featurerouter.h"

#include <algorithm>
#include <cctype>
#include <limits>

#include "log.h"

namespace CiciRoute {

namespace {

constexpr std::u8string_view kSchemePrefix = u8"cici://";
constexpr size_t kMaxRouteLength = 1024;

bool isAsciiAlphaNum(char8_t ch) {
    const unsigned char c = static_cast<unsigned char>(ch);
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

bool isValidTokenChar(char8_t ch) {
    return isAsciiAlphaNum(ch) || ch == u8'_' || ch == u8'-' || ch == u8'.';
}

char8_t toLowerAscii(char8_t ch) {
    if (ch >= u8'A' && ch <= u8'Z') {
        return static_cast<char8_t>(ch - u8'A' + u8'a');
    }
    return ch;
}

std::u8string toLowerAsciiString(std::u8string_view text) {
    std::u8string result;
    result.reserve(text.size());
    for (char8_t ch : text) {
        result.push_back(toLowerAscii(ch));
    }
    return result;
}

int hexDigitValue(char8_t ch) {
    if (ch >= u8'0' && ch <= u8'9') {
        return static_cast<int>(ch - u8'0');
    }
    if (ch >= u8'a' && ch <= u8'f') {
        return 10 + static_cast<int>(ch - u8'a');
    }
    if (ch >= u8'A' && ch <= u8'F') {
        return 10 + static_cast<int>(ch - u8'A');
    }
    return -1;
}

bool decodePercent(std::u8string_view input, std::u8string& output) {
    output.clear();
    output.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        const char8_t ch = input[i];
        if (ch == u8'%') {
            if (i + 2 >= input.size()) {
                return false;
            }
            const int hi = hexDigitValue(input[i + 1]);
            const int lo = hexDigitValue(input[i + 2]);
            if (hi < 0 || lo < 0) {
                return false;
            }
            const uint8_t byte = static_cast<uint8_t>((hi << 4) | lo);
            if (byte == 0) {
                return false;
            }
            output.push_back(static_cast<char8_t>(byte));
            i += 2;
        } else {
            if (ch == u8'\0' || ch == u8'\r' || ch == u8'\n') {
                return false;
            }
            output.push_back(ch);
        }
    }
    return true;
}

bool isValidToken(std::u8string_view token) {
    if (token.empty()) {
        return false;
    }
    for (char8_t ch : token) {
        if (!isValidTokenChar(ch)) {
            return false;
        }
    }
    return true;
}

std::u8string_view trimSpaces(std::u8string_view text) {
    size_t start = 0;
    while (start < text.size() && (text[start] == u8' ' || text[start] == u8'\t')) {
        ++start;
    }
    size_t end = text.size();
    while (end > start && (text[end - 1] == u8' ' || text[end - 1] == u8'\t')) {
        --end;
    }
    return text.substr(start, end - start);
}

bool containsControlChar(std::u8string_view text) {
    for (char8_t ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7f) {
            return true;
        }
    }
    return false;
}

} // namespace

std::u8string FeatureRoute::queryValue(std::u8string_view key) const {
    const auto it = query.find(key);
    if (it == query.end()) {
        return {};
    }
    return it->second;
}

std::optional<uint64_t> FeatureRoute::queryUInt64(std::u8string_view key) const {
    const auto it = query.find(key);
    if (it == query.end() || it->second.empty()) {
        return std::nullopt;
    }
    uint64_t value = 0;
    for (char8_t ch : it->second) {
        if (ch < u8'0' || ch > u8'9') {
            return std::nullopt;
        }
        const uint64_t digit = static_cast<uint64_t>(ch - u8'0');
        if (value > ((std::numeric_limits<uint64_t>::max)() - digit) / 10) {
            return std::nullopt;
        }
        value = value * 10 + digit;
    }
    return value;
}

bool parseFeatureRoute(std::u8string_view uri, FeatureRoute& out) {
    out = FeatureRoute{};
    if (containsControlChar(uri)) {
        return false;
    }
    const std::u8string_view trimmed = trimSpaces(uri);
    if (trimmed.empty() || trimmed.size() > kMaxRouteLength) {
        return false;
    }
    if (trimmed.size() <= kSchemePrefix.size()) {
        return false;
    }
    for (size_t i = 0; i < kSchemePrefix.size(); ++i) {
        if (toLowerAscii(trimmed[i]) != kSchemePrefix[i]) {
            return false;
        }
    }

    std::u8string_view rest = trimmed.substr(kSchemePrefix.size());
    const size_t hashPos = rest.find(u8'#');
    if (hashPos != std::u8string_view::npos) {
        rest = rest.substr(0, hashPos);
    }

    std::u8string_view queryPart;
    const size_t queryPos = rest.find(u8'?');
    if (queryPos != std::u8string_view::npos) {
        queryPart = rest.substr(queryPos + 1);
        rest = rest.substr(0, queryPos);
    }

    const size_t slashPos = rest.find(u8'/');
    const std::u8string_view domainView = (slashPos == std::u8string_view::npos) ? rest : rest.substr(0, slashPos);
    if (!isValidToken(domainView)) {
        return false;
    }

    FeatureRoute parsed;
    parsed.raw = std::u8string(trimmed);
    parsed.domain = toLowerAsciiString(domainView);

    if (slashPos != std::u8string_view::npos) {
        std::u8string_view pathPart = rest.substr(slashPos + 1);
        size_t pos = 0;
        while (pos < pathPart.size()) {
            const size_t nextSlash = pathPart.find(u8'/', pos);
            const std::u8string_view seg =
                (nextSlash == std::u8string_view::npos) ? pathPart.substr(pos) : pathPart.substr(pos, nextSlash - pos);
            if (!seg.empty()) {
                if (!isValidToken(seg)) {
                    return false;
                }
                parsed.pathSegments.push_back(toLowerAsciiString(seg));
            }
            if (nextSlash == std::u8string_view::npos) {
                break;
            }
            pos = nextSlash + 1;
        }
    }

    if (!queryPart.empty()) {
        size_t pos = 0;
        while (pos < queryPart.size()) {
            const size_t ampPos = queryPart.find(u8'&', pos);
            const std::u8string_view pair =
                (ampPos == std::u8string_view::npos) ? queryPart.substr(pos) : queryPart.substr(pos, ampPos - pos);
            if (!pair.empty()) {
                const size_t eqPos = pair.find(u8'=');
                const std::u8string_view rawKey =
                    (eqPos == std::u8string_view::npos) ? pair : pair.substr(0, eqPos);
                const std::u8string_view rawVal =
                    (eqPos == std::u8string_view::npos) ? std::u8string_view{} : pair.substr(eqPos + 1);
                if (!isValidToken(rawKey)) {
                    return false;
                }
                std::u8string decodedVal;
                if (!decodePercent(rawVal, decodedVal)) {
                    return false;
                }
                parsed.query[toLowerAsciiString(rawKey)] = std::move(decodedVal);
            }
            if (ampPos == std::u8string_view::npos) {
                break;
            }
            pos = ampPos + 1;
        }
    }

    out = std::move(parsed);
    return true;
}

void FeatureRouter::registerHandler(std::u8string domain, Handler handler) {
    if (domain.empty() || !handler) {
        return;
    }
    handlers_[toLowerAsciiString(domain)] = std::move(handler);
}

bool FeatureRouter::navigate(std::u8string_view uri, std::u8string_view source) {
    FeatureRoute route;
    if (!parseFeatureRoute(uri, route)) {
        LogWarn << "FeatureRouter: invalid route uri=" << std::u8string(uri)
                << " source=" << std::u8string(source) << logEnd;
        return false;
    }

    const auto it = handlers_.find(route.domain);
    if (it == handlers_.end()) {
        LogWarn << "FeatureRouter: no handler for domain=" << route.domain
                << " uri=" << route.raw << " source=" << std::u8string(source) << logEnd;
        return false;
    }

    LogInfo << "FeatureRouter: navigate uri=" << route.raw
            << " source=" << std::u8string(source) << logEnd;
    if (!it->second(route)) {
        pending_ = std::move(route);
        LogInfo << "FeatureRouter: deferred route uri=" << pending_->raw << logEnd;
        return true;
    }

    pending_.reset();
    return true;
}

void FeatureRouter::flushPending() {
    if (!pending_.has_value()) {
        return;
    }
    const auto it = handlers_.find(pending_->domain);
    if (it == handlers_.end()) {
        pending_.reset();
        return;
    }
    FeatureRoute route = std::move(*pending_);
    pending_.reset();
    if (!it->second(route)) {
        pending_ = std::move(route);
    }
}

void FeatureRouter::clearPending() {
    pending_.reset();
}

} // namespace CiciRoute
