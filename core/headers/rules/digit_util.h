/**
 * Shared ASCII-to-native numeral mapper used by the 22 non-Hindi Indic/Sinhala
 * rule files while their dedicated phonetic transliteration rules are developed.
 */
#ifndef CORE_RULES_DIGIT_UTIL_H
#define CORE_RULES_DIGIT_UTIL_H

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace akshar::rules {

inline std::vector<std::string> mapAsciiDigits(const std::string &word,
                                               int maxCandidates,
                                               const char *const digits[10]) {
    if (word.empty() || maxCandidates <= 0) return {};
    const bool allDigits = std::all_of(word.begin(), word.end(), [](unsigned char c) {
        return std::isdigit(c) != 0;
    });
    if (!allDigits) return {};

    std::string native;
    native.reserve(word.size() * 4);
    for (char c : word) {
        native += digits[c - '0'];
    }

    std::vector<std::string> out;
    out.push_back(std::move(native));
    if (maxCandidates > 1) {
        out.push_back(word);
    }
    return out;
}

} // namespace akshar::rules

#endif // CORE_RULES_DIGIT_UTIL_H
