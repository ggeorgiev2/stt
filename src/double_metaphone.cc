// Double Metaphone.
//
// A C++ port of the Python package Metaphone 0.6 (metaphone/metaphone.py, BSD-3-Clause; licence
// text in third_party/licenses/Metaphone-LICENSE), itself from Lawrence Philips's algorithm.
// The port follows that file branch for branch, including where it differs from other Double
// Metaphone implementations, because the transcript check was tuned against its codes:
//   * a branch that sets no code (some "GH" cases, any character that is not a letter) repeats
//     the previous step's code, as the Python does by leaving `self.next` untouched;
//   * a final "J" adds a space to the secondary code.
// Input is treated as ASCII; other bytes are handled like any non-letter.
#include "internal.h"

#include <cctype>
#include <initializer_list>
#include <string>
#include <string_view>

namespace stt::internal {
namespace {

class Parser {
   public:
    explicit Parser(std::string_view input) {
        for (unsigned char c : input) {
            upper_.push_back(static_cast<char>(std::toupper(c)));
        }
        buffer_ = "--" + upper_ + "------";
        start_ = 2;
        end_ = start_ + static_cast<int>(upper_.size()) - 1;
        slavo_germanic_ = upper_.find('W') != std::string::npos || upper_.find('K') != std::string::npos ||
                          upper_.find("CZ") != std::string::npos || upper_.find("WITZ") != std::string::npos;
    }

    std::pair<std::string, std::string> Parse() {
        pos_ = start_;
        CheckWordStart();
        while (pos_ <= end_) {
            const char c = At(pos_);
            if (IsVowel(c)) {
                Set("", 1);
                if (pos_ == start_) {
                    Set("A", 1);
                }
            } else if (c == ' ') {
                ++pos_;
                continue;
            } else {
                switch (c) {
                    case 'B': Set("P", At(pos_ + 1) == 'B' ? 2 : 1); break;
                    case 'C': C(); break;
                    case 'D': D(); break;
                    case 'F': Set("F", At(pos_ + 1) == 'F' ? 2 : 1); break;
                    case 'G': G(); break;
                    case 'H': H(); break;
                    case 'J': J(); break;
                    case 'K': Set("K", At(pos_ + 1) == 'K' ? 2 : 1); break;
                    case 'L': L(); break;
                    case 'M': M(); break;
                    case 'N': Set("N", At(pos_ + 1) == 'N' ? 2 : 1); break;
                    case 'P': P(); break;
                    case 'Q': Set("K", At(pos_ + 1) == 'Q' ? 2 : 1); break;
                    case 'R': R(); break;
                    case 'S': S(); break;
                    case 'T': T(); break;
                    case 'V': Set("F", At(pos_ + 1) == 'V' ? 2 : 1); break;
                    case 'W': W(); break;
                    case 'X': X(); break;
                    case 'Z': Z(); break;
                    default: break;  // not a letter: the previous step's code is applied again
                }
            }
            if (two_) {
                primary_ += first_;
                secondary_ += second_;
            } else {
                primary_ += first_;
                secondary_ += first_;
            }
            pos_ += advance_;
        }
        if (primary_ == secondary_) {
            secondary_.clear();
        }
        return {primary_, secondary_};
    }

   private:
    // Python indexing: a negative index counts from the end (always the padding here).
    char At(int i) const {
        const int n = static_cast<int>(buffer_.size());
        if (i < 0) {
            i += n;
        }
        if (i < 0 || i >= n) {
            return '-';
        }
        return buffer_[static_cast<std::size_t>(i)];
    }

    // Python slicing buffer[a:b].
    std::string Sub(int a, int b) const {
        const int n = static_cast<int>(buffer_.size());
        if (a < 0) {
            a = a + n < 0 ? 0 : a + n;
        }
        if (b < 0) {
            b = b + n < 0 ? 0 : b + n;
        }
        if (a > n) {
            a = n;
        }
        if (b > n) {
            b = n;
        }
        if (a >= b) {
            return {};
        }
        return buffer_.substr(static_cast<std::size_t>(a), static_cast<std::size_t>(b - a));
    }

    static bool IsVowel(char c) {
        return c == 'A' || c == 'E' || c == 'I' || c == 'O' || c == 'U' || c == 'Y';
    }

    static bool In(char c, std::string_view set) { return set.find(c) != std::string_view::npos; }

    static bool In(const std::string& s, std::initializer_list<const char*> list) {
        for (const char* item : list) {
            if (s == item) {
                return true;
            }
        }
        return false;
    }

    // The same code for primary and secondary.
    void Set(const char* code, int advance) {
        two_ = false;
        first_ = code;
        second_.clear();
        advance_ = advance;
    }

