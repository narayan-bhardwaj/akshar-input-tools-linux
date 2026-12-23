#include "rules/or_rules.h"
#include "rules/digit_util.h"

namespace akshar::rules {

std::vector<std::string> transliterateOdia(const std::string &word, int maxCandidates) {
    static const char *DIGITS[10] = {"୦", "୧", "୨", "୩", "୪", "୫", "୬", "୭", "୮", "୯"};
    return mapAsciiDigits(word, maxCandidates, DIGITS);
}

} // namespace akshar::rules
