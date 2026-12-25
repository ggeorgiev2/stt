// The transcript check: every word a clip was meant to say must be matched by what a recognizer
// heard.
//
// The rules are general ones. There is no lexicon, no phoneme markup and no built-in list of
// mishearings: those belong to the caller.
#include "internal.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

namespace stt {
namespace internal {
namespace {

constexpr std::size_t kLong = 6;  // an ordinary word this long may be one letter edit away

bool IsDigit(char c) {
    return c >= '0' && c <= '9';
}
bool IsLower(char c) {
    return c >= 'a' && c <= 'z';
}
bool IsAlpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
bool IsAlnum(char c) {
    return IsAlpha(c) || IsDigit(c);
}
bool AllDigits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), IsDigit);
}
bool HasDigit(std::string_view s) {
    return std::any_of(s.begin(), s.end(), IsDigit);
}
bool EndsWith(std::string_view s, std::string_view tail) {
    return s.size() >= tail.size() && s.substr(s.size() - tail.size()) == tail;
}
bool StartsWith(std::string_view s, std::string_view head) {
    return s.size() >= head.size() && s.substr(0, head.size()) == head;
}

std::string ReplaceAll(std::string s, std::string_view from, std::string_view to) {
    for (std::size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) {
        s.replace(at, from.size(), to);
    }
    return s;
}

std::string LowerAlnum(std::string_view s) {
    std::string out;
    for (char c : s) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else if (IsLower(c) || IsDigit(c)) {
            out.push_back(c);
        }
    }
    return out;
}

// --- UTF-8: enough to tell a letter from punctuation at a word's edges ---

struct CodePoint {
    char32_t value = 0;
    std::size_t begin = 0;  // byte offsets
    std::size_t end = 0;
};

