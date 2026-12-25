// stt: the command-line face of the library.
#include "stt/stt.h"

#include <nlohmann/json.hpp>

#include <spawn.h>
#include <sys/wait.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

extern char** environ;

namespace {

constexpr char kUsage[] = R"(stt: speech to text with word times, on whisper.cpp

  stt transcribe AUDIO --model MODEL [--json FILE] [--vtt FILE] [options]
      Writes JSON (text, words with start and end in seconds, identity) to standard output,
      or to FILE. --vtt also writes WebVTT, one cue per word, or grouped with --vtt-max-chars N.

  stt check AUDIO --model MODEL (--text "..." | --text-file FILE) [options]
      Transcribes AUDIO and reports each word of the meant text that was not heard.
      Exit status 0 when every word was heard, 1 when some were not.
      --mishearings FILE   JSON: {"mishearings": [{"said", "heard"}], "sounds_like": [{"word", "as"}]}
      --times FILE         JSON list of the meant words' own times: [{"text", "start", "end"}],
                           or an object with such a list under "words"
      --no-rehear          do not transcribe the moment of an unheard word on its own

  stt check-text (--text "..." | --text-file FILE) (--heard "..." | --heard-file FILE) [--mishearings FILE]
      The same comparison on a transcript already made. No model, no audio.

  stt models               Lists the known models: size, licence, SHA-256, and whether present.
  stt engines              Lists the engines this build has.
  stt fetch MODEL          Downloads a known model with curl and verifies its SHA-256.

Options:
  --engine NAME        the recognizer (default whisper.cpp; `stt engines` lists them)
  --model MODEL        a known model's name (see `stt models`) or the path of a ggml model file
  --models-dir DIR     where models are kept (default $STT_MODELS_DIR, else ~/.cache/stt/models)
  --language CODE      language code; "auto" detects (default en)
  --prompt TEXT        text that precedes the audio, to bias spelling
  --beam N             beam width, 1 is greedy (default 5)
  --threads N          decoding threads (default min(4, cores))
  --no-verify          do not hash the model file (identity then carries no SHA-256)
  --json FILE          write the JSON result to FILE; "-" is standard output
  --vtt FILE           (transcribe) write WebVTT to FILE; "-" is standard output
  --vtt-max-chars N    (transcribe) group words into cues of at most N characters

Exit status: 0 success, 1 check found unheard words, 2 wrong usage or failure.
)";

struct Args {
    std::string command;
    std::vector<std::string> positional;
    std::map<std::string, std::string> options;

    bool Has(const std::string& name) const { return options.count(name) != 0; }
    std::string Get(const std::string& name, const std::string& fallback = {}) const {
        const auto it = options.find(name);
        return it == options.end() ? fallback : it->second;
    }
    int GetInt(const std::string& name, int fallback) const {
        if (!Has(name)) {
            return fallback;
        }
        try {
            return std::stoi(Get(name));
        } catch (const std::exception&) {
            throw std::runtime_error("--" + name + " needs a number, got \"" + Get(name) + "\"");
        }
    }
};

Args Parse(int argc, char** argv) {
    static const std::vector<std::string> kFlags = {"no-rehear", "no-verify", "help"};
    static const std::vector<std::string> kValues = {
        "engine", "model", "models-dir", "language", "prompt", "beam", "threads", "json", "vtt", "vtt-max-chars",
        "text",  "text-file",  "heard",    "heard-file", "mishearings", "times"};
    Args args;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg.rfind("--", 0) != 0 || arg == "-") {
            if (args.command.empty()) {
                args.command = arg;
            } else {
                args.positional.push_back(arg);
            }
            continue;
        }
        std::string name = arg.substr(2);
        std::string value;
        bool has_value = false;
        if (const std::size_t eq = name.find('='); eq != std::string::npos) {
            value = name.substr(eq + 1);
            name = name.substr(0, eq);
            has_value = true;
        }
        if (std::find(kFlags.begin(), kFlags.end(), name) != kFlags.end()) {
            args.options[name] = "1";
        } else if (std::find(kValues.begin(), kValues.end(), name) != kValues.end()) {
            if (!has_value) {
                if (i + 1 >= argc) {
                    throw std::runtime_error("--" + name + " needs a value");
                }
                value = argv[++i];
            }
            args.options[name] = value;
        } else {
            throw std::runtime_error("unknown option --" + name);
        }
    }
    return args;
}

