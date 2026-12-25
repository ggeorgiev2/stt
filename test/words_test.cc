// Recognizer tokens to words, time repair, and the output formats. No model.
#include "internal.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using stt::Word;
using stt::internal::MergeTokens;
using stt::internal::RepairTimes;
using stt::internal::Token;

std::vector<std::string> Texts(const std::vector<Word>& words) {
    std::vector<std::string> out;
    for (const Word& w : words) {
        out.push_back(w.text);
    }
    return out;
}

TEST(MergeTokensTest, ATokenWithALeadingSpaceBeginsAWord) {
    const std::vector<Word> words = MergeTokens({
        {" And", 0.32, 0.50},
        {" so", 0.50, 0.70},
        {" my", 0.70, 0.90},
        {" fellow", 1.00, 1.40},
        {" Amer", 1.50, 1.80},
        {"icans", 1.80, 2.10},
        {",", 2.10, 2.20},
        {" ask", 3.30, 3.60},
    });
    EXPECT_EQ(Texts(words), (std::vector<std::string>{"And", "so", "my", "fellow", "Americans,", "ask"}));
    EXPECT_DOUBLE_EQ(words[4].start, 1.50);
    EXPECT_DOUBLE_EQ(words[4].end, 2.20);
}

TEST(MergeTokensTest, TheFirstTokenBeginsAWordWithoutASpace) {
    EXPECT_EQ(Texts(MergeTokens({{"Hel", 0, 1}, {"lo", 1, 2}, {" there", 2, 3}})),
              (std::vector<std::string>{"Hello", "there"}));
}

TEST(MergeTokensTest, PunctuationAloneAndBracketedNotesAreDropped) {
    const std::vector<Word> words = MergeTokens({
        {" well", 0.0, 0.4},
        {" -", 0.4, 0.6},
        {" [BLANK_AUDIO]", 0.6, 1.0},
        {" (music)", 1.0, 2.0},
        {" yes", 2.0, 2.3},
        {" \xE2\x80\x94", 2.3, 2.4},
    });
    EXPECT_EQ(Texts(words), (std::vector<std::string>{"well", "yes"}));
    EXPECT_TRUE(MergeTokens({}).empty());
}

TEST(MergeTokensTest, AMultiByteCharacterSplitAcrossTokensIsJoined) {
    // "é" is two bytes; a recognizer may emit each in its own token.
    const std::vector<Word> words = MergeTokens({{" caf", 0, 1}, {"\xC3", 1, 1.1}, {"\xA9", 1.1, 1.2}});
    ASSERT_EQ(words.size(), 1u);
    EXPECT_EQ(words[0].text, "caf\xC3\xA9");
}

TEST(MergeTokensTest, WordsInOtherScriptsAreKept) {
    EXPECT_EQ(Texts(MergeTokens({{" \xD0\xB4\xD0\xB0", 0, 1}})), (std::vector<std::string>{"\xD0\xB4\xD0\xB0"}));
}

TEST(RepairTimesTest, ASmallOverlapMeetsInTheMiddle) {
    std::vector<Word> words = {{"one", 0.0, 1.0}, {"two", 0.8, 1.5}};
    RepairTimes(&words, 10.0);
    EXPECT_DOUBLE_EQ(words[0].end, 0.9);
    EXPECT_DOUBLE_EQ(words[1].start, 0.9);
}

TEST(RepairTimesTest, ALargeOverlapMovesTheLaterWordAndNoWordIsDropped) {
    std::vector<Word> words = {{"one", 0.0, 2.0}, {"two", 1.0, 1.5}, {"three", 2.5, 3.0}};
    RepairTimes(&words, 10.0);
    ASSERT_EQ(words.size(), 3u);
    EXPECT_DOUBLE_EQ(words[1].start, 2.0);
    EXPECT_DOUBLE_EQ(words[1].end, 2.0);
    EXPECT_DOUBLE_EQ(words[2].start, 2.5);
}

TEST(RepairTimesTest, TimesStayInsideTheAudio) {
    std::vector<Word> words = {{"one", -0.2, 0.5}, {"two", 0.6, 12.0}};
    RepairTimes(&words, 1.0);
    EXPECT_DOUBLE_EQ(words[0].start, 0.0);
    EXPECT_DOUBLE_EQ(words[1].end, 1.0);
}

TEST(OutputTest, TranscriptJson) {
    stt::Transcript t;
    t.text = "Hello \"there\".";
    t.language = "en";
    t.duration = 1.2345;
    t.words = {{"Hello", 0.1004, 0.5}, {"\"there\".", 0.6, 1.0}};
    t.identity = {"whisper.cpp", "1.8.6", "base.en", "abc", "beam=5"};
    const std::string json = stt::ToJson(t);
    EXPECT_NE(json.find("\"text\": \"Hello \\\"there\\\".\""), std::string::npos) << json;
    EXPECT_NE(json.find("\"start\": 0.1,"), std::string::npos) << json;
    EXPECT_NE(json.find("\"duration\": 1.235"), std::string::npos) << json;
    EXPECT_NE(json.find("\"model_sha256\": \"abc\""), std::string::npos) << json;
    EXPECT_LT(json.find("\"text\""), json.find("\"words\""));
}

TEST(OutputTest, WebVttOneCuePerWord) {
    const std::string vtt = stt::ToWebVtt({{"Hello", 0.1, 0.5}, {"a<b", 3661.0, 3661.25}});
    EXPECT_EQ(vtt,
              "WEBVTT\n"
              "\n00:00:00.100 --> 00:00:00.500\nHello\n"
              "\n01:01:01.000 --> 01:01:01.250\na&lt;b\n");
    EXPECT_EQ(stt::ToWebVtt({}), "WEBVTT\n");
}

TEST(OutputTest, WebVttGroupedBreaksAtLengthSentenceAndPause) {
    stt::VttOptions options;
    options.max_chars = 12;
    const std::vector<Word> words = {{"One", 0.0, 0.3},  {"two.", 0.3, 0.6},  {"Three", 0.7, 1.0}, {"four", 1.0, 1.3},
                                     {"five", 1.3, 1.6}, {"six", 3.0, 3.2}};
    EXPECT_EQ(stt::ToWebVtt(words, options),
              "WEBVTT\n"
              "\n00:00:00.000 --> 00:00:00.600\nOne two.\n"      // the sentence ends
              "\n00:00:00.700 --> 00:00:01.300\nThree four\n"    // "Three four five" is too long
              "\n00:00:01.300 --> 00:00:01.600\nfive\n"          // a pause follows
              "\n00:00:03.000 --> 00:00:03.200\nsix\n");
}

}  // namespace