    // Different codes for primary and secondary.
    void Set(const char* primary, const char* secondary, int advance) {
        two_ = true;
        first_ = primary;
        second_ = secondary;
        advance_ = advance;
    }

    void CheckWordStart() {
        const std::string two = Sub(start_, start_ + 2);
        if (In(two, {"GN", "KN", "PN", "WR", "PS"})) {
            ++pos_;
        }
        if (At(start_) == 'X' && !upper_.empty()) {
            primary_ = secondary_ = "S";
            ++pos_;
        }
    }

    void C() {
        const int p = pos_;
        if (p > start_ + 1 && !IsVowel(At(p - 2)) && Sub(p - 1, p + 2) == "ACH" && At(p + 2) != 'I' &&
            (At(p + 2) != 'E' || In(Sub(p - 2, p + 4), {"BACHER", "MACHER"}))) {
            Set("K", 2);
        } else if (p == start_ && Sub(start_, start_ + 6) == "CAESAR") {
            Set("S", 2);
        } else if (Sub(p, p + 4) == "CHIA") {
            Set("K", 2);
        } else if (Sub(p, p + 2) == "CH") {
            if (p > start_ && Sub(p, p + 4) == "CHAE") {
                Set("K", "X", 2);
            } else if (p == start_ &&
                       (In(Sub(p + 1, p + 6), {"HARAC", "HARIS"}) ||
                        In(Sub(p + 1, p + 4), {"HOR", "HYM", "HIA", "HEM"})) &&
                       Sub(start_, start_ + 5) != "CHORE") {
                Set("K", 2);
            } else if (In(Sub(start_, start_ + 4), {"VAN ", "VON "}) || Sub(start_, start_ + 3) == "SCH" ||
                       In(Sub(p - 2, p + 4), {"ORCHES", "ARCHIT", "ORCHID"}) || In(At(p + 2), "TS") ||
                       ((In(At(p - 1), "AOUE") || p == start_) && In(At(p + 2), "LRNMBHFVW"))) {
                Set("K", 2);
            } else if (p > start_) {
                if (Sub(start_, start_ + 2) == "MC") {
                    Set("K", 2);
                } else {
                    Set("X", "K", 2);
                }
            } else {
                Set("X", 2);
            }
        } else if (Sub(p, p + 2) == "CZ" && Sub(p - 2, p + 2) != "WICZ") {
            Set("S", "X", 2);
        } else if (Sub(p + 1, p + 4) == "CIA") {
            Set("X", 3);
        } else if (Sub(p, p + 2) == "CC" && !(p == start_ + 1 && At(start_) == 'M')) {
            if (In(At(p + 2), "IEH") && Sub(p + 2, p + 4) != "HU") {
                if ((p == start_ + 1 && At(start_) == 'A') || In(Sub(p - 1, p + 4), {"UCCEE", "UCCES"})) {
                    Set("KS", 3);
                } else {
                    Set("X", 3);
                }
            } else {
                Set("K", 2);
            }
        } else if (In(Sub(p, p + 2), {"CK", "CG", "CQ"})) {
            Set("K", 2);
        } else if (In(Sub(p, p + 2), {"CI", "CE", "CY"})) {
            if (In(Sub(p, p + 3), {"CIO", "CIE", "CIA"})) {
                Set("S", "X", 2);
            } else {
                Set("S", 2);
            }
        } else if (In(Sub(p + 1, p + 3), {" C", " Q", " G"})) {
            Set("K", 3);
        } else if (In(At(p + 1), "CKQ") && !In(Sub(p + 1, p + 3), {"CE", "CI"})) {
            Set("K", 2);
        } else {
            Set("K", 1);
        }
    }

    void D() {
        const int p = pos_;
        if (Sub(p, p + 2) == "DG") {
            if (In(At(p + 2), "IEY")) {
                Set("J", 3);
            } else {
                Set("TK", 2);
            }
        } else if (In(Sub(p, p + 2), {"DT", "DD"})) {
            Set("T", 2);
        } else {
            Set("T", 1);
        }
    }

