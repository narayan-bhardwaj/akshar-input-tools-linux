#include "rules/ta_rules.h"
#include "rules/digit_util.h"

namespace akshar::rules {

std::vector<std::string> transliterateTamil(const std::string &word, int maxCandidates) {
    static const char *DIGITS[10] = {"௦", "௧", "௨", "௩", "௪", "௫", "௬", "௭", "௮", "௯"};
    return mapAsciiDigits(word, maxCandidates, DIGITS);
}

} // namespace akshar::rules
