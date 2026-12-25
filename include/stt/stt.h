// stt: speech to text with word times, and a check that speech says what it was meant to say.
//
// The whole public interface is in this header. Everything is plain data plus a few functions;
// errors are reported by throwing std::runtime_error (bad input, missing file, engine failure).
// Nothing here downloads, caches or logs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace stt {

// ---------------------------------------------------------------------------------------------
// Audio
// ---------------------------------------------------------------------------------------------

/// Mono audio as floats in [-1, 1].
struct Audio {
    std::vector<float> samples;
    int sample_rate = 0;

    double Seconds() const {
        return sample_rate > 0 ? static_cast<double>(samples.size()) / sample_rate : 0.0;
    }
};

/// Reads a WAV, MP3 or FLAC file, mixes its channels to mono and keeps its own sample rate.
Audio LoadAudio(const std::string& path);

/// The same audio at another sample rate (band-limited sinc, libsamplerate's best quality).
Audio Resample(const Audio& audio, int sample_rate);

/// The part of `audio` from `start` to `end` seconds, clamped to the audio.
Audio Cut(const Audio& audio, double start, double end);

// ---------------------------------------------------------------------------------------------
// Transcription
// ---------------------------------------------------------------------------------------------

/// One heard word. `text` keeps the recognizer's own capitals and punctuation ("Americans,").
struct Word {
    std::string text;
    double start = 0.0;  // seconds from the beginning of the audio
    double end = 0.0;
};

/// What produced a transcript, for a caller's cache key or audit trail.
struct Identity {
    std::string engine;          // "whisper.cpp"
    std::string engine_version;  // "1.8.6"
    std::string model;           // "base.en", or the file name of a model not in KnownModels()
    std::string model_sha256;    // of the model file; empty when verification was switched off
    std::string settings;        // the decoding settings that shape the result, as one string
};

struct Transcript {
    std::string text;  // the whole transcript as the recognizer wrote it
    std::vector<Word> words;
    std::string language;   // the language decoded, e.g. "en"
    double duration = 0.0;  // seconds of audio
    Identity identity;
};

struct TranscribeOptions {
    /// Language code ("en"), or empty to let the engine detect it.
    std::string language = "en";
    /// Text that precedes the audio, to bias spelling of names. Usually empty.
    std::string prompt;
};

/// A speech recognizer. One object holds one loaded model; calls are serialized inside it.
class Recognizer {
   public:
    virtual ~Recognizer() = default;
    virtual Transcript Transcribe(const Audio& audio, const TranscribeOptions& options = {}) = 0;
    virtual Identity GetIdentity() const = 0;
};

struct RecognizerOptions {
    /// Which engine: a name from Engines(). whisper.cpp is the one there is now.
    std::string engine = "whisper.cpp";
    /// Path of a ggml Whisper model file. See KnownModels() and ModelPath().
    std::string model_path;
    /// Hash the model file when loading, fill Identity::model_sha256, and refuse a file whose
    /// name is a known model's but whose content is not.
    bool verify_model = true;
    /// Beam width; 1 is greedy decoding.
    int beam_size = 5;
    /// Threads for decoding; 0 picks min(4, cores). More than the machine's fast cores is much
    /// slower, not faster: the engine's threads spin while they wait for each other.
    int threads = 0;
};

/// The engines this build has, by name.
std::vector<std::string> Engines();

/// Makes the engine named in the options and loads its model. Throws when the engine is not
/// known, or the model file is missing, fails verification or cannot be loaded.
std::unique_ptr<Recognizer> MakeRecognizer(const RecognizerOptions& options);

// ---------------------------------------------------------------------------------------------
// Models
// ---------------------------------------------------------------------------------------------

struct ModelInfo {
    std::string name;      // "base.en"
    std::string file;      // "ggml-base.en.bin"
    std::string url;       // pinned to a revision
    std::string sha256;
    std::uint64_t bytes = 0;
    std::string languages;  // "en" or "multilingual"
    std::string licence;    // "MIT"
};

/// The models this library knows, each pinned by SHA-256.
const std::vector<ModelInfo>& KnownModels();

/// The known model with this name ("base.en") or file name ("ggml-base.en.bin"), if any.
const ModelInfo* FindModel(std::string_view name_or_file);

/// Where models are kept unless the caller says otherwise: $STT_MODELS_DIR, else
/// ~/.cache/stt/models.
std::string DefaultModelsDir();

/// Resolves what a caller gave as a model: a path to an existing file is returned as it is; a
/// known model's name becomes `<models_dir>/<file>`. Throws when that file is not there, naming
/// the command that fetches it.
std::string ModelPath(std::string_view name_or_path, std::string_view models_dir = {});

/// Lower-case hex SHA-256 of a file.
std::string Sha256File(const std::string& path);

// ---------------------------------------------------------------------------------------------
// Output
// ---------------------------------------------------------------------------------------------

