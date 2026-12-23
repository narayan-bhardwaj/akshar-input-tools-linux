/**
 * Minimal strict UTF-8 JSON helpers used by CacheManager and HttpFetcher.
 * Avoids external JSON library dependencies while handling surrogate pairs,
 * rejecting embedded NULs, and strictly validating Google Input Tools payloads.
 */
#ifndef CORE_JSON_UTIL_H
#define CORE_JSON_UTIL_H

#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace akshar::json {

inline void appendUtf8(std::string &out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

inline std::string escapeString(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

inline std::string serializeStringArray(const std::vector<std::string> &items) {
    std::string out;
    out.push_back('[');
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out.push_back(',');
        out += escapeString(items[i]);
    }
    out.push_back(']');
    return out;
}

inline std::string serializeStringUintMap(const std::unordered_map<std::string, uint32_t> &items) {
    std::string out;
    out.push_back('{');
    bool first = true;
    for (const auto &kv : items) {
        if (!first) out.push_back(',');
        first = false;
        out += escapeString(kv.first);
        out.push_back(':');
        out += std::to_string(kv.second);
    }
    out.push_back('}');
    return out;
}

class Parser {
public:
    explicit Parser(const std::string &src) : src_(src), pos_(0) {}

    void skipWs() {
        while (pos_ < src_.size() &&
               (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\r' || src_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool consume(char ch) {
        skipWs();
        if (pos_ < src_.size() && src_[pos_] == ch) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool parseHex4(uint32_t &val) {
        if (pos_ + 4 > src_.size()) return false;
        val = 0;
        for (int i = 0; i < 4; ++i) {
            unsigned char c = static_cast<unsigned char>(src_[pos_ + i]);
            val <<= 4;
            if (c >= '0' && c <= '9') val |= (c - '0');
            else if (c >= 'a' && c <= 'f') val |= (10 + c - 'a');
            else if (c >= 'A' && c <= 'F') val |= (10 + c - 'A');
            else return false;
        }
        pos_ += 4;
        return true;
    }

    bool parseString(std::string &out) {
        skipWs();
        if (pos_ >= src_.size() || src_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            unsigned char c = static_cast<unsigned char>(src_[pos_++]);
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                char esc = src_[pos_++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parseHex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (pos_ + 2 <= src_.size() && src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                                pos_ += 2;
                                uint32_t low = 0;
                                if (!parseHex4(low) || low < 0xDC00 || low > 0xDFFF) return false;
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                            } else {
                                return false;
                            }
                        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                            return false;
                        }
                        if (cp == 0) return false; // reject embedded NUL (unsafe for C API strdup)
                        appendUtf8(out, cp);
                        break;
                    }
                    default:
                        return false;
                }
            } else if (c < 0x20) {
                return false;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        return false;
    }

    bool parseStringArray(std::vector<std::string> &out) {
        out.clear();
        if (!consume('[')) return false;
        skipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            std::string item;
            if (!parseString(item)) return false;
            out.push_back(std::move(item));
            skipWs();
            if (consume(',')) continue;
            if (consume(']')) return true;
            return false;
        }
        return false;
    }

    bool atEnd() {
        skipWs();
        return pos_ == src_.size();
    }

    size_t pos() const { return pos_; }
    const std::string &src() const { return src_; }
    void advance() {
        if (pos_ < src_.size()) ++pos_;
    }

private:
    const std::string &src_;
    size_t pos_;
};

inline bool parseStringArray(const std::string &src, std::vector<std::string> &out) {
    Parser p(src);
    return p.parseStringArray(out) && p.atEnd();
}

inline bool parseStringUintMap(const std::string &src, std::unordered_map<std::string, uint32_t> &out) {
    out.clear();
    Parser p(src);
    if (!p.consume('{')) return false;
    p.skipWs();
    if (p.pos() < p.src().size() && p.src()[p.pos()] == '}') {
        p.advance();
        return p.atEnd();
    }
    while (p.pos() < p.src().size()) {
        std::string key;
        if (!p.parseString(key) || !p.consume(':')) return false;
        p.skipWs();
        if (p.pos() >= p.src().size() || p.src()[p.pos()] < '0' || p.src()[p.pos()] > '9') return false;
        uint64_t val = 0;
        while (p.pos() < p.src().size() && p.src()[p.pos()] >= '0' && p.src()[p.pos()] <= '9') {
            uint64_t digit = static_cast<uint64_t>(p.src()[p.pos()] - '0');
            if (val <= (static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) - digit) / 10ULL) {
                val = val * 10ULL + digit;
            } else {
                val = std::numeric_limits<uint32_t>::max();
            }
            p.advance();
        }
        out[std::move(key)] = static_cast<uint32_t>(val);
        if (p.consume(',')) continue;
        if (p.consume('}')) return p.atEnd();
        return false;
    }
    return false;
}

// Strictly validates and skips one RFC 8259 JSON value iteratively (bounded nesting depth).
inline bool skipJsonValue(Parser &p) {
    constexpr size_t MAX_NESTING = 64;
    enum class State { EXPECT_VALUE, AFTER_VALUE };
    enum class FrameKind { ARRAY, OBJECT_VAL };

    auto consumeLiteral = [&](const char *lit) -> bool {
        const std::string &src = p.src();
        size_t pos = p.pos();
        for (size_t i = 0; lit[i] != '\0'; ++i) {
            if (pos + i >= src.size() || src[pos + i] != lit[i]) return false;
        }
        for (size_t i = 0; lit[i] != '\0'; ++i) p.advance();
        return true;
    };

    auto consumeNumber = [&]() -> bool {
        const std::string &src = p.src();
        if (p.pos() < src.size() && src[p.pos()] == '-') p.advance();
        if (p.pos() >= src.size()) return false;
        if (src[p.pos()] == '0') {
            p.advance();
        } else if (src[p.pos()] >= '1' && src[p.pos()] <= '9') {
            while (p.pos() < src.size() && src[p.pos()] >= '0' && src[p.pos()] <= '9') p.advance();
        } else {
            return false;
        }
        if (p.pos() < src.size() && src[p.pos()] == '.') {
            p.advance();
            if (p.pos() >= src.size() || src[p.pos()] < '0' || src[p.pos()] > '9') return false;
            while (p.pos() < src.size() && src[p.pos()] >= '0' && src[p.pos()] <= '9') p.advance();
        }
        if (p.pos() < src.size() && (src[p.pos()] == 'e' || src[p.pos()] == 'E')) {
            p.advance();
            if (p.pos() < src.size() && (src[p.pos()] == '+' || src[p.pos()] == '-')) p.advance();
            if (p.pos() >= src.size() || src[p.pos()] < '0' || src[p.pos()] > '9') return false;
            while (p.pos() < src.size() && src[p.pos()] >= '0' && src[p.pos()] <= '9') p.advance();
        }
        return true;
    };

    std::vector<FrameKind> stack;
    State state = State::EXPECT_VALUE;
    std::string dummy;

    while (true) {
        p.skipWs();
        if (state == State::EXPECT_VALUE) {
            if (p.pos() >= p.src().size()) return false;
            char c = p.src()[p.pos()];
            if (c == '[') {
                if (stack.size() >= MAX_NESTING) return false;
                p.advance();
                p.skipWs();
                if (p.pos() < p.src().size() && p.src()[p.pos()] == ']') {
                    p.advance();
                    state = State::AFTER_VALUE;
                } else {
                    stack.push_back(FrameKind::ARRAY);
                    state = State::EXPECT_VALUE;
                }
            } else if (c == '{') {
                if (stack.size() >= MAX_NESTING) return false;
                p.advance();
                p.skipWs();
                if (p.pos() < p.src().size() && p.src()[p.pos()] == '}') {
                    p.advance();
                    state = State::AFTER_VALUE;
                } else {
                    if (!p.parseString(dummy) || !p.consume(':')) return false;
                    stack.push_back(FrameKind::OBJECT_VAL);
                    state = State::EXPECT_VALUE;
                }
            } else if (c == '"') {
                if (!p.parseString(dummy)) return false;
                state = State::AFTER_VALUE;
            } else if (c == 't') {
                if (!consumeLiteral("true")) return false;
                state = State::AFTER_VALUE;
            } else if (c == 'f') {
                if (!consumeLiteral("false")) return false;
                state = State::AFTER_VALUE;
            } else if (c == 'n') {
                if (!consumeLiteral("null")) return false;
                state = State::AFTER_VALUE;
            } else if (c == '-' || (c >= '0' && c <= '9')) {
                if (!consumeNumber()) return false;
                state = State::AFTER_VALUE;
            } else {
                return false;
            }
        } else {
            if (stack.empty()) return true;
            FrameKind top = stack.back();
            if (top == FrameKind::ARRAY) {
                if (p.consume(',')) {
                    state = State::EXPECT_VALUE;
                } else if (p.consume(']')) {
                    stack.pop_back();
                    state = State::AFTER_VALUE;
                } else {
                    return false;
                }
            } else {
                if (p.consume(',')) {
                    if (!p.parseString(dummy) || !p.consume(':')) return false;
                    state = State::EXPECT_VALUE;
                } else if (p.consume('}')) {
                    stack.pop_back();
                    state = State::AFTER_VALUE;
                } else {
                    return false;
                }
            }
        }
    }
}

// Parses Google Input Tools JSON: ["SUCCESS", [[word, [cand1, cand2, ...], ...], ...]]
inline bool parseGoogleInputToolsResponse(const std::string &src, std::vector<std::string> &out) {
    out.clear();
    Parser p(src);
    if (!p.consume('[')) return false;
    std::string status;
    if (!p.parseString(status) || status != "SUCCESS") return false;
    if (!p.consume(',')) return false;
    if (!p.consume('[')) return false; // results array
    if (!p.consume('[')) return false; // first result tuple
    std::string echoedWord;
    if (!p.parseString(echoedWord)) return false;
    if (!p.consume(',')) return false;
    if (!p.parseStringArray(out)) return false;

    // Close remaining tuple elements, results array elements, and root array elements strictly.
    for (int level = 0; level < 3; ++level) {
        while (p.consume(',')) {
            if (!skipJsonValue(p)) return false;
        }
        if (!p.consume(']')) return false;
    }
    return p.atEnd();
}

} // namespace akshar::json

#endif // CORE_JSON_UTIL_H
