// The Double Metaphone port against codes produced by the Python package it was ported from
// (Metaphone 0.6): test/double_metaphone_cases.tsv holds word, primary code, secondary code,
// for every 40th word of macOS's /usr/share/dict/words and propernames plus the names from the
// check's own tests. STT_DM_CASES points the test at another file of the same shape.
#include "internal.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <string>

namespace {

TEST(DoubleMetaphoneTest, MatchesTheReferenceCodes) {
    const char* override_path = std::getenv("STT_DM_CASES");
    const std::string path = override_path != nullptr ? override_path : "test/double_metaphone_cases.tsv";
    std::ifstream in(path);
    ASSERT_TRUE(in) << "cannot open " << path;
    int cases = 0;
    int wrong = 0;
    for (std::string line; std::getline(in, line);) {
        const std::size_t a = line.find('\t');
        const std::size_t b = line.find('\t', a + 1);
        ASSERT_NE(a, std::string::npos) << line;
        ASSERT_NE(b, std::string::npos) << line;
        const std::string word = line.substr(0, a);
        const std::string primary = line.substr(a + 1, b - a - 1);
        const std::string secondary = line.substr(b + 1);
        const auto codes = stt::internal::DoubleMetaphone(word);
        ++cases;
        if (codes.first != primary || codes.second != secondary) {
            if (++wrong <= 20) {
                ADD_FAILURE() << word << ": got (" << codes.first << ", " << codes.second << "), reference ("
                              << primary << ", " << secondary << ")";
            }
        }
    }
    EXPECT_GT(cases, 5000);
    EXPECT_EQ(wrong, 0) << "of " << cases;
}

TEST(DoubleMetaphoneTest, KnownCodes) {
    using stt::internal::DoubleMetaphone;
    EXPECT_EQ(DoubleMetaphone("Smith"), (std::pair<std::string, std::string>("SM0", "XMT")));
    EXPECT_EQ(DoubleMetaphone("Schmidt"), (std::pair<std::string, std::string>("XMT", "SMT")));
    EXPECT_EQ(DoubleMetaphone("").first, "");
}

}  // namespace
