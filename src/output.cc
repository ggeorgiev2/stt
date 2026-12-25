#include "stt/stt.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace stt {
namespace {

double Millis(double seconds) {
    return std::round(seconds * 1000.0) / 1000.0;
}

std::string VttTime(double seconds) {
    const auto total = static_cast<long long>(std::llround(std::max(0.0, seconds) * 1000.0));
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%02lld:%02lld:%02lld.%03lld", total / 3600000, (total / 60000) % 60,
                  (total / 1000) % 60, total % 1000);
    return buffer;
}

// Cue text may not contain "-->" or the markup characters.
std::string VttText(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '&') {
            out += "&amp;";
        } else if (c == '<') {
            out += "&lt;";
        } else if (c == '>') {
            out += "&gt;";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

bool EndsSentence(const std::string& word) {
    for (std::size_t i = word.size(); i-- > 0;) {
        const char c = word[i];
        if (c == '.' || c == '!' || c == '?') {
            return true;
        }
        if (c != '"' && c != '\'' && c != ')' && c != ']') {
            return false;
        }
    }
    return false;
}

}  // namespace

std::string ToJson(const Transcript& transcript) {
    nlohmann::ordered_json words = nlohmann::ordered_json::array();
    for (const Word& word : transcript.words) {
        words.push_back({{"text", word.text}, {"start", Millis(word.start)}, {"end", Millis(word.end)}});
    }
    const nlohmann::ordered_json out = {
        {"text", transcript.text},
        {"language", transcript.language},
        {"duration", Millis(transcript.duration)},
        {"words", words},
        {"identity",
         {{"engine", transcript.identity.engine},
          {"engine_version", transcript.identity.engine_version},
          {"model", transcript.identity.model},
          {"model_sha256", transcript.identity.model_sha256},
          {"settings", transcript.identity.settings}}},
    };
    return out.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

std::string ToJson(const CheckResult& result) {
    nlohmann::ordered_json unheard = nlohmann::ordered_json::array();
    for (const Unheard& word : result.unheard) {
        nlohmann::ordered_json entry = {{"index", word.index}, {"word", word.word}};
        if (word.start && word.end) {
            entry["start"] = Millis(*word.start);
            entry["end"] = Millis(*word.end);
        }
        unheard.push_back(entry);
    }
    nlohmann::ordered_json reheard = nlohmann::ordered_json::array();
    for (const Reheard& word : result.reheard) {
        reheard.push_back({{"index", word.index}, {"word", word.word}, {"heard", word.heard}});
    }
    const nlohmann::ordered_json out = {
        {"ok", result.Ok()},
        {"meant_words", result.meant_words},
        {"heard", result.heard},
        {"unheard", unheard},
        {"reheard", reheard},
    };
    return out.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

std::string ToWebVtt(const std::vector<Word>& words, const VttOptions& options) {
    std::string out = "WEBVTT\n";
    std::size_t i = 0;
    while (i < words.size()) {
        std::string text = words[i].text;
        const double start = words[i].start;
        double end = words[i].end;
        std::size_t next = i + 1;
        if (options.max_chars > 0) {
            while (next < words.size() && !EndsSentence(words[next - 1].text) &&
                   words[next].start - end <= options.max_gap &&
                   text.size() + 1 + words[next].text.size() <= static_cast<std::size_t>(options.max_chars)) {
                text += " " + words[next].text;
                end = words[next].end;
                ++next;
            }
        }
        out += "\n" + VttTime(start) + " --> " + VttTime(std::max(end, start)) + "\n" + VttText(text) + "\n";
        i = next;
    }
    return out;
}

}  // namespace stt
