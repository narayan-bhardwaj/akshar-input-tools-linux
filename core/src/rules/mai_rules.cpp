#include "rules/mai_rules.h"
#include "rules/digit_util.h"

namespace akshar::rules {

std::vector<std::string> transliterateMaithili(const std::string &word, int maxCandidates) {
    static const char *DIGITS[10] = {"०", "१", "२", "३", "४", "५", "६", "७", "८", "९"};
    return mapAsciiDigits(word, maxCandidates, DIGITS);
}

} // namespace akshar::rules
