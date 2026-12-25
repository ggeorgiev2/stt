// Reading and resampling audio. The clip is whisper.cpp's samples/jfk.wav (16 kHz mono, 11 s)
// and the same clip as MP3.
#include "stt/stt.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <string>

namespace {

std::string Runfile(const char* variable) {
    const char* root = std::getenv("TEST_SRCDIR");
    const char* path = std::getenv(variable);
    EXPECT_NE(root, nullptr);
    EXPECT_NE(path, nullptr) << variable;
    return std::string(root != nullptr ? root : "") + "/" + (path != nullptr ? path : "");
}

double Rms(const stt::Audio& audio) {
    double sum = 0;
    for (float s : audio.samples) {
        sum += static_cast<double>(s) * s;
    }
    return audio.samples.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(audio.samples.size()));
}

TEST(AudioTest, ReadsWav) {
    const stt::Audio audio = stt::LoadAudio(Runfile("STT_TEST_JFK_WAV"));
    EXPECT_EQ(audio.sample_rate, 16000);
    EXPECT_EQ(audio.samples.size(), 176000u);
    EXPECT_DOUBLE_EQ(audio.Seconds(), 11.0);
    EXPECT_GT(Rms(audio), 0.01);
}

TEST(AudioTest, ReadsMp3AsTheSameSpeech) {
    const stt::Audio wav = stt::LoadAudio(Runfile("STT_TEST_JFK_WAV"));
    const stt::Audio mp3 = stt::LoadAudio(Runfile("STT_TEST_JFK_MP3"));
    EXPECT_GT(mp3.sample_rate, 0);
    EXPECT_NEAR(mp3.Seconds(), 11.0, 0.2);
    EXPECT_NEAR(Rms(mp3), Rms(wav), 0.2 * Rms(wav));
}

TEST(AudioTest, ResamplesKeepingLengthAndLevel) {
    const stt::Audio audio = stt::LoadAudio(Runfile("STT_TEST_JFK_WAV"));
    const stt::Audio half = stt::Resample(audio, 8000);
    EXPECT_EQ(half.sample_rate, 8000);
    EXPECT_NEAR(half.Seconds(), 11.0, 0.01);
    EXPECT_NEAR(Rms(half), Rms(audio), 0.05 * Rms(audio));
    const stt::Audio up = stt::Resample(audio, 24000);
    EXPECT_NEAR(up.Seconds(), 11.0, 0.01);
    const stt::Audio same = stt::Resample(audio, 16000);
    EXPECT_EQ(same.samples, audio.samples);
}

TEST(AudioTest, ResamplingKeepsATonesPitch) {
    // 440 Hz at 24 kHz, resampled to 16 kHz: count the zero crossings.
    stt::Audio tone;
    tone.sample_rate = 24000;
    for (int i = 0; i < 24000; ++i) {
        tone.samples.push_back(static_cast<float>(0.5 * std::sin(2.0 * M_PI * 440.0 * i / 24000.0)));
    }
    const stt::Audio out = stt::Resample(tone, 16000);
    int crossings = 0;
    for (std::size_t i = 1; i < out.samples.size(); ++i) {
        crossings += (out.samples[i - 1] < 0) != (out.samples[i] < 0) ? 1 : 0;
    }
    EXPECT_NEAR(crossings, 880, 4);
    EXPECT_NEAR(Rms(out), 0.5 / std::sqrt(2.0), 0.01);
}

TEST(AudioTest, Cut) {
    stt::Audio audio;
    audio.sample_rate = 10;
    for (int i = 0; i < 100; ++i) {
        audio.samples.push_back(static_cast<float>(i));
    }
    const stt::Audio cut = stt::Cut(audio, 1.0, 2.5);
    ASSERT_EQ(cut.samples.size(), 15u);
    EXPECT_EQ(cut.samples.front(), 10.0f);
    EXPECT_EQ(cut.sample_rate, 10);
    EXPECT_EQ(stt::Cut(audio, -3.0, 0.5).samples.size(), 5u);
    EXPECT_EQ(stt::Cut(audio, 9.5, 99.0).samples.size(), 5u);
    EXPECT_TRUE(stt::Cut(audio, 5.0, 4.0).samples.empty());
}

TEST(AudioTest, MissingOrUnreadableFileThrows) {
    EXPECT_THROW(stt::LoadAudio(""), std::runtime_error);
    EXPECT_THROW(stt::LoadAudio("/no/such/file.wav"), std::runtime_error);
    // A file that is not audio.
    EXPECT_THROW(stt::LoadAudio(std::string(std::getenv("TEST_SRCDIR")) + "/_main/MODULE.bazel"), std::runtime_error);
}

}  // namespace
