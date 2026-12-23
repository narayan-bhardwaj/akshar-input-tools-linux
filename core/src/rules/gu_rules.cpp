#include "rules/gu_rules.h"
#include "rules/digit_util.h"

namespace akshar::rules {

std::vector<std::string> transliterateGujarati(const std::string &word, int maxCandidates) {
    static const char *DIGITS[10] = {"૦", "૧", "૨", "૩", "૪", "૫", "૬", "૭", "૮", "૯"};
    return mapAsciiDigits(word, maxCandidates, DIGITS);
}

} // namespace akshar::rules
