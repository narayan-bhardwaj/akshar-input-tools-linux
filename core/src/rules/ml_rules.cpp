#include "rules/ml_rules.h"
#include "rules/digit_util.h"

namespace akshar::rules {

std::vector<std::string> transliterateMalayalam(const std::string &word, int maxCandidates) {
    static const char *DIGITS[10] = {"൦", "൧", "൨", "൩", "൪", "൫", "൬", "൭", "൮", "൯"};
    return mapAsciiDigits(word, maxCandidates, DIGITS);
}

} // namespace akshar::rules