std::vector<CodePoint> Decode(std::string_view s) {
    std::vector<CodePoint> out;
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        std::size_t n = 1;
        char32_t value = c;
        if (c >= 0xF0 && i + 3 < s.size()) {
            n = 4;
            value = c & 0x07;
        } else if (c >= 0xE0 && i + 2 < s.size()) {
            n = 3;
            value = c & 0x0F;
        } else if (c >= 0xC0 && i + 1 < s.size()) {
            n = 2;
            value = c & 0x1F;
        }
        for (std::size_t k = 1; k < n; ++k) {
            value = (value << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        out.push_back({value, i, i + n});
        i += n;
    }
    return out;
}

// What Python's \w accepts, near enough: letters, digits and underscore in any script.
bool IsWordChar(char32_t c) {
    if (c < 0x80) {
        return IsAlnum(static_cast<char>(c)) || c == '_';
    }
    if (c >= 0xA0 && c <= 0xBF) {
        return c == 0xAA || c == 0xB2 || c == 0xB3 || c == 0xB5 || c == 0xB9 || c == 0xBA || c == 0xBC ||
               c == 0xBD || c == 0xBE;
    }
    if (c < 0xA0 || c == 0xD7 || c == 0xF7) {
        return false;
    }
    if ((c >= 0x2000 && c <= 0x206F) || (c >= 0x2190 && c <= 0x2BFF) || (c >= 0x3000 && c <= 0x303F) ||
        (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF01 && c <= 0xFF0F) || (c >= 0xFF1A && c <= 0xFF20) ||
        (c >= 0xFF3B && c <= 0xFF40) || (c >= 0xFF5B && c <= 0xFF65)) {
        return false;
    }
    return true;
}

bool IsSpace(char32_t c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v' || c == 0xA0 ||
           c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F ||
           c == 0x205F || c == 0x3000;
}

// The word without the punctuation at its edges.
std::string StripEdges(std::string_view word) {
    const std::vector<CodePoint> cps = Decode(word);
    std::size_t first = 0;
    while (first < cps.size() && !IsWordChar(cps[first].value)) {
        ++first;
    }
    std::size_t last = cps.size();
    while (last > first && !IsWordChar(cps[last - 1].value)) {
        --last;
    }
    if (first >= last) {
        return {};
    }
    return std::string(word.substr(cps[first].begin, cps[last - 1].end - cps[first].begin));
}

std::string StraightApostrophes(std::string_view word) {
    return ReplaceAll(std::string(word), "\xE2\x80\x99", "'");
}

bool IsUpperStart(std::string_view word) {
    if (word.empty()) {
        return false;
    }
    const auto c = static_cast<unsigned char>(word[0]);
    if (c >= 'A' && c <= 'Z') {
        return true;
    }
    // Latin-1 capitals, U+00C0 to U+00DE except the multiplication sign.
    return c == 0xC3 && word.size() > 1 && static_cast<unsigned char>(word[1]) >= 0x80 &&
           static_cast<unsigned char>(word[1]) <= 0x9E && static_cast<unsigned char>(word[1]) != 0x97;
}

std::string ClockKey(long h, long m) {
    std::string out = NumberWords(h);
    if (m == 0) {
        out += "oclock";
    } else {
        out += (m < 10 ? "oh" : "") + NumberWords(m);
    }
    return out;
}

// "h.mm" or "h:mm" with h <= 23 and mm <= 59, the whole string.
bool ParseClock(std::string_view w, long* h, long* m) {
    const std::size_t sep = w.find_first_of(".:");
    if (sep == std::string_view::npos || sep < 1 || sep > 2 || w.size() != sep + 3) {
        return false;
    }
    const std::string_view hour = w.substr(0, sep);
    const std::string_view minute = w.substr(sep + 1);
    if (!AllDigits(hour) || !AllDigits(minute)) {
        return false;
    }
    *h = std::stol(std::string(hour));
    *m = std::stol(std::string(minute));
    return *h <= 23 && *m <= 59;
}

// Removes the commas that group thousands: "27,559" -> "27559".
std::string DropThousandsCommas(std::string_view w) {
    std::string out;
    for (std::size_t i = 0; i < w.size(); ++i) {
        if (w[i] == ',' && i > 0 && IsDigit(w[i - 1]) && i + 3 < w.size() + 0 && IsDigit(w[i + 1]) &&
            IsDigit(w[i + 2]) && IsDigit(w[i + 3])) {
            continue;
        }
        out.push_back(w[i]);
    }
    return out;
}

std::vector<std::string> Split(std::string_view s, char sep) {
    std::vector<std::string> out;
    std::size_t begin = 0;
    for (;;) {
        const std::size_t at = s.find(sep, begin);
        if (at == std::string_view::npos) {
            out.emplace_back(s.substr(begin));
            return out;
        }
        out.emplace_back(s.substr(begin, at - begin));
        begin = at + 1;
    }
}

void AddUnique(std::vector<std::string>* out, std::string value) {
    if (std::find(out->begin(), out->end(), value) == out->end()) {
        out->push_back(std::move(value));
    }
}

// The keys of the digits of consecutive heard numbers, one by one ("27,559" as two, seven, five,
// five, nine); empty when any of them is not a whole number.
std::vector<std::string> HeardDigits(const std::vector<std::string>& heard, std::size_t from, std::size_t to) {
    std::vector<std::string> out;
    for (std::size_t i = from; i < to; ++i) {
        const std::string digits = ReplaceAll(StripEdges(heard[i]), ",", "");
        if (!AllDigits(digits)) {
            return {};
        }
        for (char d : digits) {
            out.push_back(Key(std::string(1, d)));
        }
    }
    return out;
}

// A name's consonants in order, doubles collapsed: "Noor" and "Nora" are both "nr".
std::string Skeleton(std::string_view word) {
    std::string out;
    for (char c : word) {
        if (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y') {
            continue;
        }
        if (out.empty() || out.back() != c) {
            out.push_back(c);
        }
    }
    return out;
}

bool Intersect(const std::set<std::string>& a, const std::set<std::string>& b) {
    for (const std::string& x : a) {
        if (b.count(x) != 0) {
            return true;
        }
    }
    return false;
}

bool Intersect(const std::unordered_set<std::string>& a, const std::set<std::string>& b) {
    for (const std::string& x : b) {
        if (a.count(x) != 0) {
            return true;
        }
    }
    return false;
}

// Whether the word before a capitalized word ends a sentence. A title or a single initial
// ("Annette M. Kass") ends in a full stop but ends no sentence.
bool EndsSentence(std::string_view previous) {
    if (previous.empty()) {
        return false;
    }
    const char last = previous.back();
    if (last != '.' && last != '!' && last != '?') {
        return false;
    }
    if (last != '.') {
        return true;
    }
    const std::string_view body = previous.substr(0, previous.size() - 1);
    for (std::string_view title : {"Dr", "Mr", "Mrs", "Ms", "St", "No"}) {
        if (EndsWith(body, title)) {
            const std::string_view before = body.substr(0, body.size() - title.size());
            if (before.empty() || !(IsAlnum(before.back()) || before.back() == '_' ||
                                    static_cast<unsigned char>(before.back()) >= 0x80)) {
                return false;
            }
        }
    }
    if (!body.empty() && body.back() >= 'A' && body.back() <= 'Z') {
        const std::string_view before = body.substr(0, body.size() - 1);
        if (before.empty() || !(IsAlnum(before.back()) || before.back() == '_' || before.back() == '.' ||
                                static_cast<unsigned char>(before.back()) >= 0x80)) {
            return false;
        }
    }
    return true;
}

// The heard text with figures written the way they are spoken: "$800" as "800 dollars",
// "4.34%" as "4.34 percent", "14 June" as "the 14th of June".
std::string RespellHeardFigures(std::string_view heard) {
    static const char* const kMonths[] = {"January", "February", "March",     "April",   "May",      "June",
                                          "July",    "August",   "September", "October", "November", "December"};
    std::string out;
    const std::string s(heard);
    for (std::size_t i = 0; i < s.size();) {
        // $<digits and commas>[.<digits>][ <scale>]: "$800" is "800 dollars", and the unit follows
        // the scale: "$500 billion" is "500 billion dollars", "$1.63 million" "1.63 million dollars".
        if (s[i] == '$' && i + 1 < s.size() && IsDigit(s[i + 1])) {
            std::size_t j = i + 1;
            while (j < s.size() && (IsDigit(s[j]) || s[j] == ',')) {
                ++j;
            }
            if (j + 1 < s.size() && s[j] == '.' && IsDigit(s[j + 1])) {
                ++j;
                while (j < s.size() && IsDigit(s[j])) {
                    ++j;
                }
            }
            if (j < s.size() && s[j] == ' ') {
                for (const std::string_view scale : {"hundred", "thousand", "million", "billion", "trillion"}) {
                    if (s.compare(j + 1, scale.size(), scale) == 0) {
                        j += 1 + scale.size();
                        break;
                    }
                }
            }
            out += s.substr(i + 1, j - i - 1) + " dollars";
            i = j;
            continue;
        }
        if (IsDigit(s[i]) && (i == 0 || !IsDigit(s[i - 1]))) {
            std::size_t j = i;
            while (j < s.size() && (IsDigit(s[j]) || s[j] == '.' || s[j] == ',')) {
                ++j;
            }
            // <number>% or <number> %
            std::size_t k = j;
            if (k < s.size() && (s[k] == ' ' || s[k] == '\t')) {
                ++k;
            }
            if (k < s.size() && s[k] == '%') {
                out += s.substr(i, j - i) + " percent";
                i = k + 1;
                continue;
            }
            // <1 or 2 digits> <Month>, at word boundaries
            std::size_t d = i;
            while (d < s.size() && IsDigit(s[d])) {
                ++d;
            }
            const bool boundary_before = i == 0 || !(IsAlnum(s[i - 1]) || s[i - 1] == '_');
            if (boundary_before && d - i <= 2 && d < s.size() && s[d] == ' ') {
                bool respelled = false;
                for (const char* month : kMonths) {
                    const std::string_view name(month);
                    if (s.compare(d + 1, name.size(), name) == 0) {
                        const std::size_t after = d + 1 + name.size();
                        if (after == s.size() || !(IsAlnum(s[after]) || s[after] == '_')) {
                            out += "the " + s.substr(i, d - i) + "th of " + std::string(name);
                            i = after;
                            respelled = true;
                        }
                        break;
                    }
                }
                if (respelled) {
                    continue;
                }
            }
            out += s.substr(i, j - i);
            i = j;
            continue;
        }
        out.push_back(s[i]);
        ++i;
    }
    return out;
}

// Hyphens become spaces and a digit is parted from a letter beside it: the recognizer joins
// words its own way ("U-ally", "2.40am"), and the split rule joins them again where the meant
// text has one word.
std::string SplitHeardJoins(std::string_view heard) {
    std::string out;
    for (std::size_t i = 0; i < heard.size(); ++i) {
        const char c = heard[i];
        if (c == '-') {
            out.push_back(' ');
            continue;
        }
        if (i > 0 && ((IsDigit(heard[i - 1]) && IsAlpha(c)) || (IsAlpha(heard[i - 1]) && IsDigit(c)))) {
            out.push_back(' ');
        }
        out.push_back(c);
    }
    return out;
}

// How an address reads aloud. "example.com" is "exampledotcom", ".com" is "dotcom"; empty
// when the word has no full stop before a letter.
std::string DotForm(std::string_view word) {
    std::string out;
    bool any = false;
    for (std::size_t i = 0; i < word.size(); ++i) {
        if (word[i] == '.' && i + 1 < word.size() && IsAlpha(word[i + 1])) {
            out += "dot";
            any = true;
        } else if (IsAlnum(word[i])) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(word[i]))));
        }
    }
    return any ? out : std::string();
}

