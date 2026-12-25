// Pieces of the library that tests reach but callers do not.
#pragma once

#include "stt/stt.h"

#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace stt::internal {

// --- numbers.cc: numbers as English words, the way text prepared for speech spells them ---

/// 0 <= n < 10^9, with the British "and" after hundreds: "seven hundred and forty thousand".
std::string NumberWords(long n);
/// "fourteenth", "twenty-first".
std::string Ordinal(long n);
/// 1891 -> "eighteen ninety-one", 1900 -> "nineteen hundred", 2005 -> "two thousand and five".
std::string Year(long n);

// --- double_metaphone.cc ---

/// Primary and secondary Double Metaphone codes; the secondary is empty when it equals the
/// primary. ASCII letters only; a port of the Python package Metaphone 0.6, quirks included.
std::pair<std::string, std::string> DoubleMetaphone(std::string_view word);

// --- check.cc ---

/// The loose key of a word: lower-case letters and digits only, a possessive dropped, a number,
/// ordinal, year or clock time spelled out.
std::string Key(std::string_view word);
/// The keys a heard word may stand for: its own, plus an ordinal or a clock time for a number.
std::vector<std::string> HeardKeys(std::string_view word);
/// Letter edits (insert, delete, replace) between two strings.
int Edits(std::string_view a, std::string_view b);
/// A key with a regular British spelling written the American way.
std::string American(std::string key);
/// The Double Metaphone codes of a key with repeated letters collapsed, codes of one letter
/// dropped.
std::set<std::string> Sound(std::string_view key);
/// Whether a heard key is close enough to a said key to count as the word.
bool Close(std::string_view heard, std::string_view said, bool name);

/// How one meant word fared in the alignment.
struct Aligned {
    bool matched = false;
    /// The heard words [from, to) it was aligned with; from == to when nothing was.
    std::size_t heard_from = 0;
    std::size_t heard_to = 0;
};

struct Alignment {
    std::vector<std::string> meant;  // CheckWords(meant)
    std::vector<std::string> heard;  // the heard words as compared (figures respelled, splits)
    std::vector<Aligned> aligned;    // one per meant word
};

Alignment Align(std::string_view meant, std::string_view heard, const Mishearings& mishearings);

/// Times for meant words from words with times, matched in order by key: {index, start, end}.
struct TimedIndex {
    std::size_t index = 0;
    double start = 0.0;
    double end = 0.0;
};
std::vector<TimedIndex> WordTimes(const std::vector<std::string>& meant, const std::vector<Word>& timed);

// --- words.cc: recognizer tokens to words ---

/// One recognizer token: its bytes as the model wrote them (a leading space starts a word) and
/// its time in seconds.
struct Token {
    std::string text;
    double start = 0.0;
    double end = 0.0;
};

/// Whether the text has a letter or digit in any script (not only punctuation and spaces).
bool HasLetterOrDigit(const std::string& text);

/// Joins sub-word tokens into words. A token that begins with a space begins a word; tokens
/// without one continue it ("Amer" + "icans" + ","). Words with no letter or digit, and
/// bracketed non-speech notes ("[BLANK_AUDIO]"), are dropped.
std::vector<Word> MergeTokens(const std::vector<Token>& tokens);

/// Makes word times usable: inside [0, duration], end >= start, and no word beginning before
/// the one before it ends (a small overlap is split at its middle).
void RepairTimes(std::vector<Word>* words, double duration);

// --- engines: one maker per engine, listed in engines.cc ---

std::unique_ptr<Recognizer> MakeWhisperCpp(const RecognizerOptions& options);

// --- models.cc ---

std::string Sha256Hex(std::string_view bytes);

}  // namespace stt::internal