    void G() {
        const int p = pos_;
        if (At(p + 1) == 'H') {
            if (p > start_ && !IsVowel(At(p - 1))) {
                Set("K", 2);
            } else if (p < start_ + 3) {
                if (p == start_) {
                    if (At(p + 2) == 'I') {
                        Set("J", 2);
                    } else {
                        Set("K", 2);
                    }
                }
                // otherwise nothing is set: the previous step's code is applied again
            } else if ((p > start_ + 1 && In(At(p - 2), "BHD")) || (p > start_ + 2 && In(At(p - 3), "BHD")) ||
                       (p > start_ + 3 && In(At(p - 4), "BH"))) {
                Set("", 2);
            } else if (p > start_ + 2 && At(p - 1) == 'U' && In(At(p - 3), "CGLRT")) {
                Set("F", 2);
            } else if (p > start_ && At(p - 1) != 'I') {
                Set("K", 2);
            }
            // otherwise nothing is set, as above
        } else if (At(p + 1) == 'N') {
            if (p == start_ + 1 && IsVowel(At(start_)) && !slavo_germanic_) {
                Set("KN", "N", 2);
            } else if (Sub(p + 2, p + 4) != "EY" && At(p + 1) != 'Y' && !slavo_germanic_) {
                Set("N", "KN", 2);
            } else {
                Set("KN", 2);
            }
        } else if (Sub(p + 1, p + 3) == "LI" && !slavo_germanic_) {
            Set("KL", "L", 2);
        } else if (p == start_ &&
                   (At(p + 1) == 'Y' || In(Sub(p + 1, p + 3), {"ES", "EP", "EB", "EL", "EY", "IB", "IL", "IN",
                                                              "IE", "EI", "ER"}))) {
            Set("K", "J", 2);
        } else if ((Sub(p + 1, p + 3) == "ER" || At(p + 1) == 'Y') &&
                   !In(Sub(start_, start_ + 6), {"DANGER", "RANGER", "MANGER"}) && !In(At(p - 1), "EI") &&
                   !In(Sub(p - 1, p + 2), {"RGY", "OGY"})) {
            Set("K", "J", 2);
        } else if (In(At(p + 1), "EIY") || In(Sub(p - 1, p + 3), {"AGGI", "OGGI"})) {
            if (In(Sub(start_, start_ + 4), {"VON ", "VAN "}) || Sub(start_, start_ + 3) == "SCH" ||
                Sub(p + 1, p + 3) == "ET") {
                Set("K", 2);
            } else if (Sub(p + 1, p + 5) == "IER ") {
                Set("J", 2);
            } else {
                Set("J", "K", 2);
            }
        } else if (At(p + 1) == 'G') {
            Set("K", 2);
        } else {
            Set("K", 1);
        }
    }

    void H() {
        if ((pos_ == start_ || IsVowel(At(pos_ - 1))) && IsVowel(At(pos_ + 1))) {
            Set("H", 2);
        } else {
            Set("", 1);
        }
    }

    void J() {
        const int p = pos_;
        const int advance = At(p + 1) == 'J' ? 2 : 1;
        if (Sub(p, p + 4) == "JOSE" || Sub(start_, start_ + 4) == "SAN ") {
            if ((p == start_ && At(p + 4) == ' ') || Sub(start_, start_ + 4) == "SAN ") {
                Set("H", advance);
            } else {
                Set("J", "H", advance);
            }
        } else if (p == start_ && Sub(p, p + 4) != "JOSE") {
            Set("J", "A", advance);
        } else if (IsVowel(At(p - 1)) && !slavo_germanic_ && In(At(p + 1), "AO")) {
            Set("J", "H", advance);
        } else if (p == end_) {
            Set("J", " ", advance);
        } else if (!In(At(p + 1), "LTKSNMBZ") && !In(At(p - 1), "SKL")) {
            Set("J", advance);
        } else {
            Set("", advance);
        }
    }

    void L() {
        const int p = pos_;
        if (At(p + 1) == 'L') {
            if ((p == end_ - 2 && In(Sub(p - 1, p + 3), {"ILLO", "ILLA", "ALLE"})) ||
                ((In(Sub(end_ - 1, end_ + 1), {"AS", "OS"}) || In(At(end_), "AO")) &&
                 Sub(p - 1, p + 3) == "ALLE")) {
                Set("L", "", 2);
            } else {
                Set("L", 2);
            }
        } else {
            Set("L", 1);
        }
    }

    void M() {
        const int p = pos_;
        if ((Sub(p + 1, p + 4) == "UMB" && (p + 1 == end_ || Sub(p + 2, p + 4) == "ER")) || At(p + 1) == 'M') {
            Set("M", 2);
        } else {
            Set("M", 1);
        }
    }

    void P() {
        if (At(pos_ + 1) == 'H') {
            Set("F", 2);
        } else if (In(At(pos_ + 1), "PB")) {
            Set("P", 2);
        } else {
            Set("P", 1);
        }
    }

    void R() {
        const int p = pos_;
        const int advance = At(p + 1) == 'R' ? 2 : 1;
        if (p == end_ && !slavo_germanic_ && Sub(p - 2, p) == "IE" && !In(Sub(p - 4, p - 2), {"ME", "MA"})) {
            Set("", "R", advance);
        } else {
            Set("R", advance);
        }
    }