const std::unordered_set<std::string>& NoForms() {
    static const std::unordered_set<std::string> empty;
    return empty;
}

const std::unordered_set<std::string>& HeardAs(const Mishearings& mishearings, const std::string& said) {
    const auto it = mishearings.words.find(said);
    return it == mishearings.words.end() ? NoForms() : it->second;
}

// Sound() is called for the same keys many times in one alignment.
class SoundCache {
   public:
    const std::set<std::string>& Of(const std::string& key) {
        auto it = cache_.find(key);
        if (it == cache_.end()) {
            it = cache_.emplace(key, Sound(key)).first;
        }
        return it->second;
    }

   private:
    std::unordered_map<std::string, std::set<std::string>> cache_;
};

bool CloseCached(const std::string& heard, const std::string& said, bool name, SoundCache* sounds);

bool IsName(const std::vector<std::string>& target, std::size_t index, const Mishearings& mishearings) {
    const std::string& word = target[index];
    // A word given a pronunciation is a name, or a word the speech engine needed help with.
    if (mishearings.sounds.count(Key(word)) != 0) {
        return true;
    }
    if (!IsUpperStart(word)) {
        return false;
    }
    return index == 0 || !EndsSentence(target[index - 1]);
}

}  // namespace

std::string Key(std::string_view word) {
    std::string w = StripEdges(StraightApostrophes(word));
    if (EndsWith(w, "'s")) {
        w.resize(w.size() - 2);
    }
    if (w.find('-') != std::string::npos && HasDigit(w)) {
        // "33-year" or "7-B": each part keyed as the recognizer's split parts are ("33 year").
        std::string out;
        for (const std::string& part : Split(w, '-')) {
            out += Key(part);
        }
        return out;
    }
    w = DropThousandsCommas(w);
    long h = 0;
    long m = 0;
    if (ParseClock(w, &h, &m)) {
        w = ClockKey(h, m);
    }
    if (w == "1/2" || w == "\xC2\xBD") {
        w = "half";
    }
    // A whole number of up to nine digits, or an ordinal written with digits.
    {
        std::size_t digits = 0;
        while (digits < w.size() && IsDigit(w[digits])) {
            ++digits;
        }
        const std::string_view tail = std::string_view(w).substr(digits);
        const bool ordinal = tail == "st" || tail == "nd" || tail == "rd" || tail == "th";
        if (digits >= 1 && digits <= 9 && (tail.empty() || ordinal)) {
            const long n = std::stol(w.substr(0, digits));
            if (ordinal) {
                w = Ordinal(n);
            } else if (digits == 4 && n >= 1000 && n < 2100) {
                w = Year(n);
            } else {
                w = NumberWords(n);
            }
        }
    }
    return LowerAlnum(w);
}

