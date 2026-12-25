// The whisper.cpp engine.
//
// It decodes with beam search, temperature fallback, DTW token times and one word per segment.
// The thread count stays at 4 or fewer by default: ggml's threads spin while they wait, so on a
// Mac with four fast cores, or on a busy machine, 8 ran an 11 s clip in 10 to 25 s where 4 took
// 1.4 s.
#include "internal.h"

#include <whisper.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace stt {
namespace {

constexpr int kWhisperRate = WHISPER_SAMPLE_RATE;  // 16 kHz

void DiscardLog(ggml_log_level, const char*, void*) {}

// The alignment heads whisper.cpp needs for DTW token times, by model. Without the right preset
// the token times fall back to the decoder's coarser timestamps.
whisper_alignment_heads_preset AlignmentHeads(std::string_view model) {
    if (model == "tiny.en") return WHISPER_AHEADS_TINY_EN;
    if (model == "tiny") return WHISPER_AHEADS_TINY;
    if (model == "base.en") return WHISPER_AHEADS_BASE_EN;
    if (model == "base") return WHISPER_AHEADS_BASE;
    if (model == "small.en") return WHISPER_AHEADS_SMALL_EN;
    if (model == "small") return WHISPER_AHEADS_SMALL;
    if (model == "medium.en") return WHISPER_AHEADS_MEDIUM_EN;
    if (model == "medium") return WHISPER_AHEADS_MEDIUM;
    if (model == "large-v1") return WHISPER_AHEADS_LARGE_V1;
    if (model == "large-v2") return WHISPER_AHEADS_LARGE_V2;
    if (model == "large-v3") return WHISPER_AHEADS_LARGE_V3;
    if (model == "large-v3-turbo") return WHISPER_AHEADS_LARGE_V3_TURBO;
    return WHISPER_AHEADS_NONE;
}

// "ggml-base.en.bin" -> "base.en"; any other file name is returned whole.
std::string ModelNameFromFile(const std::string& path) {
    const std::string file = std::filesystem::path(path).filename().string();
    constexpr std::string_view prefix = "ggml-";
    constexpr std::string_view suffix = ".bin";
    if (file.size() > prefix.size() + suffix.size() && file.compare(0, prefix.size(), prefix) == 0 &&
        file.compare(file.size() - suffix.size(), suffix.size(), suffix) == 0) {
        return file.substr(prefix.size(), file.size() - prefix.size() - suffix.size());
    }
    return file;
}

class WhisperRecognizer : public Recognizer {
   public:
    explicit WhisperRecognizer(const RecognizerOptions& options) : options_(options) {
        if (options_.model_path.empty()) {
            throw std::runtime_error("RecognizerOptions::model_path is empty");
        }
        if (!std::filesystem::is_regular_file(options_.model_path)) {
            throw std::runtime_error("model file not found: " + options_.model_path);
        }
        identity_.engine = "whisper.cpp";
        identity_.engine_version = whisper_version();
        identity_.model = ModelNameFromFile(options_.model_path);
        if (options_.verify_model) {
            identity_.model_sha256 = Sha256File(options_.model_path);
            if (const ModelInfo* known = FindModel(identity_.model);
                known != nullptr && known->sha256 != identity_.model_sha256) {
                throw std::runtime_error("model file " + options_.model_path + " is named as " + known->name +
                                         " but its SHA-256 is " + identity_.model_sha256 + ", not " + known->sha256);
            }
        }
        const whisper_alignment_heads_preset heads = AlignmentHeads(identity_.model);
        dtw_ = heads != WHISPER_AHEADS_NONE;
        threads_ = options_.threads > 0
                       ? options_.threads
                       : std::max(1, std::min(4, static_cast<int>(std::thread::hardware_concurrency())));
        beam_ = std::max(1, options_.beam_size);
        // The thread count is part of what shapes the result: sums are split across threads,
        // and a last-bit difference can tip the beam search to another spelling.
        // So are the matrix kernels ("tinyblas" is ggml's own, see third_party/whisper_cpp.BUILD).
        identity_.settings = "beam=" + std::to_string(beam_) + " temperature=0+0.2 dtw=" + (dtw_ ? "on" : "off") +
                             " max_len=1 split_on_word backend=cpu kernels=tinyblas threads=" + std::to_string(threads_);

        static std::once_flag log_once;
        std::call_once(log_once, [] { whisper_log_set(DiscardLog, nullptr); });

        whisper_context_params params = whisper_context_default_params();
        params.use_gpu = false;  // this build has the CPU backend only
        // whisper.cpp 1.8 turns flash attention on by default and, with it on, switches DTW off
        // with only a log line (which is discarded here). DTW needs it off.
        params.flash_attn = !dtw_;
        params.dtw_token_timestamps = dtw_;
        params.dtw_aheads_preset = heads;
        // No decoding state is kept in the context: each call makes its own (see Transcribe).
        context_ = whisper_init_from_file_with_params_no_state(options_.model_path.c_str(), params);
        if (context_ == nullptr) {
            throw std::runtime_error("cannot load Whisper model: " + options_.model_path);
        }
    }

