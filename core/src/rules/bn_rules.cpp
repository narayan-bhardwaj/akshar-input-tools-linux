#include "rules/bn_rules.h"
#include "rules/digit_util.h"

namespace akshar::rules {

std::vector<std::string> transliterateBengali(const std::string &word, int maxCandidates) {
    static const char *DIGITS[10] = {"০", "১", "২", "৩", "৪", "৫", "৬", "৭", "৮", "৯"};
    return mapAsciiDigits(word, maxCandidates, DIGITS);
}

} // namespace akshar::rules