std::vector<std::string> HeardKeys(std::string_view word) {
    std::vector<std::string> out;
    out.push_back(Key(word));
    const std::string w = StripEdges(word);
    // "007" for "double-oh seven" or "oh oh seven".
    {
        std::size_t zeros = 0;
        while (zeros < w.size() && w[zeros] == '0') {
            ++zeros;
        }
        const std::string_view rest = std::string_view(w).substr(zeros);
        if (zeros >= 1 && (rest.size() == 1 || rest.size() == 2) && AllDigits(rest) && rest[0] != '0') {
            const std::string spoken = LowerAlnum(NumberWords(std::stol(std::string(rest))));
            std::string oh;
            std::string zero;
            for (std::size_t i = 0; i < zeros; ++i) {
                oh += "oh";
                zero += "zero";
            }
            AddUnique(&out, oh + spoken);
            AddUnique(&out, zero + spoken);
            if (zeros == 2) {
                AddUnique(&out, "doubleoh" + spoken);
            }
        }
    }
    // A number may stand for its ordinal: "11" for "eleventh".
    {
        const std::string plain = ReplaceAll(w, ",", "");
        if (AllDigits(plain) && plain.size() <= 9) {
            AddUnique(&out, LowerAlnum(Ordinal(std::stol(plain))));
            // Four digits from 1000 to 2099 are keyed as a year ("fifteen hundred"), and
            // may as well be a count ("one thousand five hundred"), with or without a comma.
            if (plain.size() == 4) {
                AddUnique(&out, LowerAlnum(NumberWords(std::stol(plain))));
            }
        }
    }
    // A number may stand for a clock time: "110" or "1.1" for "one ten", "4.3" for "four
    // thirty", "1245" for "twelve forty-five". A run of digits is tried at every split.
    {
        const std::string digits = ReplaceAll(ReplaceAll(w, ".", ""), ":", "");
        const std::size_t sep = w.find_first_of(".:");
        const bool dotted = sep != std::string::npos && sep >= 1 && sep <= 2 && w.size() - sep - 1 >= 1 &&
                            w.size() - sep - 1 <= 2 && w.find_first_of(".:", sep + 1) == std::string::npos;
        const bool shaped = dotted || (sep == std::string::npos);
        if (shaped && AllDigits(digits) && digits.size() >= 2 && digits.size() <= 4) {
            std::vector<std::pair<std::string, std::string>> splits;
            if (dotted) {
                splits.emplace_back(w.substr(0, sep), w.substr(sep + 1));
            } else {
                splits.emplace_back(digits.substr(0, 1), digits.substr(1));
                splits.emplace_back(digits.substr(0, 2), digits.substr(2));
            }
            for (const auto& [hour, minute] : splits) {
                if (hour.empty() || minute.empty()) {
                    continue;
                }
                const long h = std::stol(hour);
                const long m = std::stol(minute) * (minute.size() == 1 ? 10 : 1);
                if (h <= 23 && m <= 59) {
                    AddUnique(&out, LowerAlnum(ClockKey(h, m)));
                }
            }
        }
    }
    // A suffix the recognizer abbreviates: "Jr." for "Junior".
    if (out[0] == "jr") {
        AddUnique(&out, "junior");
    } else if (out[0] == "sr") {
        AddUnique(&out, "senior");
    }
    return out;
}

int Edits(std::string_view a, std::string_view b) {
    std::vector<int> previous(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) {
        previous[j] = static_cast<int>(j);
    }
    for (std::size_t i = 1; i <= a.size(); ++i) {
        std::vector<int> current(b.size() + 1);
        current[0] = static_cast<int>(i);
        for (std::size_t j = 1; j <= b.size(); ++j) {
            current[j] = std::min({previous[j] + 1, current[j - 1] + 1, previous[j - 1] + (a[i - 1] != b[j - 1] ? 1 : 0)});
        }
        previous = std::move(current);
    }
    return previous[b.size()];
}

std::string American(std::string k) {
    const auto word_chars_before = [](std::size_t at, std::size_t n) { return at >= n; };
    // "centre" as "center", "centres" as "centers", "centred" as "centered": after b, g, t or v
    // with two letters before it.
    for (const char* tail : {"res", "red", "re"}) {
        const std::string_view t(tail);
        if (EndsWith(k, t)) {
            const std::size_t at = k.size() - t.size();
            if (at >= 3 && (k[at - 1] == 'b' || k[at - 1] == 'g' || k[at - 1] == 't' || k[at - 1] == 'v')) {
                k = k.substr(0, at) + "er" + (t == "res" ? "s" : t == "red" ? "ed" : "");
            }
            break;
        }
    }
    // "colour" as "color": "our" with three letters before it, at the end or before an ending.
    {
        std::string out;
        for (std::size_t i = 0; i < k.size();) {
            if (k.compare(i, 3, "our") == 0 && word_chars_before(i, 3)) {
                const std::string_view rest = std::string_view(k).substr(i + 3);
                if (rest.empty() || rest == "s" || rest == "ed" || rest == "ing" || StartsWith(rest, "ite") ||
                    StartsWith(rest, "able") || StartsWith(rest, "ful") || StartsWith(rest, "less")) {
                    out += "or";
                    i += 3;
                    continue;
                }
            }
            out.push_back(k[i]);
            ++i;
        }
        k = out;
    }
    // "organise" as "organize".
    {
        std::string out;
        for (std::size_t i = 0; i < k.size();) {
            if (k.compare(i, 2, "is") == 0 && word_chars_before(i, 3)) {
                const std::string_view rest = std::string_view(k).substr(i + 2);
                if (rest == "e" || rest == "es" || rest == "ed" || rest == "ing" || StartsWith(rest, "ation")) {
                    out += "iz";
                    i += 2;
                    continue;
                }
            }
            out.push_back(k[i]);
            ++i;
        }
        k = out;
    }
    const auto respell_end = [&k](std::string_view british, std::string_view american_stem,
                                  std::initializer_list<const char*> endings, std::string_view before) {
        for (const char* ending : endings) {
            const std::string tail = std::string(british) + ending;
            if (!EndsWith(k, tail)) {
                continue;
            }
            const std::size_t at = k.size() - tail.size();
            const std::size_t need = before.empty() ? 3 : 4;
            if (at < need) {
                return;
            }
            if (!before.empty() && before.find(k[at - 1]) == std::string_view::npos) {
                return;
            }
            k = k.substr(0, at) + std::string(american_stem) + ending;
            return;
        }
    };
    respell_end("yse", "yze", {"s", "d", ""}, "");   // "analyse" as "analyze"
    respell_end("ogue", "og", {"s", ""}, "");        // "catalogue" as "catalog"
    respell_end("ence", "ense", {"s", ""}, "cf");    // "defence" as "defense"
    return k;
}

std::set<std::string> Sound(std::string_view key) {
    std::set<std::string> out;
    const auto codes = DoubleMetaphone(key);
    for (const std::string& code : {codes.first, codes.second}) {
        std::string collapsed;
        for (char c : code) {
            if (collapsed.empty() || collapsed.back() != c) {
                collapsed.push_back(c);
            }
        }
        if (collapsed.size() >= 2) {
            out.insert(collapsed);
        }
    }
    return out;
}

