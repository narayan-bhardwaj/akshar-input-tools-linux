#include "rules/si_rules.h"
#include "rules/digit_util.h"

namespace akshar::rules {

std::vector<std::string> transliterateSinhala(const std::string &word, int maxCandidates) {
    static const char *DIGITS[10] = {"෦", "෧", "෨", "෩", "෪", "෫", "෬", "෭", "෮", "෯"};
    return mapAsciiDigits(word, maxCandidates, DIGITS);
}

} // namespace akshar::rules
