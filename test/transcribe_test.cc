// Transcribes a real clip with the pinned tiny.en model: whisper.cpp's samples/jfk.wav, John F.
// Kennedy saying "And so, my fellow Americans, ask not what your country can do for you, ask
// what you can do for your country." (11 s, public domain).
#include "stt/stt.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr char kSpeech[] =
    "And so, my fellow Americans, ask not what your country can do for you, ask what you can do for your country.";

std::string Runfile(const char* variable) {
    return std::string(std::getenv("TEST_SRCDIR")) + "/" + std::getenv(variable);
}

std::string Plain(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (std::isalnum(static_cast<unsigned char>(c)) != 0) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return out;
}

class TranscribeTest : public ::testing::Test {
   protected:
    static void SetUpTestSuite() {
        stt::RecognizerOptions options;
        options.model_path = Runfile("STT_TEST_MODEL");
        recognizer_ = stt::MakeRecognizer(options).release();
        audio_ = new stt::Audio(stt::LoadAudio(Runfile("STT_TEST_JFK_WAV")));
    }
    static void TearDownTestSuite() {
        delete recognizer_;
        delete audio_;
    }

    static stt::Recognizer* recognizer_;
    static stt::Audio* audio_;
};

stt::Recognizer* TranscribeTest::recognizer_ = nullptr;
stt::Audio* TranscribeTest::audio_ = nullptr;

TEST_F(TranscribeTest, HearsTheSpeechWordForWord) {
    const stt::Transcript t = recognizer_->Transcribe(*audio_);
    EXPECT_EQ(Plain(t.text), Plain(kSpeech)) << t.text;
    ASSERT_EQ(t.words.size(), 22u);
    std::string joined;
    for (const stt::Word& w : t.words) {
        joined += w.text;
    }
    EXPECT_EQ(Plain(joined), Plain(kSpeech));
    EXPECT_EQ(t.language, "en");
    EXPECT_DOUBLE_EQ(t.duration, 11.0);
}

TEST_F(TranscribeTest, WordTimesAreOrderedAndFallWhereTheWordsAre) {
    const stt::Transcript t = recognizer_->Transcribe(*audio_);
    ASSERT_EQ(t.words.size(), 22u);
    double previous_end = 0.0;
    for (const stt::Word& w : t.words) {
        EXPECT_GE(w.start, previous_end) << w.text;
        EXPECT_GE(w.end, w.start) << w.text;
        EXPECT_LE(w.end, 11.0) << w.text;
        EXPECT_LT(w.end - w.start, 2.0) << w.text;
        previous_end = w.end;
    }
    // Read off the waveform: speech begins near 0.3 s, pauses from about 2.2 to 3.3 s after
    // "Americans", from about 4.4 to 5.4 s after "ask not", from about 7.6 to 8.2 s after "for
    // you", and ends by 10.6 s.
    EXPECT_NEAR(t.words[0].start, 0.3, 0.3);                  // And
    EXPECT_LT(t.words[4].end, 3.0);                           // Americans
    EXPECT_NEAR(t.words[5].start, 3.3, 0.5);                  // ask
    EXPECT_NEAR(t.words[7].start, 5.4, 0.5);                  // what
    EXPECT_NEAR(t.words[14].start, 8.2, 0.5);                 // ask
    EXPECT_GT(t.words[21].start, 9.3);                        // country
}

TEST_F(TranscribeTest, IdentityNamesTheEngineAndTheModelFile) {
    const stt::Identity id = recognizer_->GetIdentity();
    EXPECT_EQ(id.engine, "whisper.cpp");
    EXPECT_EQ(id.engine_version, "1.8.6");
    EXPECT_EQ(id.model, "tiny.en");
    EXPECT_EQ(id.model_sha256, stt::FindModel("tiny.en")->sha256);
    EXPECT_NE(id.settings.find("dtw=on"), std::string::npos);
}

TEST_F(TranscribeTest, TheSameAudioGivesTheSameTranscript) {
    const stt::Transcript a = recognizer_->Transcribe(*audio_);
    const stt::Transcript b = recognizer_->Transcribe(*audio_);
    EXPECT_EQ(stt::ToJson(a), stt::ToJson(b));
}

TEST_F(TranscribeTest, ADifferentSampleRateIsResampled) {
    const stt::Transcript t = recognizer_->Transcribe(stt::Resample(*audio_, 24000));
    EXPECT_EQ(Plain(t.text), Plain(kSpeech)) << t.text;
}

TEST_F(TranscribeTest, EmptyAudioGivesNoWords) {
    const stt::Transcript t = recognizer_->Transcribe(stt::Audio{{}, 16000});
    EXPECT_TRUE(t.words.empty());
    EXPECT_TRUE(t.text.empty());
}

TEST_F(TranscribeTest, CheckPassesTheSpeechAndFlagsAWrongWord) {
    const stt::CheckResult right = stt::CheckAudio(*recognizer_, *audio_, kSpeech);
    EXPECT_TRUE(right.Ok()) << stt::ToJson(right);
    EXPECT_EQ(right.meant_words, 22u);

    const stt::CheckResult wrong = stt::CheckAudio(
        *recognizer_, *audio_,
        "And so, my fellow Americans, ask not what your planet can do for you, ask what you can do for your country.");
    ASSERT_EQ(wrong.unheard.size(), 1u) << stt::ToJson(wrong);
    EXPECT_EQ(wrong.unheard[0].word, "planet");
    EXPECT_EQ(wrong.unheard[0].index, 9u);
    // Placed where "country" is said.
    ASSERT_TRUE(wrong.unheard[0].start.has_value());
    EXPECT_GT(*wrong.unheard[0].start, 5.0);
    EXPECT_LT(*wrong.unheard[0].end, 7.0);
}

TEST_F(TranscribeTest, CheckFlagsWordsTheClipNeverSays) {
    const stt::CheckResult result = stt::CheckAudio(
        *recognizer_, *audio_, std::string(kSpeech) + " Thank you, and good night.");
    std::vector<std::string> words;
    for (const stt::Unheard& w : result.unheard) {
        words.push_back(w.word);
    }
    EXPECT_EQ(words, (std::vector<std::string>{"Thank", "you,", "and", "good", "night."}));
}

}  // namespace