    ~WhisperRecognizer() override {
        if (context_ != nullptr) {
            whisper_free(context_);
        }
    }

    WhisperRecognizer(const WhisperRecognizer&) = delete;
    WhisperRecognizer& operator=(const WhisperRecognizer&) = delete;

    Identity GetIdentity() const override { return identity_; }

    Transcript Transcribe(const Audio& audio, const TranscribeOptions& options) override {
        Transcript transcript;
        transcript.identity = identity_;
        transcript.duration = audio.Seconds();
        transcript.language = options.language;
        if (audio.samples.empty()) {
            return transcript;
        }
        const Audio pcm = Resample(audio, kWhisperRate);

        std::lock_guard<std::mutex> lock(mutex_);
        whisper_full_params params =
            whisper_full_default_params(beam_ > 1 ? WHISPER_SAMPLING_BEAM_SEARCH : WHISPER_SAMPLING_GREEDY);
        params.n_threads = threads_;
        params.print_progress = false;
        params.print_realtime = false;
        params.print_timestamps = false;
        params.print_special = false;
        params.beam_search.beam_size = beam_;
        params.beam_search.patience = 1.0f;
        params.temperature = 0.0f;
        params.temperature_inc = 0.2f;
        params.language = options.language.empty() ? "auto" : options.language.c_str();
        params.initial_prompt = options.prompt.empty() ? nullptr : options.prompt.c_str();
        params.no_timestamps = false;
        params.token_timestamps = true;
        params.split_on_word = true;
        params.max_len = 1;  // one word per segment: the word times depend on it
        params.thold_pt = 0.01f;
        params.thold_ptsum = 0.01f;
        params.no_speech_thold = 0.6f;
        params.entropy_thold = 2.4f;
        params.logprob_thold = -1.0f;

        // A fresh decoding state for every call. whisper.cpp carries values from one call to the
        // next in its state (the token-time pass keeps its last time and token), so a second
        // transcription of the same audio with a reused state gave slightly different word
        // times. With its own state a call depends on its input alone.
        struct StateDeleter {
            void operator()(whisper_state* s) const { whisper_free_state(s); }
        };
        const std::unique_ptr<whisper_state, StateDeleter> owned(whisper_init_state(context_));
        whisper_state* const state = owned.get();
        if (state == nullptr) {
            throw std::runtime_error("cannot allocate whisper state");
        }
        if (whisper_full_with_state(context_, state, params, pcm.samples.data(),
                                    static_cast<int>(pcm.samples.size())) != 0) {
            throw std::runtime_error("whisper_full failed");
        }
        if (const int lang = whisper_full_lang_id_from_state(state); lang >= 0) {
            transcript.language = whisper_lang_str(lang);
        }

        // Times below are whisper's centiseconds until the end.
        const std::int64_t audio_end_cs =
            (static_cast<std::int64_t>(pcm.samples.size()) * 100 + kWhisperRate - 1) / kWhisperRate;
        const whisper_token eot = whisper_token_eot(context_);
        const int segments = whisper_full_n_segments_from_state(state);
        std::vector<internal::Token> tokens;
        std::int64_t previous_end = 0;  // of the last token with a DTW time
        bool have_previous = false;
        for (int i = 0; i < segments; ++i) {
            const char* segment_text = whisper_full_get_segment_text_from_state(state, i);
            if (segment_text != nullptr) {
                transcript.text += segment_text;
            }
            const std::int64_t t0 = whisper_full_get_segment_t0_from_state(state, i);
            const std::int64_t t1 = whisper_full_get_segment_t1_from_state(state, i);
            // A segment the decoder gave no length: let it run to the next segment that starts
            // later, at least half a second, never past the audio.
            std::int64_t end_cap = t1;
            if (end_cap <= t0) {
                std::int64_t successor = audio_end_cs;
                for (int k = i + 1; k < segments; ++k) {
                    const std::int64_t t = whisper_full_get_segment_t0_from_state(state, k);
                    if (t > t0) {
                        successor = t;
                        break;
                    }
                }
                end_cap = std::max(t0 + 1, std::min(audio_end_cs, std::max(t0 + 50, successor)));
            }
            const int count = whisper_full_n_tokens_from_state(state, i);
            for (int j = 0; j < count; ++j) {
                if (whisper_full_get_token_id_from_state(state, i, j) >= eot) {
                    continue;  // timestamps and other special tokens
                }
                const char* text = whisper_full_get_token_text_from_state(context_, state, i, j);
                if (text == nullptr || *text == '\0') {
                    continue;
                }
                const whisper_token_data data = whisper_full_get_token_data_from_state(state, i, j);
                std::int64_t begin = 0;
                std::int64_t end = 0;
                if (data.t_dtw > 0) {
                    // whisper.cpp's DTW time is where the token ends (measured against the
                    // waveform of the test clip). The decoder's own start is used only where it
                    // is believable: after the token before, and leaving the token a length a
                    // spoken word of its letters could have. It is often not: up to a second
                    // early in silence and in the 30 s windows after the first, or a few
                    // hundredths before the end. Then the start is the end less a usual length.
                    const std::string_view letters = std::string_view(text).substr(*text == ' ' ? 1 : 0);
                    const auto n = static_cast<std::int64_t>(letters.size());
                    end = std::min<std::int64_t>(data.t_dtw, audio_end_cs);
                    if (!internal::HasLetterOrDigit(text) && have_previous) {
                        begin = end = previous_end;  // punctuation takes no time
                    } else {
                        end = std::max(end, previous_end + 5);
                        const std::int64_t earliest = std::max(previous_end, end - (20 + 12 * n));
                        const std::int64_t latest = end - (3 + 3 * n);
                        begin = data.t0 >= earliest && data.t0 <= latest
                                    ? data.t0
                                    : std::max(previous_end, end - (8 + 7 * n));
                        begin = std::max<std::int64_t>(0, std::min(begin, end - 5));
                    }
                    previous_end = end;
                    have_previous = true;
                } else {
                    // No DTW time (a model with no alignment heads): the decoder's times,
                    // clamped to a usable length.
                    begin = std::max(t0, data.t0);
                    end = data.t1;
                    if (end <= begin) {
                        end = begin + 25;
                    }
                    end = std::max(std::min(end, end_cap), begin + 5);
                }
                tokens.push_back({text, static_cast<double>(begin) * 0.01, static_cast<double>(end) * 0.01});
            }
        }
        transcript.words = internal::MergeTokens(tokens);
        internal::RepairTimes(&transcript.words, transcript.duration);

        // The text as one line with single spaces.
        std::string text;
        bool space = false;
        for (char c : transcript.text) {
            if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
                space = !text.empty();
                continue;
            }
            if (space) {
                text.push_back(' ');
                space = false;
            }
            text.push_back(c);
        }
        transcript.text = text;
        return transcript;
    }

   private:
    RecognizerOptions options_;
    Identity identity_;
    bool dtw_ = false;
    int threads_ = 1;
    int beam_ = 1;
    std::mutex mutex_;
    whisper_context* context_ = nullptr;
};

}  // namespace

std::unique_ptr<Recognizer> internal::MakeWhisperCpp(const RecognizerOptions& options) {
    return std::make_unique<WhisperRecognizer>(options);
}

}  // namespace stt