namespace {

// Rules 3 and 4: close enough to count as the word. A name may also sound alike: the recognizer
// writes a name, or a respelling, its own way ("Tolima" for "Toh-lee-meh").
bool CloseCached(const std::string& heard, const std::string& said, bool name, SoundCache* sounds) {
    if (heard != said && American(heard) == American(said)) {
        return true;
    }
    if (name) {
        if (said.size() >= 3 && Skeleton(heard) == Skeleton(said) && !heard.empty() && heard[0] == said[0]) {
            return true;
        }
        if (said.size() >= 4 && Intersect(sounds->Of(heard), sounds->Of(said))) {
            return true;
        }
        return Edits(heard, said) <= std::max<int>(2, static_cast<int>(said.size() / 2));
    }
    if (said.size() >= kLong && Edits(heard, said) <= 1) {
        return true;
    }
    const std::string& shorter = heard.size() <= said.size() ? heard : said;
    const std::string& longer = heard.size() <= said.size() ? said : heard;
    if (EndsWith(shorter, "y") && longer == shorter.substr(0, shorter.size() - 1) + "ies") {
        return true;
    }
    if (shorter.size() < 3 || !StartsWith(longer, shorter)) {
        return false;
    }
    const std::string rest = longer.substr(shorter.size());
    if (rest == "s" || rest == "es" || rest == "d" || rest == "ed" || rest == "ing") {
        return true;
    }
    // A doubled final consonant before the ending: "plan" for "planned", "stop" for "stopping".
    return !rest.empty() && rest[0] == shorter.back() && (rest.substr(1) == "ed" || rest.substr(1) == "ing");
}

}  // namespace

bool Close(std::string_view heard, std::string_view said, bool name) {
    SoundCache sounds;
    return CloseCached(std::string(heard), std::string(said), name, &sounds);
}

