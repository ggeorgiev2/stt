#include "internal.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#endif

namespace stt {
namespace {

// Whisper models converted to ggml, from https://huggingface.co/ggerganov/whisper.cpp at one
// revision. The weights are OpenAI's, released under the MIT licence; the conversions are
// published under MIT as well. MODULE.bazel pins the same files for Bazel consumers.
constexpr char kRevision[] = "5359861c739e955e79d9a303bcbc70fb988958b1";

ModelInfo Model(const char* name, const char* sha256, std::uint64_t bytes, const char* languages) {
    ModelInfo info;
    info.name = name;
    info.file = std::string("ggml-") + name + ".bin";
    info.url = std::string("https://huggingface.co/ggerganov/whisper.cpp/resolve/") + kRevision + "/" + info.file;
    info.sha256 = sha256;
    info.bytes = bytes;
    info.languages = languages;
    info.licence = "MIT";
    return info;
}

#if !defined(__APPLE__)
// SHA-256 (FIPS 180-4), for platforms without CommonCrypto.
class Sha256 {
   public:
    void Update(const unsigned char* data, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i) {
            block_[used_++] = data[i];
            if (used_ == 64) {
                Compress();
                used_ = 0;
            }
        }
        bits_ += static_cast<std::uint64_t>(size) * 8;
    }

    std::array<unsigned char, 32> Finish() {
        const std::uint64_t bits = bits_;
        const unsigned char one = 0x80;
        Update(&one, 1);
        const unsigned char zero = 0;
        while (used_ != 56) {
            Update(&zero, 1);
        }
        unsigned char length[8];
        for (int i = 0; i < 8; ++i) {
            length[i] = static_cast<unsigned char>(bits >> (56 - 8 * i));
        }
        Update(length, 8);
        std::array<unsigned char, 32> out{};
        for (int i = 0; i < 8; ++i) {
            for (int k = 0; k < 4; ++k) {
                out[static_cast<std::size_t>(4 * i + k)] = static_cast<unsigned char>(state_[i] >> (24 - 8 * k));
            }
        }
        return out;
    }

   private:
    static std::uint32_t Rotr(std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    void Compress() {
        static const std::uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block_[4 * i]) << 24) | (static_cast<std::uint32_t>(block_[4 * i + 1]) << 16) |
                   (static_cast<std::uint32_t>(block_[4 * i + 2]) << 8) | static_cast<std::uint32_t>(block_[4 * i + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        std::uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t s1 = Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ (~e & g);
            const std::uint32_t t1 = h + s1 + ch + k[i] + w[i];
            const std::uint32_t s0 = Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = s0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::uint32_t state_[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                               0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char block_[64] = {};
    std::size_t used_ = 0;
    std::uint64_t bits_ = 0;
};
#endif

std::string Hex(const unsigned char* digest, std::size_t size) {
    static const char kDigits[] = "0123456789abcdef";
    std::string out;
    for (std::size_t i = 0; i < size; ++i) {
        out.push_back(kDigits[digest[i] >> 4]);
        out.push_back(kDigits[digest[i] & 0x0F]);
    }
    return out;
}

}  // namespace

const std::vector<ModelInfo>& KnownModels() {
    static const std::vector<ModelInfo>* const models = new std::vector<ModelInfo>{
        Model("tiny.en", "921e4cf8686fdd993dcd081a5da5b6c365bfde1162e72b08d75ac75289920b1f", 77704715, "en"),
        Model("base.en", "a03779c86df3323075f5e796cb2ce5029f00ec8869eee3fdfb897afe36c6d002", 147964211, "en"),
        Model("small.en", "c6138d6d58ecc8322097e0f987c32f1be8bb0a18532a3f88f734d1bbf9c41e5d", 487614201, "en"),
        Model("large-v3-turbo", "1fc70f774d38eb169993ac391eea357ef47c88757ef72ee5943879b7e8e2bc69", 1624555275,
              "multilingual"),
        Model("large-v3", "64d182b440b98d5203c4f9bd541544d84c605196c4f7b845dfa11fb23594d1e2", 3095033483,
              "multilingual"),
    };
    return *models;
}

const ModelInfo* FindModel(std::string_view name_or_file) {
    for (const ModelInfo& model : KnownModels()) {
        if (model.name == name_or_file || model.file == name_or_file) {
            return &model;
        }
    }
    return nullptr;
}

std::string DefaultModelsDir() {
    if (const char* dir = std::getenv("STT_MODELS_DIR"); dir != nullptr && *dir != '\0') {
        return dir;
    }
    const char* home = std::getenv("HOME");
    return (std::filesystem::path(home != nullptr ? home : ".") / ".cache" / "stt" / "models").string();
}

std::string ModelPath(std::string_view name_or_path, std::string_view models_dir) {
    if (name_or_path.empty()) {
        throw std::runtime_error("no model given");
    }
    const std::filesystem::path given{std::string(name_or_path)};
    std::error_code ec;
    if (std::filesystem::is_regular_file(given, ec)) {
        return given.string();
    }
    const ModelInfo* model = FindModel(name_or_path);
    if (model == nullptr) {
        std::string names;
        for (const ModelInfo& known : KnownModels()) {
            names += (names.empty() ? "" : ", ") + known.name;
        }
        throw std::runtime_error("model \"" + std::string(name_or_path) +
                                 "\" is neither a file nor a known model (" + names + ")");
    }
    const std::filesystem::path dir = models_dir.empty() ? std::filesystem::path(DefaultModelsDir())
                                                         : std::filesystem::path(std::string(models_dir));
    const std::filesystem::path path = dir / model->file;
    if (!std::filesystem::is_regular_file(path, ec)) {
        throw std::runtime_error("model " + model->name + " is not at " + path.string() + "; fetch it with: stt fetch " +
                                 model->name);
    }
    return path.string();
}

std::string Sha256File(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open " + path);
    }
    std::vector<char> chunk(1 << 20);
#if defined(__APPLE__)
    CC_SHA256_CTX context;
    CC_SHA256_Init(&context);
    while (in) {
        in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        CC_SHA256_Update(&context, chunk.data(), static_cast<CC_LONG>(in.gcount()));
    }
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(digest, &context);
    return Hex(digest, sizeof(digest));
#else
    Sha256 hash;
    while (in) {
        in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        hash.Update(reinterpret_cast<const unsigned char*>(chunk.data()), static_cast<std::size_t>(in.gcount()));
    }
    const auto digest = hash.Finish();
    return Hex(digest.data(), digest.size());
#endif
}

namespace internal {

std::string Sha256Hex(std::string_view bytes) {
#if defined(__APPLE__)
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(bytes.data(), static_cast<CC_LONG>(bytes.size()), digest);
    return Hex(digest, sizeof(digest));
#else
    Sha256 hash;
    hash.Update(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
    const auto digest = hash.Finish();
    return Hex(digest.data(), digest.size());
#endif
}

}  // namespace internal
}  // namespace stt