/// {"text", "language", "duration", "words": [{"text", "start", "end"}], "identity": {...}}.
/// Times are seconds, rounded to milliseconds.
std::string ToJson(const Transcript& transcript);

struct VttOptions {
    /// 0 writes one cue per word. Otherwise words are grouped into cues of at most this many
    /// characters, broken early at the end of a sentence or at a pause.
    int max_chars = 0;
    /// A silence this long between two words ends a cue (only when max_chars > 0).
    double max_gap = 0.7;
};

/// WebVTT with a cue per word, or per group of words.
std::string ToWebVtt(const std::vector<Word>& words, const VttOptions& options = {});

// ---------------------------------------------------------------------------------------------
// The transcript check: was every meant word heard?
// ---------------------------------------------------------------------------------------------

/// What a recognizer is known to write for words that were said correctly, supplied by the
/// caller. The library ships none: these belong to a voice, a recognizer and a vocabulary.
struct Mishearings {
    /// Adds "when `said` is spoken, the recognizer may write `heard`". `said` of several words
    /// is a phrase and matches only those words in that order ("Nguyen go" heard as "Wingo").
    void Add(std::string_view said, std::string_view heard);

    /// Adds "the word `word` is pronounced the way `as` reads" ("Xinhua" as "shinhwah"): the
    /// word then also matches anything the recognizer writes that sounds like `as`, and is
    /// treated as a name.
    void AddSoundsLike(std::string_view word, std::string_view as);

    /// Reads {"mishearings": [{"said", "heard"}], "sounds_like": [{"word", "as"}]}; other keys
    /// (a "note" on an entry, say) are ignored.
    static Mishearings FromJson(std::string_view json);
    static Mishearings FromJsonFile(const std::string& path);

    // Keyed forms; filled by the functions above.
    std::unordered_map<std::string, std::unordered_set<std::string>> words;
    std::vector<std::pair<std::vector<std::string>, std::unordered_set<std::string>>> phrases;
    std::unordered_map<std::string, std::unordered_set<std::string>> sounds;
};

/// The words of a text as the check counts them: split at whitespace and at dashes between
/// words, keeping punctuation ("door."), dropping tokens with no letter or digit.
std::vector<std::string> CheckWords(std::string_view text);

/// A meant word that was not heard.
struct Unheard {
    std::size_t index = 0;  // into CheckWords(meant)
    std::string word;
    /// Where in the audio the word should be, when known (CheckAudio only).
    std::optional<double> start;
    std::optional<double> end;
};

/// A meant word that the whole transcript missed but that was heard when its moment of the
/// audio, or the stretch of missed words it stands in, was transcribed alone.
struct Reheard {
    std::size_t index = 0;
    std::string word;
    std::string heard;  // what the recognizer wrote for the cut
};

struct CheckResult {
    std::size_t meant_words = 0;
    std::string heard;  // the transcript the meant text was compared with
    std::vector<Unheard> unheard;
    std::vector<Reheard> reheard;

    bool Ok() const { return unheard.empty(); }
};

/// Compares a meant text with a transcript, both plain text. A meant word counts as heard when
/// the transcript has it, in order, up to the loose rules in the README (case and punctuation,
/// numbers, money, dates and clock times written as figures, split and joined words, close
/// spellings of names, inflections, British and American spellings, and `mishearings`). Words
/// the transcript has in addition cost nothing.
CheckResult CheckText(std::string_view meant, std::string_view heard, const Mishearings& mishearings = {});

/// Whether `word` is in `heard` by the same rules, wherever it stands.
bool HeardWord(std::string_view word, std::string_view heard, const Mishearings& mishearings = {});

struct CheckOptions {
    Mishearings mishearings;
    TranscribeOptions transcribe;
    /// Transcribe the moment of an unheard word alone and accept the word if it is heard there: a
    /// recognizer drops words in a long passage that it hears in a short cut. Unheard words side
    /// by side are cut out together first, then alone if still unheard.
    bool rehear = true;
    /// Seconds of audio kept on each side of the word for that.
    double rehear_pad = 0.4;
    /// The most cuts to transcribe: each costs a transcription, and a clip that would need more is
    /// wrong as a whole. Stretches that need more than this are not heard again at all, nor are
    /// the single words left after them when they need more than what remains.
    std::size_t rehear_limit = 12;
    /// When the meant words' own times are known (a speech engine reported them), give them
    /// here and the cut uses them. They are matched to the meant text in order, so punctuation
    /// tokens and small differences in spelling are fine. Without them the cut is placed
    /// between the heard words on either side.
    std::vector<Word> meant_times;
};

/// Transcribes `audio` and checks it against `meant`.
CheckResult CheckAudio(Recognizer& recognizer, const Audio& audio, std::string_view meant,
                       const CheckOptions& options = {});

/// {"ok", "meant_words", "heard", "unheard": [{"index", "word", "start"?, "end"?}],
///  "reheard": [{"index", "word", "heard"}]}.
std::string ToJson(const CheckResult& result);

}  // namespace stt
