#ifndef CORE_RULES_TA_RULES_H
#define CORE_RULES_TA_RULES_H

#include <string>
#include <vector>

namespace akshar::rules {

/**
 * Tamil ("ta") rules — native digit mapping (0-9).
 */
std::vector<std::string> transliterateTamil(const std::string &word, int maxCandidates = 5);

} // namespace akshar::rules

#endif // CORE_RULES_TA_RULES_H