Alignment Align(std::string_view meant, std::string_view heard_text, const Mishearings& mishearings) {
    Alignment out;
    out.meant = CheckWords(meant);
    const std::vector<std::string>& target = out.meant;
    std::vector<std::string> tk;
    for (const std::string& w : target) {
        tk.push_back(Key(w));
    }
    out.heard = CheckWords(SplitHeardJoins(RespellHeardFigures(heard_text)));
    const std::vector<std::string>& heard = out.heard;
    std::vector<std::string> hk;
    std::vector<std::vector<std::string>> alts;
    std::vector<std::string> dots;
    for (const std::string& w : heard) {
        hk.push_back(Key(w));
        alts.push_back(HeardKeys(w));
        dots.push_back(DotForm(w));
    }
    const std::size_t n = tk.size();
    const std::size_t m = hk.size();
    SoundCache sounds;

    std::vector<bool> names(n);
    for (std::size_t i = 0; i < n; ++i) {
        names[i] = IsName(target, i, mishearings);
    }
    const auto join = [&tk](std::size_t from, std::size_t to) {
        std::string s;
        for (std::size_t k = from; k < to; ++k) {
            s += tk[k];
        }
        return s;
    };
    const auto contains = [](const std::vector<std::string>& list, const std::string& value) {
        return std::find(list.begin(), list.end(), value) != list.end();
    };

    enum class Kind { kNone, kMissed, kExtra, kMatch, kWrong };
    struct Step {
        std::size_t i = 0;
        std::size_t j = 0;
        Kind kind = Kind::kNone;
    };
    constexpr int kInf = std::numeric_limits<int>::max() / 2;
    // cost[i][j]: fewest unmatched meant words aligning meant[:i] with heard[:j]. Extra heard
    // words cost nothing: the recognizer may hear a breath or repeat a word; the meant text is
    // the bar.
    std::vector<std::vector<int>> cost(n + 1, std::vector<int>(m + 1, kInf));
    std::vector<std::vector<Step>> back(n + 1, std::vector<Step>(m + 1));
    for (std::size_t j = 0; j <= m; ++j) {
        cost[0][j] = 0;
    }
    for (std::size_t i = 1; i <= n; ++i) {
        const std::string& said = tk[i - 1];
        const bool name = names[i - 1];
        const std::unordered_set<std::string>& heard_as = HeardAs(mishearings, said);
        const auto said_as_it = mishearings.sounds.find(said);
        for (std::size_t j = 0; j <= m; ++j) {
            int best = cost[i - 1][j] + 1;
            Step step{i - 1, j, Kind::kMissed};
            // The first of several equal options wins, as in the order below.
            const auto offer = [&best, &step](int c, std::size_t pi, std::size_t pj, Kind kind) {
                if (c < best) {
                    best = c;
                    step = Step{pi, pj, kind};
                }
            };
            if (j >= 1) {
                offer(cost[i][j - 1], i, j - 1, Kind::kExtra);
                const std::string& one = hk[j - 1];
                if (contains(alts[j - 1], said) || heard_as.count(one) != 0 || CloseCached(one, said, name, &sounds) ||
                    (said_as_it != mishearings.sounds.end() && Intersect(said_as_it->second, sounds.Of(one)))) {
                    offer(cost[i - 1][j - 1], i - 1, j - 1, Kind::kMatch);
                } else {
                    offer(cost[i - 1][j - 1] + 1, i - 1, j - 1, Kind::kWrong);
                }
            }
            // Two or three heard words that join to the meant word ("Roy Lot" for "Roylott").
            if (j >= 2) {
                const std::string two = hk[j - 2] + hk[j - 1];
                if (two == said || heard_as.count(hk[j - 2] + " " + hk[j - 1]) != 0 ||
                    CloseCached(two, said, name, &sounds)) {
                    offer(cost[i - 1][j - 2], i - 1, j - 2, Kind::kMatch);
                }
            }
            if (j >= 3) {
                const std::string three = hk[j - 3] + hk[j - 2] + hk[j - 1];
                if (three == said || CloseCached(three, said, name, &sounds)) {
                    offer(cost[i - 1][j - 3], i - 1, j - 3, Kind::kMatch);
                }
            }
            // Two heard words for two meant words with the boundary moved ("Booking Quiry" for
            // "book inquiry"). Both words differ from their targets (else it is one wrong
            // word), over ten letters or more.
            if (i >= 2 && j >= 2 && hk[j - 2] != tk[i - 2] && hk[j - 1] != said &&
                (tk[i - 2] + said).size() >= 10 &&
                CloseCached(hk[j - 2] + hk[j - 1], tk[i - 2] + said, false, &sounds)) {
                offer(cost[i - 2][j - 2], i - 2, j - 2, Kind::kMatch);
            }
            // Letters read one by one, heard as one word ("B X Q F" as "BXQF").
            for (std::size_t run = 3; run <= std::min<std::size_t>(i, 8); ++run) {
                bool letters = true;
                for (std::size_t k = i - run; k < i; ++k) {
                    letters = letters && tk[k].size() == 1 && IsLower(tk[k][0]);
                }
                if (!letters) {
                    break;
                }
                if (j >= 1 && join(i - run, i) == hk[j - 1]) {
                    offer(cost[i - run][j - 1], i - run, j - 1, Kind::kMatch);
                }
            }
            // A number spelled over several words, heard as one figure ("seven hundred and forty
            // thousand" as "740,000").
            // By any reading of the figure, so "1,500" is also "one thousand five hundred".
            if (j >= 1 && HasDigit(heard[j - 1])) {
                for (std::size_t run = 3; run <= std::min<std::size_t>(i, 12); ++run) {
                    const std::string joined = join(i - run, i);
                    if (std::find(alts[j - 1].begin(), alts[j - 1].end(), joined) != alts[j - 1].end()) {
                        offer(cost[i - run][j - 1], i - run, j - 1, Kind::kMatch);
                        break;
                    }
                }
            }
            // Digits read one by one, heard as one number ("two seven five five nine" as
            // "27,559" or "27559"), or as two ("275 59").
            for (std::size_t back_j = 1; back_j <= 2 && back_j <= j; ++back_j) {
                const std::vector<std::string> digits = HeardDigits(heard, j - back_j, j);
                const std::size_t run = digits.size();
                if (run >= 2 && run <= std::min<std::size_t>(i, 12) &&
                    std::equal(digits.begin(), digits.end(), tk.begin() + static_cast<std::ptrdiff_t>(i - run))) {
                    offer(cost[i - run][j - back_j], i - run, j - back_j, Kind::kMatch);
                }
            }
            // One heard word that is two meant words joined ("cat-like" for "catlike" the other
            // way round), or a name and the next word heard as one ("Castill" for "Kass
            // still"): the latter by the sound of the whole pair only, never by the loose edit
            // allowance of a name.
            if (i >= 2 && j >= 1) {
                const std::string pair = tk[i - 2] + said;
                bool merged = false;
                for (const std::string& alt : alts[j - 1]) {
                    if (alt == pair || CloseCached(alt, pair, false, &sounds) ||
                        (names[i - 2] && pair.size() >= 6 && Intersect(sounds.Of(alt), sounds.Of(pair)))) {
                        merged = true;
                        break;
                    }
                }
                if (merged) {
                    offer(cost[i - 2][j - 1], i - 2, j - 1, Kind::kMatch);
                }
            }
            // An address read aloud, heard as written ("example dot com" as "example.com").
            if (j >= 1 && !dots[j - 1].empty()) {
                for (std::size_t run = 2; run <= std::min<std::size_t>(i, 6); ++run) {
                    if (join(i - run, i) == dots[j - 1]) {
                        offer(cost[i - run][j - 1], i - run, j - 1, Kind::kMatch);
                        break;
                    }
                }
            }
            // A known phrase mishearing: the phrase's words heard as the listed words, whole.
            for (const auto& [phrase, forms] : mishearings.phrases) {
                const std::size_t k = phrase.size();
                if (i < k || !std::equal(phrase.begin(), phrase.end(), tk.begin() + static_cast<std::ptrdiff_t>(i - k))) {
                    continue;
                }
                for (const std::string& form : forms) {
                    std::vector<std::string> parts;
                    std::istringstream stream(form);
                    for (std::string part; stream >> part;) {
                        parts.push_back(part);
                    }
                    if (j >= parts.size() &&
                        std::equal(parts.begin(), parts.end(), hk.begin() + static_cast<std::ptrdiff_t>(j - parts.size()))) {
                        offer(cost[i - k][j - parts.size()], i - k, j - parts.size(), Kind::kMatch);
                    }
                }
            }
            cost[i][j] = best;
            back[i][j] = step;
        }
    }

    out.aligned.assign(n, Aligned{});
    std::size_t i = n;
    std::size_t j = m;
    while (i > 0) {
        const Step step = back[i][j];
        if (step.kind != Kind::kExtra) {
            for (std::size_t k = step.i; k < i; ++k) {
                out.aligned[k].matched = step.kind == Kind::kMatch;
                out.aligned[k].heard_from = step.j;
                out.aligned[k].heard_to = j;
            }
        }
        i = step.i;
        j = step.j;
    }
    // An article that opens a clip: the recognizer often drops it at the onset of the audio
    // ("Word before the concert" for "A word before the concert"), and its absence changes no
    // meaning.
    if (n > 0 && !out.aligned[0].matched && (tk[0] == "a" || tk[0] == "an" || tk[0] == "the")) {
        out.aligned[0].matched = true;
    }
    return out;
}

std::vector<TimedIndex> WordTimes(const std::vector<std::string>& meant, const std::vector<Word>& timed) {
    std::vector<std::string> target;
    for (const std::string& w : meant) {
        target.push_back(Key(w));
    }
    std::vector<TimedIndex> out;
    std::size_t i = 0;
    for (const Word& word : timed) {
        const std::string k = Key(word.text);
        if (k.empty()) {
            continue;
        }
        for (std::size_t look = i; look < std::min(i + 4, target.size()); ++look) {
            if (target[look] == k) {
                out.push_back({look, word.start, word.end});
                i = look + 1;
                break;
            }
        }
    }
    return out;
}

}  // namespace internal

// ---------------------------------------------------------------------------------------------

