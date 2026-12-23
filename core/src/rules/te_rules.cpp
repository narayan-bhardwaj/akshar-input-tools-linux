#include "rules/te_rules.h"
#include "rules/digit_util.h"

namespace akshar::rules {

std::vector<std::string> transliterateTelugu(const std::string &word, int maxCandidates) {
    static const char *DIGITS[10] = {"౦", "౧", "౨", "౩", "౪", "౫", "౬", "౭", "౮", "౯"};
    return mapAsciiDigits(word, maxCandidates, DIGITS);
}

} // namespace akshar::rules
