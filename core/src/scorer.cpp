/**
 * Weighted multi-pillar candidate ranker.
 * Combines normalized per-pillar scores (Recent, AI, Dict, Google, Rules) with a
 * consensus bonus (+15% per extra agreeing pillar), keeps numeric scores internal,
 * and optionally pins `lockedFirst` at index 0 to prevent async Space-commit swaps.
 */
#include "scorer.h"
#include "languages.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace akshar {

namespace {

bool isWordAllDigits(const std::string &word) {
    return !word.empty() && std::all_of(word.begin(), word.end(), [](unsigned char c) {
        return std::isdigit(c) != 0;
    });
}

struct Accumulator {
    std::string text;
    double baseSum = 0.0;
    double bestWeight = -1.0;
    std::string primarySource;
    uint32_t agreeCount = 0;
    size_t firstSeenOrder = 0;
};

} // namespace

double normalizeRecentFreq(uint32_t hits, size_t rankIdx) {
    const double rankDecay = 1.0 / (1.0 + 0.15 * static_cast<double>(rankIdx));
    if (hits == 0) {
        // Keep unpicked cached entries below a single explicit user pick (hits=1 -> ~0.289).
        return 0.15 * rankDecay;
    }
    const double hitNorm = std::min(1.0, std::log1p(static_cast<double>(hits)) / std::log1p(10.0));
    return hitNorm * rankDecay;
}

double rankPriorFreq(size_t rankIdx) {
    return 1.0 / (1.0 + 0.35 * static_cast<double>(rankIdx));
}

std::vector<RankedCandidateItem> rankMultiPillarCandidates(const std::string &inputWord,
                                                           const RankInput &input) {
    if (input.maxCandidates <= 0) {
        return {};
    }
    const bool wordDigits = isWordAllDigits(inputWord);
    std::unordered_map<std::string, Accumulator> accMap;
    size_t seq = 0;

    auto ingest = [&](const std::vector<CandidateProposal> &list,
                      const char *sourceName,
                      double pillarWeight) {
        std::unordered_set<std::string> seenInPillar;
        for (size_t i = 0; i < list.size(); ++i) {
            const auto &cand = list[i];
            if (cand.text.empty() || isDisallowedAsciiCandidate(cand.text) ||
                (!wordDigits && isAllAscii(cand.text))) {
                continue;
            }
            if (!seenInPillar.insert(cand.text).second) {
                continue;
            }
            const double norm = std::isfinite(cand.normFreq) ? std::clamp(cand.normFreq, 0.0, 1.0) : 0.0;
            const double contrib = pillarWeight * norm;
            auto it = accMap.find(cand.text);
            if (it == accMap.end()) {
                Accumulator acc;
                acc.text = cand.text;
                acc.baseSum = contrib;
                acc.bestWeight = pillarWeight;
                acc.primarySource = sourceName;
                acc.agreeCount = 1;
                acc.firstSeenOrder = seq++;
                accMap.emplace(cand.text, std::move(acc));
            } else {
                Accumulator &acc = it->second;
                acc.baseSum += contrib;
                acc.agreeCount += 1;
                if (pillarWeight > acc.bestWeight) {
                    acc.bestWeight = pillarWeight;
                    acc.primarySource = sourceName;
                }
            }
        }
    };

    ingest(input.recent, "recent", WEIGHT_RECENT);
    ingest(input.ai,     "ai",     WEIGHT_AI);
    ingest(input.dict,   "dict",   WEIGHT_DICT);
    ingest(input.google, "google", WEIGHT_GOOGLE);
    ingest(input.rules,  "rule",   WEIGHT_RULES);

    std::vector<RankedCandidateItem> ranked;
    ranked.reserve(accMap.size());

    std::vector<Accumulator> items;
    items.reserve(accMap.size());
    for (auto &kv : accMap) {
        items.push_back(std::move(kv.second));
    }

    auto finalScore = [](const Accumulator &a) -> double {
        const double bonus = 1.0 + CONSENSUS_BONUS_PER_EXTRA_PILLAR * static_cast<double>(a.agreeCount > 0 ? a.agreeCount - 1 : 0);
        return a.baseSum * bonus;
    };

    std::sort(items.begin(), items.end(), [&](const Accumulator &a, const Accumulator &b) {
        const double sa = finalScore(a);
        const double sb = finalScore(b);
        if (sa != sb) return sa > sb;
        if (a.agreeCount != b.agreeCount) return a.agreeCount > b.agreeCount;
        if (a.bestWeight != b.bestWeight) return a.bestWeight > b.bestWeight;
        return a.firstSeenOrder < b.firstSeenOrder;
    });

    if (!input.lockedFirst.empty()) {
        auto lockIt = std::find_if(items.begin(), items.end(), [&](const Accumulator &a) {
            return a.text == input.lockedFirst;
        });
        if (lockIt != items.end() && lockIt != items.begin()) {
            Accumulator pinned = std::move(*lockIt);
            items.erase(lockIt);
            items.insert(items.begin(), std::move(pinned));
        }
    }

    const size_t cap = static_cast<size_t>(input.maxCandidates);
    for (size_t i = 0; i < items.size() && i < cap; ++i) {
        ranked.push_back({
            std::move(items[i].text),
            std::move(items[i].primarySource),
            items[i].agreeCount,
            finalScore(items[i]),
        });
    }
    return ranked;
}

} // namespace akshar
