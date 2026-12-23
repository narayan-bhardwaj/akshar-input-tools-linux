#include "rules/pa_rules.h"
#include "rules/digit_util.h"

namespace akshar::rules {

std::vector<std::string> transliteratePunjabi(const std::string &word, int maxCandidates) {
    static const char *DIGITS[10] = {"੦", "੧", "੨", "੩", "੪", "੫", "੬", "੭", "੮", "੯"};
    return mapAsciiDigits(word, maxCandidates, DIGITS);
}

} // namespace akshar::rules
