#include "internal.h"

#include <string>

namespace stt::internal {
namespace {

const char* const kOnes[] = {"zero",    "one",     "two",       "three",    "four",
                             "five",    "six",     "seven",     "eight",    "nine",
                             "ten",     "eleven",  "twelve",    "thirteen", "fourteen",
                             "fifteen", "sixteen", "seventeen", "eighteen", "nineteen"};
const char* const kTens[] = {"",      "",      "twenty",  "thirty", "forty",
                             "fifty", "sixty", "seventy", "eighty", "ninety"};

}  // namespace

std::string NumberWords(long n) {
    if (n < 0) {
        n = 0;
    }
    if (n >= 10000) {
        const struct {
            long size;
            const char* name;
        } kSizes[] = {{1000000, "million"}, {1000, "thousand"}};
        for (const auto& s : kSizes) {
            if (n >= s.size) {
                const long head = n / s.size;
                const long rest = n % s.size;
                std::string out = NumberWords(head) + " " + s.name;
                if (rest != 0) {
                    out += (rest < 100 ? " and " : " ") + NumberWords(rest);
                }
                return out;
            }
        }
    }
    if (n < 20) {
        return kOnes[n];
    }
    if (n < 100) {
        std::string out = kTens[n / 10];
        if (n % 10 != 0) {
            out += std::string("-") + kOnes[n % 10];
        }
        return out;
    }
    if (n < 1000) {
        std::string out = std::string(kOnes[n / 100]) + " hundred";
        if (n % 100 != 0) {
            out += " and " + NumberWords(n % 100);
        }
        return out;
    }
    std::string out = NumberWords(n / 1000) + " thousand";
    const long rest = n % 1000;
    if (rest != 0) {
        out += (rest < 100 ? " and " : " ") + NumberWords(rest);
    }
    return out;
}

std::string Ordinal(long n) {
    const std::string spoken = NumberWords(n);
    std::size_t cut = spoken.rfind('-');
    if (cut == std::string::npos) {
        cut = spoken.rfind(' ');
    }
    const std::string head = cut == std::string::npos ? "" : spoken.substr(0, cut + 1);
    std::string last = cut == std::string::npos ? spoken : spoken.substr(cut + 1);
    if (last == "one") {
        last = "first";
    } else if (last == "two") {
        last = "second";
    } else if (last == "three") {
        last = "third";
    } else if (last == "five") {
        last = "fifth";
    } else if (last == "eight") {
        last = "eighth";
    } else if (last == "nine") {
        last = "ninth";
    } else if (last == "twelve") {
        last = "twelfth";
    } else if (!last.empty() && last.back() == 'y') {
        last = last.substr(0, last.size() - 1) + "ieth";
    } else {
        last += "th";
    }
    return head + last;
}

std::string Year(long n) {
    if (n < 1000 || n >= 10000) {
        return NumberWords(n);
    }
    if (n >= 2000 && n < 2010) {
        return NumberWords(n);
    }
    const long head = n / 100;
    const long tail = n % 100;
    if (tail == 0) {
        return NumberWords(head) + " hundred";
    }
    if (tail < 10) {
        return NumberWords(head) + " oh " + NumberWords(tail);
    }
    return NumberWords(head) + " " + NumberWords(tail);
}

}  // namespace stt::internal
