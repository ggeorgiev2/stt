// The engines, by name. To add one: implement Recognizer in its own file, declare its maker in
// internal.h, and add a line to the table.
#include "internal.h"

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace stt {
namespace {

struct Engine {
    const char* name;
    std::unique_ptr<Recognizer> (*make)(const RecognizerOptions&);
};

constexpr Engine kEngines[] = {
    {"whisper.cpp", internal::MakeWhisperCpp},
};

}  // namespace

std::vector<std::string> Engines() {
    std::vector<std::string> names;
    for (const Engine& engine : kEngines) {
        names.emplace_back(engine.name);
    }
    return names;
}

std::unique_ptr<Recognizer> MakeRecognizer(const RecognizerOptions& options) {
    std::string known;
    for (const Engine& engine : kEngines) {
        if (options.engine == engine.name) {
            return engine.make(options);
        }
        known += known.empty() ? "" : ", ";
        known += engine.name;
    }
    throw std::runtime_error("unknown engine \"" + options.engine + "\"; this build has: " + known);
}

}  // namespace stt