    void S() {
        const int p = pos_;
        if (In(Sub(p - 1, p + 2), {"ISL", "YSL"})) {
            Set("", 1);
        } else if (p == start_ && Sub(start_, start_ + 5) == "SUGAR") {
            Set("X", "S", 1);
        } else if (Sub(p, p + 2) == "SH") {
            if (In(Sub(p + 1, p + 5), {"HEIM", "HOEK", "HOLM", "HOLZ"})) {
                Set("S", 2);
            } else {
                Set("X", 2);
            }
        } else if (In(Sub(p, p + 3), {"SIO", "SIA"}) || Sub(p, p + 4) == "SIAN") {
            if (!slavo_germanic_) {
                Set("S", "X", 3);
            } else {
                Set("S", 3);
            }
        } else if ((p == start_ && In(At(p + 1), "MNLW")) || At(p + 1) == 'Z') {
            Set("S", "X", At(p + 1) == 'Z' ? 2 : 1);
        } else if (Sub(p, p + 2) == "SC") {
            if (At(p + 2) == 'H') {
                if (In(Sub(p + 3, p + 5), {"OO", "ER", "EN", "UY", "ED", "EM"})) {
                    if (In(Sub(p + 3, p + 5), {"ER", "EN"})) {
                        Set("X", "SK", 3);
                    } else {
                        Set("SK", 3);
                    }
                } else if (p == start_ && !IsVowel(At(start_ + 3)) && At(start_ + 3) != 'W') {
                    Set("X", "S", 3);
                } else {
                    Set("X", 3);
                }
            } else if (In(At(p + 2), "IEY")) {
                Set("S", 3);
            } else {
                Set("SK", 3);
            }
        } else if (p == end_ && In(Sub(p - 2, p), {"AI", "OI"})) {
            Set("", "S", 1);
        } else {
            Set("S", In(At(p + 1), "SZ") ? 2 : 1);
        }
    }

    void T() {
        const int p = pos_;
        if (Sub(p, p + 4) == "TION") {
            Set("X", 3);
        } else if (In(Sub(p, p + 3), {"TIA", "TCH"})) {
            Set("X", 3);
        } else if (Sub(p, p + 2) == "TH" || Sub(p, p + 3) == "TTH") {
            if (In(Sub(p + 2, p + 4), {"OM", "AM"}) || In(Sub(start_, start_ + 4), {"VON ", "VAN "}) ||
                Sub(start_, start_ + 3) == "SCH") {
                Set("T", 2);
            } else {
                Set("0", "T", 2);
            }
        } else if (In(At(p + 1), "TD")) {
            Set("T", 2);
        } else {
            Set("T", 1);
        }
    }

    void W() {
        const int p = pos_;
        if (Sub(p, p + 2) == "WR") {
            Set("R", 2);
        } else if (p == start_ && (IsVowel(At(p + 1)) || Sub(p, p + 2) == "WH")) {
            if (IsVowel(At(p + 1))) {
                Set("A", "F", 1);
            } else {
                Set("A", 1);
            }
        } else if ((p == end_ && IsVowel(At(p - 1))) ||
                   In(Sub(p - 1, p + 4), {"EWSKI", "EWSKY", "OWSKI", "OWSKY"}) ||
                   Sub(start_, start_ + 3) == "SCH") {
            Set("", "F", 1);
        } else if (In(Sub(p, p + 4), {"WICZ", "WITZ"})) {
            Set("TS", "FX", 4);
        } else {
            Set("", 1);
        }
    }

    void X() {
        const int p = pos_;
        const int advance = In(At(p + 1), "CX") ? 2 : 1;
        if (!(p == end_ && (In(Sub(p - 3, p), {"IAU", "EAU"}) || In(Sub(p - 2, p), {"AU", "OU"})))) {
            Set("KS", advance);
        } else {
            Set("", advance);
        }
    }

    void Z() {
        const int p = pos_;
        const int advance = (At(p + 1) == 'Z' || At(p + 1) == 'H') ? 2 : 1;
        if (At(p + 1) == 'H') {
            Set("J", advance);
        } else if (In(Sub(p + 1, p + 3), {"ZO", "ZI", "ZA"}) || (slavo_germanic_ && p > start_ && At(p - 1) != 'T')) {
            Set("S", "TS", advance);
        } else {
            Set("S", advance);
        }
    }

    std::string upper_;
    std::string buffer_;
    int start_ = 2;
    int end_ = 1;
    int pos_ = 2;
    bool slavo_germanic_ = false;
    std::string primary_;
    std::string secondary_;
    // What the last step decided: codes to append and how far to move (Python's `self.next`).
    bool two_ = false;
    std::string first_;
    std::string second_;
    int advance_ = 1;
};

}  // namespace

std::pair<std::string, std::string> DoubleMetaphone(std::string_view word) {
    return Parser(word).Parse();
}

}  // namespace stt::internal
