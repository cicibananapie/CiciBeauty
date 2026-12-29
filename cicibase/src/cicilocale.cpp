// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "cicilocale.h"

#include <algorithm>
#include <string>

namespace {

std::string normalizedTag(std::u8string_view locale) {
    std::string tag;
    tag.reserve(locale.size());

    for (char8_t c8 : locale) {
        char c = static_cast<char>(c8);
        if (c == '.' || c == '@') {
            break;
        }

        if (c == '-') {
            c = '_';
        } else if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }

        tag.push_back(c);
    }

    return tag;
}

bool containsToken(const std::string& text, const char* token) {
    return text.find(token) != std::string::npos;
}

}

namespace CiciLocale {

const char8_t kEnglishUS[] = u8"en_US";
const char8_t kSimplifiedChinese[] = u8"zh_CN";
const char8_t kTraditionalChinese[] = u8"zh_TW";
const char8_t kJapanese[] = u8"ja_JP";
const char8_t kKorean[] = u8"ko_KR";

std::u8string normalize(std::u8string_view locale) {
    const std::string tag = normalizedTag(locale);
    if (tag.empty()) {
        return kEnglishUS;
    }

    if (tag == "zh" || tag.starts_with("zh_")) {
        if (containsToken(tag, "hant") ||
            containsToken(tag, "_tw") ||
            containsToken(tag, "_hk") ||
            containsToken(tag, "_mo")) {
            return kTraditionalChinese;
        }

        return kSimplifiedChinese;
    }

    if (tag == "ja" || tag.starts_with("ja_")) {
        return kJapanese;
    }

    if (tag == "ko" || tag.starts_with("ko_")) {
        return kKorean;
    }

    return kEnglishUS;
}

}