std::vector<std::string> CheckWords(std::string_view text) {
    using internal::CodePoint;
    std::vector<std::string> out;
    const std::vector<CodePoint> cps = internal::Decode(text);
    std::string current;
    const auto flush = [&out, &current] {
        if (!current.empty() && !internal::Key(current).empty()) {
            out.push_back(current);
        }
        current.clear();
    };
    for (std::size_t i = 0; i < cps.size(); ++i) {
        const char32_t c = cps[i].value;
        if (internal::IsSpace(c)) {
            flush();
            continue;
        }
        // An en or em dash between two words parts them.
        if ((c == 0x2013 || c == 0x2014) && i > 0 && i + 1 < cps.size() && internal::IsWordChar(cps[i - 1].value) &&
            internal::IsWordChar(cps[i + 1].value)) {
            flush();
            continue;
        }
        current.append(text.substr(cps[i].begin, cps[i].end - cps[i].begin));
    }
    flush();
    return out;
}

void Mishearings::Add(std::string_view said, std::string_view heard) {
    std::vector<std::string> said_keys;
    for (const std::string& w : CheckWords(said)) {
        said_keys.push_back(internal::Key(w));
    }
    if (said_keys.empty()) {
        throw std::runtime_error("mishearing: `said` has no word: \"" + std::string(said) + "\"");
    }
    std::string form;
    for (const std::string& w : CheckWords(internal::ReplaceAll(std::string(heard), "-", " "))) {
        form += (form.empty() ? "" : " ") + internal::Key(w);
    }
    if (said_keys.size() == 1) {
        words[said_keys[0]].insert(form);
        return;
    }
    for (auto& [phrase, forms] : phrases) {
        if (phrase == said_keys) {
            forms.insert(form);
            return;
        }
    }
    phrases.push_back({said_keys, {form}});
}

void Mishearings::AddSoundsLike(std::string_view word, std::string_view as) {
    const std::string key = internal::Key(word);
    if (key.empty()) {
        throw std::runtime_error("sounds_like: `word` has no letter: \"" + std::string(word) + "\"");
    }
    std::unordered_set<std::string>& codes = sounds[key];
    for (const std::string& code : internal::Sound(internal::LowerAlnum(as))) {
        codes.insert(code);
    }
}

Mishearings Mishearings::FromJson(std::string_view json) {
    Mishearings out;
    nlohmann::json data;
    try {
        data = nlohmann::json::parse(json);
    } catch (const nlohmann::json::exception& e) {
        throw std::runtime_error(std::string("mishearings: not JSON: ") + e.what());
    }
    if (!data.is_object()) {
        throw std::runtime_error("mishearings: expected a JSON object");
    }
    const auto text = [](const nlohmann::json& entry, const char* field) {
        if (!entry.is_object() || !entry.contains(field) || !entry[field].is_string()) {
            throw std::runtime_error(std::string("mishearings: an entry lacks the string \"") + field + "\"");
        }
        return entry[field].get<std::string>();
    };
    if (data.contains("mishearings")) {
        for (const auto& entry : data["mishearings"]) {
            out.Add(text(entry, "said"), text(entry, "heard"));
        }
    }
    if (data.contains("sounds_like")) {
        for (const auto& entry : data["sounds_like"]) {
            out.AddSoundsLike(text(entry, "word"), text(entry, "as"));
        }
    }
    return out;
}

Mishearings Mishearings::FromJsonFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open " + path);
    }
    std::ostringstream text;
    text << in.rdbuf();
    return FromJson(text.str());
}

CheckResult CheckText(std::string_view meant, std::string_view heard, const Mishearings& mishearings) {
    const internal::Alignment alignment = internal::Align(meant, heard, mishearings);
    CheckResult result;
    result.meant_words = alignment.meant.size();
    result.heard = std::string(heard);
    for (std::size_t i = 0; i < alignment.meant.size(); ++i) {
        if (!alignment.aligned[i].matched) {
            Unheard unheard;
            unheard.index = i;
            unheard.word = alignment.meant[i];
            result.unheard.push_back(std::move(unheard));
        }
    }
    return result;
}

bool HeardWord(std::string_view word, std::string_view heard, const Mishearings& mishearings) {
    const std::string said = internal::Key(word);
    if (said.empty()) {
        return true;
    }
    const std::vector<std::string> heard_words =
        CheckWords(internal::SplitHeardJoins(internal::RespellHeardFigures(heard)));
    std::vector<std::string> hk;
    for (const std::string& w : heard_words) {
        hk.push_back(internal::Key(w));
    }
    const std::unordered_set<std::string>& heard_as = internal::HeardAs(mishearings, said);
    const auto sounds_it = mishearings.sounds.find(said);
    const bool name = internal::IsUpperStart(word) || sounds_it != mishearings.sounds.end();
    internal::SoundCache sounds;
    for (std::size_t j = 0; j < hk.size(); ++j) {
        const std::string& one = hk[j];
        const std::vector<std::string> alts = internal::HeardKeys(heard_words[j]);
        if (std::find(alts.begin(), alts.end(), said) != alts.end() || heard_as.count(one) != 0 ||
            internal::CloseCached(one, said, name, &sounds) ||
            (sounds_it != mishearings.sounds.end() && internal::Intersect(sounds_it->second, sounds.Of(one)))) {
            return true;
        }
        if (j + 1 < hk.size()) {
            const std::string two = one + hk[j + 1];
            if (two == said || heard_as.count(one + " " + hk[j + 1]) != 0 ||
                internal::CloseCached(two, said, name, &sounds)) {
                return true;
            }
        }
    }
    return false;
}

