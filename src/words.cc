#include "internal.h"

#include <algorithm>
#include <string>
#include <vector>

namespace stt::internal {
namespace {

bool IsAsciiSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

std::string Trim(const std::string& s) {
    std::size_t begin = 0;
    while (begin < s.size() && IsAsciiSpace(s[begin])) {
        ++begin;
    }
    std::size_t end = s.size();
    while (end > begin && IsAsciiSpace(s[end - 1])) {
        --end;
    }
    return s.substr(begin, end - begin);
}

bool IsBracketedNote(const std::string& s) {
    return s.size() >= 2 && ((s.front() == '[' && s.back() == ']') || (s.front() == '(' && s.back() == ')'));
}

}  // namespace

// Whether the text has a letter or digit in any script: an ASCII one, or a multi-byte
// character outside general punctuation (curly quotes, dashes, the ellipsis).
bool HasLetterOrDigit(const std::string& s) {
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
            return true;
        }
        if (c < 0x80) {
            continue;
        }
        if (c == 0xE2 && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0x80) {
            i += 2;  // U+2000 to U+203F
            continue;
        }
        return true;
    }
    return false;
}

std::vector<Word> MergeTokens(const std::vector<Token>& tokens) {
    std::vector<Word> words;
    bool open = false;
    for (const Token& token : tokens) {
        if (token.text.empty()) {
            continue;
        }
        const bool starts_word = IsAsciiSpace(token.text.front());
        if (!open || starts_word) {
            words.push_back(Word{token.text, token.start, token.end});
            open = true;
        } else {
            words.back().text += token.text;
            words.back().end = std::max(words.back().end, token.end);
        }
    }
    std::vector<Word> out;
    for (Word& word : words) {
        word.text = Trim(word.text);
        std::replace(word.text.begin(), word.text.end(), '\n', ' ');
        if (word.text.empty() || !HasLetterOrDigit(word.text) || IsBracketedNote(word.text)) {
            // Punctuation on its own (a dash, say) belongs to no word; keep its time with the
            // word before it so that word's end is not cut short.
            if (!out.empty() && !word.text.empty() && !IsBracketedNote(word.text)) {
                out.back().end = std::max(out.back().end, word.start);
            }
            continue;
        }
        out.push_back(std::move(word));
    }
    return out;
}

void RepairTimes(std::vector<Word>* words, double duration) {
    constexpr double kSmallOverlap = 0.3;
    double previous_end = 0.0;
    for (std::size_t i = 0; i < words->size(); ++i) {
        Word& word = (*words)[i];
        word.start = std::clamp(word.start, 0.0, duration);
        word.end = std::clamp(word.end, 0.0, duration);
        if (i > 0 && word.start < previous_end) {
            Word& before = (*words)[i - 1];
            const double overlap = previous_end - word.start;
            if (overlap <= kSmallOverlap) {
                // Quantization noise: both sides meet in the middle.
                const double joint = std::max(before.start, (previous_end + word.start) / 2.0);
                before.end = joint;
                word.start = joint;
            } else {
                word.start = previous_end;
            }
        }
        if (word.end < word.start) {
            word.end = word.start;
        }
        previous_end = word.end;
    }
}

}  // namespace stt::internal
