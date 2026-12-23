#ifndef CORE_SCORER_H
#define CORE_SCORER_H

#include <cstdint>
#include <string>
#include <vector>

namespace akshar {

struct CandidateProposal {
    std::string text;
    double normFreq = 0.0; // [0.0, 1.0]
};

struct RankedCandidateItem {
    std::string text;
    std::string primarySource; // "recent" | "dict" | "rule" | "google" | "ai"
    uint32_t agreeCount = 1;
    double score = 0.0;
};

struct RankInput {
    std::vector<CandidateProposal> recent;
    std::vector<CandidateProposal> dict;
    std::vector<CandidateProposal> rules;
    std::vector<CandidateProposal> google;
    std::vector<CandidateProposal> ai;
    std::string lockedFirst;
    int maxCandidates = 10;
};

constexpr double WEIGHT_RECENT = 0.35;
constexpr double WEIGHT_AI     = 0.30;
constexpr double WEIGHT_DICT   = 0.22;
constexpr double WEIGHT_GOOGLE = 0.20;
constexpr double WEIGHT_RULES  = 0.13;
constexpr double CONSENSUS_BONUS_PER_EXTRA_PILLAR = 0.15;

/**
 * Normalize per-candidate SQLite pick count into [0.0, 1.0] blended gently with rank decay.
 */
double normalizeRecentFreq(uint32_t hits, size_t rankIdx);

/**
 * Default rank-based normalized prior [0.0, 1.0] for pillars without numeric frequencies.
 */
double rankPriorFreq(size_t rankIdx);

/**
 * Combine and rank proposals from up to 5 pillars using weighted frequency scores
 * plus multi-pillar consensus boost. When lockedFirst is non-empty and present among
 * eligible candidates, it stays pinned at index 0 to prevent async UI jumps on Space.
 */
std::vector<RankedCandidateItem> rankMultiPillarCandidates(const std::string &inputWord,
                                                           const RankInput &input);

} // namespace akshar

#endif // CORE_SCORER_H