std::string ReadFile(const std::string& path) {
    if (path == "-") {
        std::ostringstream text;
        text << std::cin.rdbuf();
        return text.str();
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open " + path);
    }
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

void WriteFile(const std::string& path, const std::string& content) {
    if (path == "-") {
        std::cout << content;
        return;
    }
    std::ofstream out(path, std::ios::binary);
    if (!out || !(out << content)) {
        throw std::runtime_error("cannot write " + path);
    }
}

// The text given directly or in a file; `what` names the pair of options.
std::string TextOption(const Args& args, const std::string& what) {
    if (args.Has(what) == args.Has(what + "-file")) {
        throw std::runtime_error("give exactly one of --" + what + " and --" + what + "-file");
    }
    return args.Has(what) ? args.Get(what) : ReadFile(args.Get(what + "-file"));
}

std::unique_ptr<stt::Recognizer> LoadRecognizer(const Args& args) {
    if (!args.Has("model")) {
        throw std::runtime_error("--model is required (a name from `stt models`, or a model file)");
    }
    stt::RecognizerOptions options;
    options.engine = args.Has("engine") ? args.Get("engine") : options.engine;
    options.model_path = stt::ModelPath(args.Get("model"), args.Get("models-dir"));
    options.verify_model = !args.Has("no-verify");
    options.beam_size = args.GetInt("beam", options.beam_size);
    options.threads = args.GetInt("threads", options.threads);
    return stt::MakeRecognizer(options);
}

stt::TranscribeOptions TranscribeOptionsFrom(const Args& args) {
    stt::TranscribeOptions options;
    options.language = args.Get("language", "en");
    if (options.language == "auto") {
        options.language.clear();
    }
    options.prompt = args.Get("prompt");
    return options;
}

stt::Mishearings MishearingsFrom(const Args& args) {
    return args.Has("mishearings") ? stt::Mishearings::FromJsonFile(args.Get("mishearings")) : stt::Mishearings{};
}

std::string OneAudio(const Args& args) {
    if (args.positional.size() != 1) {
        throw std::runtime_error(args.command + " takes one audio file");
    }
    return args.positional[0];
}

int Transcribe(const Args& args) {
    const std::string path = OneAudio(args);
    const stt::Audio audio = stt::LoadAudio(path);
    const std::unique_ptr<stt::Recognizer> recognizer = LoadRecognizer(args);
    const stt::Transcript transcript = recognizer->Transcribe(audio, TranscribeOptionsFrom(args));
    const std::string json_to = args.Get("json", "-");
    const std::string vtt_to = args.Get("vtt");
    if (json_to == "-" && vtt_to == "-") {
        throw std::runtime_error("--json and --vtt cannot both go to standard output");
    }
    WriteFile(json_to, stt::ToJson(transcript));
    if (!vtt_to.empty()) {
        stt::VttOptions vtt;
        vtt.max_chars = args.GetInt("vtt-max-chars", 0);
        WriteFile(vtt_to, stt::ToWebVtt(transcript.words, vtt));
    }
    return 0;
}

std::vector<stt::Word> MeantTimes(const std::string& path) {
    nlohmann::json data = nlohmann::json::parse(ReadFile(path));
    if (data.is_object() && data.contains("words")) {
        data = data["words"];
    }
    if (!data.is_array()) {
        throw std::runtime_error("--times: expected a list of {text, start, end}");
    }
    std::vector<stt::Word> out;
    for (const auto& entry : data) {
        out.push_back({entry.at("text").get<std::string>(), entry.at("start").get<double>(),
                       entry.at("end").get<double>()});
    }
    return out;
}

int Report(const stt::CheckResult& result, const Args& args) {
    WriteFile(args.Get("json", "-"), stt::ToJson(result));
    for (const stt::Unheard& word : result.unheard) {
        std::cerr << "not heard: " << word.word << " (word " << word.index + 1 << " of " << result.meant_words << ")";
        if (word.start && word.end) {
            char at[64];
            std::snprintf(at, sizeof(at), ", around %.2f to %.2f s", *word.start, *word.end);
            std::cerr << at;
        }
        std::cerr << "\n";
    }
    return result.Ok() ? 0 : 1;
}

int Check(const Args& args) {
    const std::string path = OneAudio(args);
    const std::string meant = TextOption(args, "text");
    stt::CheckOptions options;
    options.mishearings = MishearingsFrom(args);
    options.transcribe = TranscribeOptionsFrom(args);
    options.rehear = !args.Has("no-rehear");
    if (args.Has("times")) {
        options.meant_times = MeantTimes(args.Get("times"));
    }
    const stt::Audio audio = stt::LoadAudio(path);
    const std::unique_ptr<stt::Recognizer> recognizer = LoadRecognizer(args);
    return Report(stt::CheckAudio(*recognizer, audio, meant, options), args);
}

int CheckText(const Args& args) {
    if (!args.positional.empty()) {
        throw std::runtime_error("check-text takes no audio file");
    }
    return Report(stt::CheckText(TextOption(args, "text"), TextOption(args, "heard"), MishearingsFrom(args)), args);
}

std::filesystem::path ModelsDir(const Args& args) {
    return args.Has("models-dir") ? std::filesystem::path(args.Get("models-dir"))
                                  : std::filesystem::path(stt::DefaultModelsDir());
}

int Models(const Args& args) {
    const std::filesystem::path dir = ModelsDir(args);
    std::cout << "models in " << dir.string() << "\n";
    for (const stt::ModelInfo& model : stt::KnownModels()) {
        std::error_code ec;
        const bool present = std::filesystem::is_regular_file(dir / model.file, ec);
        char line[512];
        std::snprintf(line, sizeof(line), "%-15s %7.0f MB  %-12s %-4s %s  %s\n", model.name.c_str(),
                      static_cast<double>(model.bytes) / 1e6, model.languages.c_str(), model.licence.c_str(),
                      model.sha256.c_str(), present ? "present" : "absent");
        std::cout << line;
    }
    return 0;
}

int Fetch(const Args& args) {
    if (args.positional.size() != 1) {
        throw std::runtime_error("fetch takes one model name");
    }
    const stt::ModelInfo* model = stt::FindModel(args.positional[0]);
    if (model == nullptr) {
        throw std::runtime_error("unknown model \"" + args.positional[0] + "\"; see `stt models`");
    }
    const std::filesystem::path dir = ModelsDir(args);
    std::filesystem::create_directories(dir);
    const std::filesystem::path target = dir / model->file;
    if (std::filesystem::is_regular_file(target)) {
        if (stt::Sha256File(target.string()) == model->sha256) {
            std::cerr << model->name << " is already at " << target.string() << "\n";
            return 0;
        }
        std::cerr << target.string() << " has the wrong SHA-256; fetching it again\n";
    }
    const std::filesystem::path partial = target.string() + ".part";
    const std::string partial_s = partial.string();
    std::cerr << "fetching " << model->url << "\n";
    const char* const command[] = {"curl",        "--fail", "--location",  "--retry",         "3", "--progress-bar",
                                   "--output",    partial_s.c_str(),       model->url.c_str(), nullptr};
    pid_t pid = 0;
    if (posix_spawnp(&pid, "curl", nullptr, nullptr, const_cast<char* const*>(command), environ) != 0) {
        throw std::runtime_error("cannot run curl");
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        std::filesystem::remove(partial);
        throw std::runtime_error("curl failed for " + model->url);
    }
    const std::string sha256 = stt::Sha256File(partial_s);
    if (sha256 != model->sha256) {
        std::filesystem::remove(partial);
        throw std::runtime_error("downloaded file has SHA-256 " + sha256 + ", expected " + model->sha256 +
                                 "; nothing was kept");
    }
    std::filesystem::rename(partial, target);
    std::cerr << model->name << " is at " << target.string() << "\n";
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const Args args = Parse(argc, argv);
        if (args.command.empty() || args.command == "help" || args.Has("help")) {
            std::cout << kUsage;
            return args.command.empty() && !args.Has("help") ? 2 : 0;
        }
        if (args.command == "transcribe") {
            return Transcribe(args);
        }
        if (args.command == "check") {
            return Check(args);
        }
        if (args.command == "check-text") {
            return CheckText(args);
        }
        if (args.command == "engines") {
            for (const std::string& name : stt::Engines()) {
                std::cout << name << "\n";
            }
            return 0;
        }
        if (args.command == "models") {
            return Models(args);
        }
        if (args.command == "fetch") {
            return Fetch(args);
        }
        throw std::runtime_error("unknown command \"" + args.command + "\"; run `stt help`");
    } catch (const std::exception& e) {
        std::cerr << "stt: " << e.what() << "\n";
        return 2;
    }
}
