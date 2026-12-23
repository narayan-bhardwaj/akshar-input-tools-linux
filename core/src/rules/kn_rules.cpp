#include "rules/kn_rules.h"
#include "rules/digit_util.h"

namespace akshar::rules {

std::vector<std::string> transliterateKannada(const std::string &word, int maxCandidates) {
    static const char *DIGITS[10] = {"೦", "೧", "೨", "೩", "೪", "೫", "೬", "೭", "೮", "೯"};
    return mapAsciiDigits(word, maxCandidates, DIGITS);
}

} // namespace akshar::rules