CheckResult CheckAudio(Recognizer& recognizer, const Audio& audio, std::string_view meant,
                       const CheckOptions& options) {
    const Transcript transcript = recognizer.Transcribe(audio, options.transcribe);
    const internal::Alignment alignment = internal::Align(meant, transcript.text, options.mishearings);

    CheckResult result;
    result.meant_words = alignment.meant.size();
    result.heard = transcript.text;

    // Times of the heard words as compared: the alignment respells and splits the transcript,
    // so its words are matched back to the recognizer's by key, in order.
    std::vector<Word> heard_pieces;
    for (const Word& word : transcript.words) {
        for (std::string& piece : CheckWords(internal::SplitHeardJoins(internal::RespellHeardFigures(word.text)))) {
            heard_pieces.push_back({std::move(piece), word.start, word.end});
        }
    }
    const std::vector<internal::TimedIndex> heard_times = internal::WordTimes(alignment.heard, heard_pieces);
    std::vector<std::optional<std::pair<double, double>>> heard_at(alignment.heard.size());
    for (const internal::TimedIndex& t : heard_times) {
        heard_at[t.index] = std::make_pair(t.start, t.end);
    }
    std::vector<std::optional<std::pair<double, double>>> meant_at(alignment.meant.size());
    for (const internal::TimedIndex& t : internal::WordTimes(alignment.meant, options.meant_times)) {
        meant_at[t.index] = std::make_pair(t.start, t.end);
    }
    const double duration = audio.Seconds();

    // Where an unheard word should be: its own time when the caller gave one; else the heard
    // word that stands in its place; else the gap between the matched words on either side.
    const auto window = [&](std::size_t index) -> std::optional<std::pair<double, double>> {
        if (meant_at[index]) {
            return meant_at[index];
        }
        const internal::Aligned& a = alignment.aligned[index];
        if (a.heard_to > a.heard_from && heard_at[a.heard_from] && heard_at[a.heard_to - 1]) {
            return std::make_pair(heard_at[a.heard_from]->first, heard_at[a.heard_to - 1]->second);
        }
        if (transcript.words.empty()) {
            return std::nullopt;
        }
        double start = 0.0;
        double end = duration;
        for (std::size_t k = index; k-- > 0;) {
            const internal::Aligned& before = alignment.aligned[k];
            if (before.matched && before.heard_to > before.heard_from && heard_at[before.heard_to - 1]) {
                start = heard_at[before.heard_to - 1]->second;
                break;
            }
        }
        for (std::size_t k = index + 1; k < alignment.aligned.size(); ++k) {
            const internal::Aligned& after = alignment.aligned[k];
            if (after.matched && after.heard_to > after.heard_from && heard_at[after.heard_from]) {
                end = heard_at[after.heard_from]->first;
                break;
            }
        }
        if (end < start) {
            end = start;
        }
        return std::make_pair(start, end);
    };

    std::vector<std::size_t> missing;
    for (std::size_t i = 0; i < alignment.meant.size(); ++i) {
        if (!alignment.aligned[i].matched) {
            missing.push_back(i);
        }
    }
    // A recognizer often drops a whole phrase, so words missing side by side are heard again as one
    // stretch first: one transcription in place of one a word, and it has the words around it to
    // go by. Only a word that stretch misses too is then heard alone.
    std::unordered_map<std::size_t, std::string> heard_again;  // meant index -> what the cut said
    std::size_t cuts_left = options.rehear ? options.rehear_limit : 0;
    const auto transcribe_cut = [&](double start, double end) -> std::string {
        const Audio cut = Cut(audio, start - options.rehear_pad, end + options.rehear_pad);
        if (cut.Seconds() < 0.1) {
            return {};
        }
        return recognizer.Transcribe(cut, options.transcribe).text;
    };

    struct Stretch {
        std::vector<std::size_t> words;
        double start = 0.0;
        double end = 0.0;
    };
    std::vector<Stretch> stretches;
    for (std::size_t index : missing) {
        const auto at = window(index);
        if (!at) {
            continue;
        }
        if (!stretches.empty() && stretches.back().words.back() + 1 == index) {
            Stretch& stretch = stretches.back();
            stretch.words.push_back(index);
            stretch.start = std::min(stretch.start, at->first);
            stretch.end = std::max(stretch.end, at->second);
        } else {
            stretches.push_back({{index}, at->first, at->second});
        }
    }
    std::vector<std::size_t> alone;  // words of a longer stretch that it missed too
    if (stretches.size() <= cuts_left) {
        cuts_left -= stretches.size();
        for (const Stretch& stretch : stretches) {
            const std::string text = transcribe_cut(stretch.start, stretch.end);
            if (stretch.words.size() == 1) {
                const std::size_t index = stretch.words.front();
                if (HeardWord(alignment.meant[index], text, options.mishearings)) {
                    heard_again[index] = text;
                }
                continue;
            }
            std::string meant_stretch;
            for (std::size_t index : stretch.words) {
                meant_stretch += (meant_stretch.empty() ? "" : " ") + alignment.meant[index];
            }
            const internal::Alignment again = internal::Align(meant_stretch, text, options.mishearings);
            for (std::size_t i = 0; i < stretch.words.size(); ++i) {
                // Should the stretch ever split into other words than it was joined from, none is
                // taken as heard here.
                if (again.meant.size() == stretch.words.size() && again.aligned[i].matched) {
                    heard_again[stretch.words[i]] = text;
                } else {
                    alone.push_back(stretch.words[i]);
                }
            }
        }
    }
    if (alone.size() <= cuts_left) {
        for (std::size_t index : alone) {
            const auto at = window(index);
            const std::string text = transcribe_cut(at->first, at->second);
            if (HeardWord(alignment.meant[index], text, options.mishearings)) {
                heard_again[index] = text;
            }
        }
    }

    for (std::size_t index : missing) {
        const std::string& word = alignment.meant[index];
        if (const auto again = heard_again.find(index); again != heard_again.end()) {
            result.reheard.push_back({index, word, again->second});
            continue;
        }
        Unheard unheard;
        unheard.index = index;
        unheard.word = word;
        if (const auto at = window(index)) {
            unheard.start = at->first;
            unheard.end = at->second;
        }
        result.unheard.push_back(std::move(unheard));
    }
    return result;
}

}  // namespace stt
