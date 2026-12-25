// The model list, and that it agrees with the pins in MODULE.bazel.
#include "internal.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace {

TEST(ModelsTest, EveryModelIsPinnedTheSameWayInModuleBazel) {
    std::ifstream in("MODULE.bazel");
    ASSERT_TRUE(in);
    std::ostringstream text;
    text << in.rdbuf();
    const std::string module = text.str();
    ASSERT_FALSE(stt::KnownModels().empty());
    for (const stt::ModelInfo& model : stt::KnownModels()) {
        EXPECT_NE(module.find("\"" + model.name + "\": \"" + model.sha256 + "\""), std::string::npos) << model.name;
        EXPECT_EQ(model.sha256.size(), 64u);
        EXPECT_EQ(model.file, "ggml-" + model.name + ".bin");
        EXPECT_EQ(model.licence, "MIT");
        EXPECT_GT(model.bytes, 1000000u);
        // The URL names a revision, not a branch.
        EXPECT_NE(model.url.find("/resolve/5359861c739e955e79d9a303bcbc70fb988958b1/" + model.file), std::string::npos);
        EXPECT_NE(module.find("5359861c739e955e79d9a303bcbc70fb988958b1"), std::string::npos);
    }
}

TEST(ModelsTest, FindByNameOrFile) {
    ASSERT_NE(stt::FindModel("base.en"), nullptr);
    EXPECT_EQ(stt::FindModel("base.en"), stt::FindModel("ggml-base.en.bin"));
    EXPECT_EQ(stt::FindModel("base.fr"), nullptr);
}

TEST(ModelsTest, ModelPathTakesAFileOrANameAndSaysHowToFetch) {
    const std::filesystem::path dir = std::filesystem::path(std::getenv("TEST_TMPDIR")) / "models";
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "ggml-tiny.en.bin";
    std::ofstream(file) << "not a model";
    EXPECT_EQ(stt::ModelPath(file.string()), file.string());
    EXPECT_EQ(stt::ModelPath("tiny.en", dir.string()), file.string());
    try {
        stt::ModelPath("base.en", dir.string());
        FAIL() << "expected a throw";
    } catch (const std::runtime_error& e) {
        EXPECT_NE(std::string(e.what()).find("stt fetch base.en"), std::string::npos) << e.what();
    }
    EXPECT_THROW(stt::ModelPath("no-such-model", dir.string()), std::runtime_error);
    EXPECT_THROW(stt::ModelPath(""), std::runtime_error);
}

TEST(ModelsTest, AFileNamedAsAKnownModelWithOtherContentIsRefused) {
    const std::filesystem::path dir = std::filesystem::path(std::getenv("TEST_TMPDIR")) / "fake";
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "ggml-tiny.en.bin";
    std::ofstream(file) << "not a model";
    stt::RecognizerOptions options;
    options.model_path = file.string();
    try {
        stt::MakeRecognizer(options);
        FAIL() << "expected a throw";
    } catch (const std::runtime_error& e) {
        EXPECT_NE(std::string(e.what()).find("SHA-256"), std::string::npos) << e.what();
    }
    options.model_path = (dir / "absent.bin").string();
    EXPECT_THROW(stt::MakeRecognizer(options), std::runtime_error);
}

TEST(EnginesTest, AnEngineIsChosenByName) {
    EXPECT_EQ(stt::Engines(), std::vector<std::string>{"whisper.cpp"});
    EXPECT_EQ(stt::RecognizerOptions().engine, "whisper.cpp");
    stt::RecognizerOptions options;
    options.engine = "no-such-engine";
    try {
        stt::MakeRecognizer(options);
        FAIL() << "expected a throw";
    } catch (const std::runtime_error& e) {
        EXPECT_NE(std::string(e.what()).find("whisper.cpp"), std::string::npos) << e.what();
    }
}

TEST(Sha256Test, KnownVectors) {
    EXPECT_EQ(stt::internal::Sha256Hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_EQ(stt::internal::Sha256Hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const std::filesystem::path file = std::filesystem::path(std::getenv("TEST_TMPDIR")) / "abc.txt";
    std::ofstream(file) << "abc";
    EXPECT_EQ(stt::Sha256File(file.string()), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT_THROW(stt::Sha256File("/no/such/file"), std::runtime_error);
}

}  // namespace
