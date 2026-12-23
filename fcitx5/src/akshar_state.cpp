/**
 * Implements Fcitx 5 key handling, candidate ranking via libakshar.so, async Google
 * API updates with #1-candidate locking, ime.conf hot-reloading, and Option B
 * post-space horizontal emoji selection (Space/Enter/Tab insert +1 space; letters,
 * digits, Esc, and Shift+Space/Enter dismiss cleanly).
 */
#include "akshar_state.h"
#include "akshar_engine.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <memory>
#include <tuple>
#include <sys/stat.h>
#include <fcitx/inputpanel.h>
#include <fcitx-utils/eventdispatcher.h>
#include <fcitx-utils/eventloopinterface.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/keysymgen.h>

namespace akshar {

namespace {

constexpr size_t MAX_BUFFER_LEN = 64;
constexpr uint64_t GOOGLE_DEBOUNCE_USEC = 120000ULL; // 120 ms

std::string resolveImeConfigPath() {
    const char *xdgConfig = std::getenv("XDG_CONFIG_HOME");
    if (xdgConfig && xdgConfig[0] != '\0') {
        return std::string(xdgConfig) + "/akshar-input-tools/ime.conf";
    }
    const char *home = std::getenv("HOME");
    if (home && home[0] != '\0') {
        return std::string(home) + "/.config/akshar-input-tools/ime.conf";
    }
    return {};
}

std::string toLowerAscii(const std::string &s) {
    std::string out = s;
    for (char &c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

char getWordChar(const fcitx::Key &key) {
    return static_cast<char>(key.sym() & 0xFF);
}

std::string trimCopy(const std::string &s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

bool parseBoolPref(const std::string &val, bool fallback) {
    std::string lower;
    lower.reserve(val.size());
    for (unsigned char c : val) {
        lower.push_back(static_cast<char>(std::tolower(c)));
    }
    if (lower == "true" || lower == "1" || lower == "yes" || lower == "on") return true;
    if (lower == "false" || lower == "0" || lower == "no" || lower == "off") return false;
    return fallback;
}

std::string makeCandidateLabel(size_t oneBasedIdx) {
    if (oneBasedIdx == 10) {
        return "0.   ";
    }
    return std::to_string(oneBasedIdx) + ".   ";
}

std::vector<std::string> extractAndFreeCandidates(AksharCandidates *res) {
    std::vector<std::string> out;
    if (res) {
        out.reserve(res->count);
        for (size_t i = 0; i < res->count; ++i) {
            if (res->items && res->items[i]) {
                out.emplace_back(res->items[i]);
            }
        }
        akshar_free_candidates(res);
    }
    return out;
}

bool isAllAscii(const std::string &s) {
    for (unsigned char c : s) {
        if (c >= 0x80) return false;
    }
    return true;
}

bool isAllDigits(const std::string &s) {
    return !s.empty() && std::all_of(s.begin(), s.end(),
                                     [](unsigned char c) { return std::isdigit(c); });
}

bool isDisallowedCandidate(const std::string &cand, const std::string &inputBuf) {
    if (cand.empty()) return true;
    if (!isAllAscii(cand)) return false;
    return !(isAllDigits(cand) && isAllDigits(inputBuf));
}

bool isWordKey(const fcitx::Key &key) {
    if (key.isModifier()) {
        return false;
    }
    if (key.states().test(fcitx::KeyState::Ctrl) ||
        key.states().test(fcitx::KeyState::Alt) ||
        key.states().test(fcitx::KeyState::Super)) {
        return false;
    }
    return (key.sym() >= 'a' && key.sym() <= 'z') ||
           (key.sym() >= 'A' && key.sym() <= 'Z') ||
           key.sym() == '_' || key.sym() == '\'';
}

bool isHalantMarkerKey(const fcitx::Key &key) {
    if (key.isModifier()) return false;
    if (key.states().test(fcitx::KeyState::Ctrl) ||
        key.states().test(fcitx::KeyState::Alt) ||
        key.states().test(fcitx::KeyState::Super)) {
        return false;
    }
    // Note: '.' is intentionally omitted so normal sentence punctuation commits the word.
    return key.sym() == '~' || key.sym() == '\\';
}

bool isDigitKey(const fcitx::Key &key) {
    if (key.isModifier()) return false;
    if (key.states().test(fcitx::KeyState::Ctrl) ||
        key.states().test(fcitx::KeyState::Alt) ||
        key.states().test(fcitx::KeyState::Super)) {
        return false;
    }
    return (key.sym() >= '0' && key.sym() <= '9') ||
           (key.sym() >= FcitxKey_KP_0 && key.sym() <= FcitxKey_KP_9);
}

char getDigitChar(const fcitx::Key &key) {
    if (key.sym() >= '0' && key.sym() <= '9') {
        return static_cast<char>(key.sym());
    }
    if (key.sym() >= FcitxKey_KP_0 && key.sym() <= FcitxKey_KP_9) {
        return static_cast<char>('0' + (key.sym() - FcitxKey_KP_0));
    }
    return '0';
}

} // namespace

AksharCandidateWord::AksharCandidateWord(AksharState *state, std::string text, std::string comment, std::string label)
    : state_(state), textStr_(std::move(text)) {
    setText(fcitx::Text(textStr_));
    if (!comment.empty()) {
        setComment(fcitx::Text(comment));
    }
    if (!label.empty()) {
        setCustomLabel(fcitx::Text(label));
    }
}

void AksharCandidateWord::select(fcitx::InputContext *inputContext) const {
    FCITX_UNUSED(inputContext);
    if (state_) {
        state_->commitTextAndLearn(textStr_, " ");
    }
}

AksharState::AksharState(AksharEngine *engine, fcitx::InputContext *ic)
    : engine_(engine),
      ic_(ic),
      buffer_(""),
      currentLang_("hi"),
      requestSeq_(0),
      isEnabled_(true),
      imeConfigPath_(resolveImeConfigPath()),
      imeConfigMtimeNs_(-1) {
    loadImeConfigIfChanged();
}

AksharState::~AksharState() {
    googleDebounceTimer_.reset();
}

void AksharState::loadImeConfigIfChanged() {
    if (imeConfigPath_.empty()) {
        return;
    }
    struct stat st{};
    if (stat(imeConfigPath_.c_str(), &st) != 0) {
        if (imeConfigMtimeNs_ != -1) {
            config_ = ImeConfig{};
            imeConfigMtimeNs_ = -1;
            imeConfigInode_ = 0;
            imeConfigSize_ = -1;
        }
        return;
    }

    long long mtimeNs = static_cast<long long>(st.st_mtim.tv_sec) * 1000000000LL + st.st_mtim.tv_nsec;
    uint64_t inode = static_cast<uint64_t>(st.st_ino);
    int64_t fileSize = static_cast<int64_t>(st.st_size);
    if (mtimeNs == imeConfigMtimeNs_ && inode == imeConfigInode_ && fileSize == imeConfigSize_) {
        return;
    }

    std::ifstream in(imeConfigPath_);
    if (!in.is_open()) {
        return;
    }
    imeConfigMtimeNs_ = mtimeNs;
    imeConfigInode_ = inode;
    imeConfigSize_ = fileSize;

    ImeConfig loaded;
    std::vector<std::tuple<std::string, std::string, std::string>> langOverrides;
    std::string line;
    while (std::getline(in, line)) {
        std::string trimmed = trimCopy(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == '[') {
            continue;
        }
        size_t eq = trimmed.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string key = trimCopy(trimmed.substr(0, eq));
        std::string val = trimCopy(trimmed.substr(eq + 1));

        if (key == "enable_recent_suggestions") {
            loaded.enableRecents = parseBoolPref(val, loaded.enableRecents);
        } else if (key == "enable_dict_suggestions") {
            loaded.enableDict = parseBoolPref(val, loaded.enableDict);
        } else if (key == "enable_rule_suggestions") {
            loaded.enableRules = parseBoolPref(val, loaded.enableRules);
        } else if (key == "enable_google_suggestions") {
            loaded.enableGoogle = parseBoolPref(val, loaded.enableGoogle);
        } else if (key == "enable_indic_numerals") {
            loaded.enableIndicNumerals = parseBoolPref(val, loaded.enableIndicNumerals);
        } else if (key == "enable_emoji_suggestions") {
            loaded.enableEmoji = parseBoolPref(val, loaded.enableEmoji);
        } else if (key == "max_suggestion_box_size") {
            try {
                size_t parsedPos = 0;
                int parsed = std::stoi(val, &parsedPos);
                if (parsedPos == val.size()) {
                    loaded.maxSuggestionBoxSize = std::clamp(parsed, 0, 10);
                }
            } catch (...) {
            }
        } else if (key == "max_emoji_suggestion_size") {
            try {
                size_t parsedPos = 0;
                int parsed = std::stoi(val, &parsedPos);
                if (parsedPos == val.size()) {
                    loaded.maxEmojiSuggestionSize = std::clamp(parsed, 0, 10);
                }
            } catch (...) {
            }
        } else if (key.rfind("lang.", 0) == 0) {
            size_t dot2 = key.find('.', 5);
            if (dot2 != std::string::npos && dot2 > 5) {
                std::string code = toLowerAscii(key.substr(5, dot2 - 5));
                std::string subKey = key.substr(dot2 + 1);
                langOverrides.emplace_back(std::move(code), std::move(subKey), std::move(val));
            }
        }
    }
    // Apply per-language overrides on top of final global defaults regardless of line order.
    for (const auto &[code, subKey, val] : langOverrides) {
        auto &lp = loaded.perLang.emplace(
            code,
            PillarPrefs{loaded.enableRecents, loaded.enableDict, loaded.enableRules, loaded.enableGoogle, loaded.enableIndicNumerals, loaded.enableEmoji}
        ).first->second;
        if (subKey == "enable_recent_suggestions") {
            lp.enableRecents = parseBoolPref(val, lp.enableRecents);
        } else if (subKey == "enable_dict_suggestions") {
            lp.enableDict = parseBoolPref(val, lp.enableDict);
        } else if (subKey == "enable_rule_suggestions") {
            lp.enableRules = parseBoolPref(val, lp.enableRules);
        } else if (subKey == "enable_google_suggestions") {
            lp.enableGoogle = parseBoolPref(val, lp.enableGoogle);
        } else if (subKey == "enable_indic_numerals") {
            lp.enableIndicNumerals = parseBoolPref(val, lp.enableIndicNumerals);
        } else if (subKey == "enable_emoji_suggestions") {
            lp.enableEmoji = parseBoolPref(val, lp.enableEmoji);
        }
    }
    config_ = std::move(loaded);
}

void AksharState::reset() {
    googleDebounceTimer_.reset();
    clearEmojiCandidates();
    buffer_.clear();
    currentCandidates_.clear();
    requestSeq_++;

    if (ic_) {
        ic_->inputPanel().reset();
        ic_->updatePreedit();
        ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
    }
}

void AksharState::clearEmojiCandidates() {
    emojiMode_ = false;
    emojiCandidates_.clear();
}

void AksharState::showEmojiCandidates(const std::string &nativeWord, const std::string &romanWord) {
    clearEmojiCandidates();
    const int emojiCap = std::clamp(config_.maxEmojiSuggestionSize, 0, 10);
    if (!engine_ || !ic_ || emojiCap <= 0 || !config_.forLang(currentLang_).enableEmoji) {
        return;
    }
    const size_t maxCount = static_cast<size_t>(emojiCap);
    auto stripVs = [](const std::string &s) -> std::string {
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size();) {
            if (i + 2 < s.size() &&
                static_cast<unsigned char>(s[i]) == 0xEF &&
                static_cast<unsigned char>(s[i + 1]) == 0xB8 &&
                (static_cast<unsigned char>(s[i + 2]) == 0x8E ||
                 static_cast<unsigned char>(s[i + 2]) == 0x8F)) {
                i += 3;
                continue;
            }
            out.push_back(s[i++]);
        }
        return out;
    };
    auto mergeUnique = [&](const std::string &query) {
        if (query.empty() || emojiCandidates_.size() >= maxCount) return;
        std::vector<std::string> res = extractAndFreeCandidates(
            akshar_get_emoji_suggestions(engine_->rawCore(), currentLang_.c_str(), query.c_str(), emojiCap));
        for (auto &em : res) {
            if (em.empty()) continue;
            const std::string base = stripVs(em);
            auto it = std::find_if(emojiCandidates_.begin(), emojiCandidates_.end(), [&](const std::string &existing) {
                return stripVs(existing) == base;
            });
            if (it == emojiCandidates_.end()) {
                emojiCandidates_.push_back(std::move(em));
                if (emojiCandidates_.size() >= maxCount) break;
            } else if (em.find("\xEF\xB8\x8F") != std::string::npos &&
                       it->find("\xEF\xB8\x8F") == std::string::npos) {
                *it = std::move(em);
            }
        }
    };
    mergeUnique(nativeWord);
    mergeUnique(romanWord);
    if (emojiCandidates_.empty()) {
        return;
    }

    auto candList = std::make_unique<fcitx::CommonCandidateList>();
    candList->setPageSize(static_cast<int>(emojiCandidates_.size()));
    candList->setLayoutHint(fcitx::CandidateLayoutHint::Horizontal);
    candList->setCursorIncludeUnselected(false);
    for (const auto &em : emojiCandidates_) {
        candList->append<AksharCandidateWord>(this, em, "", "");
    }
    candList->setGlobalCursorIndex(0);
    ic_->inputPanel().setCandidateList(std::move(candList));
    ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
    emojiMode_ = true;
}

void AksharState::commitTextAndLearn(const std::string &chosen, const std::string &trailing) {
    const std::string prevRoman = buffer_;
    if (emojiMode_) {
        clearEmojiCandidates();
        if (ic_) {
            ic_->commitString(chosen + trailing);
        }
        reset();
        return;
    }
    if (!buffer_.empty() && !isDisallowedCandidate(chosen, buffer_) &&
        (isAllDigits(buffer_) || chosen != buffer_)) {
        std::string lowerWord = toLowerAscii(buffer_);
        akshar_learn_word(engine_->rawCore(), currentLang_.c_str(), lowerWord.c_str(), chosen.c_str());
    }
    if (ic_) {
        ic_->commitString(chosen + trailing);
    }
    reset();
    if (trailing == " " && !prevRoman.empty() && !isAllDigits(prevRoman)) {
        showEmojiCandidates(chosen, toLowerAscii(prevRoman));
    }
}

void AksharState::commitSelected(const std::string &trailing) {
    if (buffer_.empty()) {
        reset();
        return;
    }

    std::string chosen = buffer_;
    bool hasChosenCandidate = false;
    auto candList = ic_->inputPanel().candidateList();
    if (candList && candList->size() > 0) {
        int cursorIdx = candList->cursorIndex();
        if (cursorIdx >= 0 && cursorIdx < static_cast<int>(currentCandidates_.size())) {
            chosen = currentCandidates_[cursorIdx];
            hasChosenCandidate = true;
        } else if (!currentCandidates_.empty()) {
            chosen = currentCandidates_[0];
            hasChosenCandidate = true;
        }
    } else if (!currentCandidates_.empty()) {
        chosen = currentCandidates_[0];
        hasChosenCandidate = true;
    }

    if (hasChosenCandidate) {
        commitTextAndLearn(chosen, trailing);
    } else {
        const std::string prevRoman = buffer_;
        ic_->commitString(buffer_ + trailing);
        reset();
        if (trailing == " " && !prevRoman.empty() && !isAllDigits(prevRoman)) {
            showEmojiCandidates(prevRoman, toLowerAscii(prevRoman));
        }
    }
}

void AksharState::commitCandidate(size_t index, const std::string &trailing) {
    if (index < currentCandidates_.size()) {
        commitTextAndLearn(currentCandidates_[index], trailing);
    } else {
        if (ic_) {
            ic_->commitString(buffer_ + trailing);
        }
        reset();
    }
}

void AksharState::setCandidates(const std::vector<std::string> &googleCandidates,
                                bool preserveCursor,
                                const std::string &lockedFirst) {
    std::string prevSelectedText;
    if (preserveCursor) {
        auto oldList = ic_->inputPanel().candidateList();
        if (oldList && oldList->size() > 0) {
            int oldIdx = oldList->cursorIndex();
            if (oldIdx >= 0 && oldIdx < static_cast<int>(currentCandidates_.size())) {
                prevSelectedText = currentCandidates_[oldIdx];
            }
        }
    }

    currentCandidates_.clear();

    const int visibleCap = std::clamp(config_.maxSuggestionBoxSize, 0, 10);
    // Keep at least candidate #1 in memory when box size == 0 for silent Space/Enter commit (Option B).
    const size_t internalCap = static_cast<size_t>(visibleCap == 0 ? 1 : visibleCap);
    const PillarPrefs langPrefs = config_.forLang(currentLang_);
    const std::string queryWord = toLowerAscii(buffer_);
    const bool useRulesForWord = langPrefs.enableRules || (isAllDigits(queryWord) && langPrefs.enableIndicNumerals);

    std::vector<const char *> gPtrs;
    gPtrs.reserve(googleCandidates.size());
    for (const auto &g : googleCandidates) {
        gPtrs.push_back(g.c_str());
    }

    AksharRankedCandidates *ranked = akshar_rank_candidates_for_word(
        engine_->rawCore(),
        currentLang_.c_str(),
        queryWord.c_str(),
        langPrefs.enableRecents,
        langPrefs.enableDict,
        useRulesForWord,
        gPtrs.empty() ? nullptr : gPtrs.data(),
        gPtrs.size(),
        lockedFirst.empty() ? nullptr : lockedFirst.c_str(),
        static_cast<int>(internalCap));

    if (ranked) {
        for (size_t i = 0; i < ranked->count && currentCandidates_.size() < internalCap; ++i) {
            if (!ranked->items[i].text) continue;
            std::string candText = ranked->items[i].text;
            if (isDisallowedCandidate(candText, buffer_)) continue;
            currentCandidates_.push_back(std::move(candText));
        }
        akshar_free_ranked_candidates(ranked);
    }

    if (visibleCap == 0 || currentCandidates_.empty()) {
        ic_->inputPanel().setCandidateList(nullptr);
        ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
        return;
    }

    auto candList = std::make_unique<fcitx::CommonCandidateList>();
    candList->setLayoutHint(fcitx::CandidateLayoutHint::Vertical);
    candList->setPageSize(visibleCap);

    for (size_t i = 0; i < currentCandidates_.size(); ++i) {
        candList->append(std::make_unique<AksharCandidateWord>(this, currentCandidates_[i], "", makeCandidateLabel(i + 1)));
    }

    int targetCursor = 0;
    if (preserveCursor && !prevSelectedText.empty()) {
        auto it = std::find(currentCandidates_.begin(), currentCandidates_.end(), prevSelectedText);
        if (it != currentCandidates_.end()) {
            targetCursor = static_cast<int>(std::distance(currentCandidates_.begin(), it));
        }
    }
    candList->setGlobalCursorIndex(targetCursor);

    ic_->inputPanel().setCandidateList(std::move(candList));
    ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
}

struct AsyncContext {
    fcitx::TrackableObjectReference<fcitx::InputContext> icRef;
    AksharEngine *engine;
    std::shared_ptr<std::atomic<bool>> engineAlive;
    std::string word;
    std::string lang;
    uint64_t seq;
};

static void on_async_google_candidates(AksharCandidates *res, void *user_data) {
    // Take ownership immediately so ctx is always freed even if scheduling is skipped or dropped.
    std::shared_ptr<AsyncContext> ctx(static_cast<AsyncContext *>(user_data));
    std::vector<std::string> results = extractAndFreeCandidates(res);

    if (!ctx || !ctx->engineAlive || !ctx->engineAlive->load(std::memory_order_acquire)) {
        return;
    }

    ctx->engine->instance()->eventDispatcher().schedule([ctx, results = std::move(results)]() {
        if (!ctx->engineAlive->load(std::memory_order_acquire) || !ctx->icRef.isValid()) {
            return;
        }
        auto *ic = ctx->icRef.get();
        auto *state = ic ? ic->propertyFor(&ctx->engine->factory()) : nullptr;
        if (!state) {
            return;
        }
        if (state->config().forLang(ctx->lang).enableGoogle &&
            ctx->seq == state->requestSeq() &&
            ctx->word == state->buffer() &&
            ctx->lang == state->currentLang() &&
            !results.empty()) {
            const std::string lockedFirst = !state->currentCandidates().empty() ? state->currentCandidates()[0] : "";
            state->setCandidates(results, true, lockedFirst);
        }
    });
}

void AksharState::scheduleGoogleFetch(const std::string &queryWord, int fetchCount) {
    googleDebounceTimer_.reset();
    if (!config_.forLang(currentLang_).enableGoogle || !engine_ || !ic_) {
        return;
    }

    uint64_t seq = requestSeq_;
    std::string wordSnapshot = buffer_;
    std::string langSnapshot = currentLang_;
    uint64_t triggerUs = fcitx::now(CLOCK_MONOTONIC) + GOOGLE_DEBOUNCE_USEC;

    googleDebounceTimer_ = engine_->instance()->eventLoop().addTimeEvent(
        CLOCK_MONOTONIC,
        triggerUs,
        0,
        [this, wordSnapshot, langSnapshot, queryWord, seq, fetchCount](fcitx::EventSourceTime *, uint64_t) {
            if (!engine_ || !ic_ || !config_.forLang(langSnapshot).enableGoogle ||
                seq != requestSeq_ || wordSnapshot != buffer_) {
                return false;
            }
            auto *ctx = new AsyncContext{
                ic_->watch(),
                engine_,
                engine_->aliveFlag(),
                wordSnapshot,
                langSnapshot,
                seq,
            };
            akshar_fetch_google_api_async(
                engine_->rawCore(),
                langSnapshot.c_str(),
                queryWord.c_str(),
                fetchCount,
                on_async_google_candidates,
                ctx);
            return false;
        });
    if (googleDebounceTimer_) {
        googleDebounceTimer_->setOneShot();
    }
}

void AksharState::updateUI() {
    loadImeConfigIfChanged();

    if (buffer_.empty()) {
        reset();
        return;
    }

    fcitx::Text preedit(buffer_, fcitx::TextFormatFlag::Underline);
    ic_->inputPanel().setPreedit(preedit);
    ic_->updatePreedit();

    const int fetchCount = std::clamp(config_.maxSuggestionBoxSize, 1, 10);
    const std::string queryWord = toLowerAscii(buffer_);

    setCandidates({}, false);

    // Debounced async Google API fetch in background (Pillar 4)
    scheduleGoogleFetch(queryWord, fetchCount);
}

void AksharState::keyEvent(const fcitx::InputMethodEntry &entry, fcitx::KeyEvent &keyEvent) {
    if (keyEvent.isRelease()) {
        return;
    }

    loadImeConfigIfChanged();
    const auto &key = keyEvent.key();

    // Check plain Ctrl+G or unmodified F12 toggle shortcut
    const bool isCtrl = key.states().test(fcitx::KeyState::Ctrl);
    const bool isShift = key.states().test(fcitx::KeyState::Shift);
    const bool isAlt = key.states().test(fcitx::KeyState::Alt);
    const bool isSuper = key.states().test(fcitx::KeyState::Super);
    const bool plainCtrlG = isCtrl && !isShift && !isAlt && !isSuper &&
                            (key.sym() == FcitxKey_g || key.sym() == FcitxKey_G);
    const bool plainF12 = !isCtrl && !isShift && !isAlt && !isSuper && key.sym() == FcitxKey_F12;
    if (plainCtrlG || plainF12) {
        isEnabled_ = !isEnabled_;
        reset();
        if (engine_ && engine_->instance() && ic_) {
            engine_->instance()->showCustomInputMethodInformation(
                ic_, isEnabled_ ? "Akshar: ON" : "Akshar: OFF");
        }
        keyEvent.filterAndAccept();
        return;
    }

    if (!isEnabled_) {
        return;
    }

    if (key.isModifier()) {
        return;
    }

    bool hasCtrlAltSuper = key.states().test(fcitx::KeyState::Ctrl) ||
                           key.states().test(fcitx::KeyState::Alt) ||
                           key.states().test(fcitx::KeyState::Super);
    if (hasCtrlAltSuper) {
        if (!buffer_.empty()) {
            commitSelected("");
        } else if (emojiMode_) {
            clearEmojiCandidates();
            reset();
        }
        return;
    }

    // Option B post-space horizontal emoji bar controls
    if (emojiMode_ && buffer_.empty()) {
        if (key.check(FcitxKey_Left)) {
            auto candList = ic_->inputPanel().candidateList();
            if (candList && candList->size() > 0) {
                if (auto *movable = candList->toCursorMovable()) {
                    movable->prevCandidate();
                    ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
                    keyEvent.filterAndAccept();
                    return;
                }
            }
        }
        if (key.check(FcitxKey_Right)) {
            auto candList = ic_->inputPanel().candidateList();
            if (candList && candList->size() > 0) {
                if (auto *movable = candList->toCursorMovable()) {
                    movable->nextCandidate();
                    ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
                    keyEvent.filterAndAccept();
                    return;
                }
            }
        }
        if (!isShift &&
            (key.check(FcitxKey_space) || key.check(FcitxKey_Return) ||
             key.check(FcitxKey_KP_Enter) || key.check(FcitxKey_Tab))) {
            auto candList = ic_->inputPanel().candidateList();
            int idx = (candList && candList->size() > 0) ? candList->cursorIndex() : 0;
            if (idx < 0 || idx >= static_cast<int>(emojiCandidates_.size())) idx = 0;
            if (!emojiCandidates_.empty()) {
                std::string chosenEmoji = emojiCandidates_[idx];
                commitTextAndLearn(chosenEmoji, " ");
                keyEvent.filterAndAccept();
                return;
            }
        }
        if (key.check(FcitxKey_Escape)) {
            clearEmojiCandidates();
            reset();
            keyEvent.filterAndAccept();
            return;
        }
        // Any letter, digit, or other key dismisses the emoji bar and types normally.
        clearEmojiCandidates();
        reset();
    }

    // When buffer is empty
    if (buffer_.empty()) {
        if (isWordKey(key)) {
            currentLang_ = AksharEngine::getGoogleLangCode(entry.uniqueName(), entry.languageCode());
            buffer_ += getWordChar(key);
            requestSeq_++;
            updateUI();
            keyEvent.filterAndAccept();
            return;
        }
        const std::string entryLang = AksharEngine::getGoogleLangCode(entry.uniqueName(), entry.languageCode());
        if (config_.forLang(entryLang).enableIndicNumerals && isDigitKey(key)) {
            currentLang_ = entryLang;
            buffer_ += getDigitChar(key);
            requestSeq_++;
            updateUI();
            keyEvent.filterAndAccept();
            return;
        }
        return;
    }

    // When buffer is NOT empty
    bool isNumericBuffer = isAllDigits(buffer_);

    // If buffer is purely numeric and user types another digit, append to number buffer (capped cleanly)
    if (config_.forLang(currentLang_).enableIndicNumerals && isNumericBuffer && isDigitKey(key)) {
        if (buffer_.size() < MAX_BUFFER_LEN) {
            buffer_ += getDigitChar(key);
            requestSeq_++;
            updateUI();
        }
        keyEvent.filterAndAccept();
        return;
    }

    // 1. Backspace: delete last character
    if (key.check(FcitxKey_BackSpace)) {
        buffer_.pop_back();
        requestSeq_++;
        if (buffer_.empty()) {
            reset();
        } else {
            updateUI();
        }
        keyEvent.filterAndAccept();
        return;
    }

    // 2. Escape: dismiss suggestions and commit raw English buffer + trailing space (without storing in recents)
    if (key.check(FcitxKey_Escape)) {
        ic_->commitString(buffer_ + " ");
        reset();
        keyEvent.filterAndAccept();
        return;
    }

    // 3. Space: commit currently selected candidate (or #1) + space
    if (key.check(FcitxKey_space)) {
        commitSelected(" ");
        keyEvent.filterAndAccept();
        return;
    }

    // 4. Enter / KP_Enter: commit currently selected candidate + space (triggers emoji bar)
    if (key.check(FcitxKey_Return) || key.check(FcitxKey_KP_Enter)) {
        commitSelected(" ");
        keyEvent.filterAndAccept();
        return;
    }

    // 5. Number keys 1-9 and 0 (main row and numpad): select visible candidate directly + space
    const int visibleSelectionCount = std::min<int>(
        static_cast<int>(currentCandidates_.size()),
        std::min(10, config_.maxSuggestionBoxSize));
    if (!isNumericBuffer && visibleSelectionCount > 0) {
        int digitSel = key.digitSelection();
        if (digitSel >= 0 && digitSel < visibleSelectionCount) {
            commitCandidate(digitSel, " ");
            keyEvent.filterAndAccept();
            return;
        }
    }

    // 6. Arrow Down: navigate down suggestions
    if (key.check(FcitxKey_Down)) {
        auto candList = ic_->inputPanel().candidateList();
        if (candList && candList->size() > 0) {
            if (auto *movable = candList->toCursorMovable()) {
                movable->nextCandidate();
                ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
                keyEvent.filterAndAccept();
                return;
            }
        }
    }

    // 7. Arrow Up: navigate up suggestions
    if (key.check(FcitxKey_Up)) {
        auto candList = ic_->inputPanel().candidateList();
        if (candList && candList->size() > 0) {
            if (auto *movable = candList->toCursorMovable()) {
                movable->prevCandidate();
                ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
                keyEvent.filterAndAccept();
                return;
            }
        }
    }

    // 8. Word characters and explicit halant markers ('~', '\') (capped cleanly at MAX_BUFFER_LEN)
    if (isWordKey(key) || (!isNumericBuffer && isHalantMarkerKey(key))) {
        if (buffer_.size() < MAX_BUFFER_LEN) {
            buffer_ += getWordChar(key);
            requestSeq_++;
            updateUI();
        }
        keyEvent.filterAndAccept();
        return;
    }

    // 9. Other keys (punctuation, symbols, tab, etc.)
    commitSelected("");
}

} // namespace akshar
