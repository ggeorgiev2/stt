# stt

Speech to text with word times, as a small C++ library and a command-line app, on
[whisper.cpp](https://github.com/ggml-org/whisper.cpp). It also checks a recording against the
text it was meant to say and reports each word that was not heard.

It runs on the machine, with no network service and no account: it takes audio and text in and
gives words and times out.

## Build and test

Needs Bazel (the version in `.bazelversion`, through bazelisk) and a C++20 compiler. Built and
tested on macOS on Apple Silicon and on Linux x86_64.

```bash
bazel build //:stt_cli
```

```bash
bazel test //...
```

The first build downloads whisper.cpp and libsamplerate, and the first test run downloads the
`tiny.en` model (78 MB), each pinned by SHA-256 in `MODULE.bazel`. `bazel test --config=nomodel //...`
runs only the tests that need no model.

## Publish a release

Push a version tag. `.github/workflows/release.yml` runs every test on macOS (arm64) and Linux
(x86_64), packs a tarball on each, and publishes the release when both have passed:

```bash
git tag -a v0.2.0 -m v0.2.0
git push origin v0.2.0
```

A tag that already has a release is refused.

### By hand

One host packs its own platform. Tag the commit, push the tag, then run the same command on
each machine that should attach a tarball (macOS and Linux) so they land on the same GitHub
Release:

```bash
git tag -a v0.1.0 -m v0.1.0
git push origin v0.1.0
bazel run -c opt //:publish_release
```

The tag is the single tag on `HEAD`. The working tree must be clean, and `origin` must already
have that tag pointing at `HEAD`. That builds `//:stt_cli` and `//:stt`, writes
`stt-v0.1.0-<os>-<arch>.tar.gz` and its `.sha256`, and creates the release or replaces that
platform's assets. The tarball is a prebuilt Bazel repository: `bin/stt_cli`,
`include/stt/stt.h`, `lib/libstt.a`, and a `BUILD.bazel` with `//:stt` and `//:stt_cli`.
`--dry-run` writes the files and prints the `http_archive` snippet without calling `gh`.
`--out-dir DIR` chooses where the files go. `--dry-run --tag v0.1.0` packs without reading git,
for a check that has no repository.

Another Bazel project can take `@stt` both as the library (`include/stt/stt.h`) and as
`@stt//:stt_cli`, as [tts](https://github.com/ggeorgiev2/tts) does. Paste the printed
`http_archive` or `archive_override` to use the release artifact.

## The app

```bash
bazel-bin/stt_cli fetch base.en
```

```bash
bazel-bin/stt_cli transcribe talk.mp3 --model base.en --vtt talk.vtt
```

```bash
bazel-bin/stt_cli check talk.wav --model base.en --text-file script.txt
```

`transcribe` reads WAV, MP3 or FLAC at any sample rate and channel count and writes JSON:

```json
{
  "text": "And so my fellow Americans, ...",
  "language": "en",
  "duration": 11.0,
  "words": [{"text": "And", "start": 0.32, "end": 0.5}, ...],
  "identity": {"engine": "whisper.cpp", "engine_version": "1.8.6", "model": "base.en",
               "model_sha256": "a03779c8...", "settings": "beam=5 ... threads=4"}
}
```

`--vtt FILE` also writes WebVTT, one cue per word, or grouped with `--vtt-max-chars N`.

`check` transcribes the audio, compares it with the meant text, and prints which meant words were
not heard, with the time of each. It exits 0 when every word was heard and 1 when some were not.
`--mishearings FILE` names words the recognizer is known to write another way, and how unusual
words are pronounced:

```json
{
  "mishearings": [{"said": "Nguyen go", "heard": "Wingo"}],
  "sounds_like": [{"word": "Xinhua", "as": "shinhwah"}]
}
```

`--times FILE` gives the meant words' own times (from a speech synthesizer, say), so that an
unheard word is cut where it was spoken. `check-text` does the same comparison on a transcript
already made, with no model and no audio. `--engine NAME` chooses the recognizer and
`stt engines` lists them; `stt help` lists every option.

## The library

One header, `include/stt/stt.h`, one target, `//:stt`. From another Bazel module:
`bazel_dep(name = "stt")` with a `local_path_override` or `git_override`, then depend on
`@stt//:stt`.

```cpp
#include <stt/stt.h>

auto recognizer = stt::MakeRecognizer({.model_path = stt::ModelPath("base.en")});
stt::Audio audio = stt::LoadAudio("talk.mp3");
stt::Transcript t = recognizer->Transcribe(audio);      // t.text, t.words[i].{text,start,end}
std::string vtt = stt::ToWebVtt(t);

stt::CheckOptions options;
options.mishearings = stt::Mishearings::FromJsonFile("mishearings.json");
stt::CheckResult r = stt::CheckAudio(*recognizer, audio, "the meant text", options);
for (const stt::Unheard& u : r.unheard) { /* u.index, u.word, u.start, u.end */ }
```

| Part | What it is |
| --- | --- |
| `Audio`, `LoadAudio`, `Resample`, `Cut` | A plain converter: a WAV, MP3 or FLAC file to mono float samples, resampled to what the engine wants (16 kHz for Whisper), and a stretch cut out for the check. Nothing else: no tracks, mixing, effects or writing of audio. |
| `Recognizer` | The interface: `Transcribe(audio, options)` and `GetIdentity()`. Another engine implements these two. |
| `RecognizerOptions`, `MakeRecognizer`, `Engines` | The choice of engine by name (`options.engine`, default `"whisper.cpp"`), its model and settings. whisper.cpp is the one engine now; another is one file that implements `Recognizer` and one line in `src/engines.cc`. |
| `Transcript`, `Word`, `Identity` | The result: text, words with start and end in seconds, and what produced it (engine, version, model, the model file's SHA-256, settings). |
| `KnownModels`, `FindModel`, `ModelPath`, `Sha256File` | The pinned models and where they are kept. |
| `ToJson`, `ToWebVtt` | Output. |
| `CheckText`, `CheckAudio`, `Mishearings`, `CheckResult` | The transcript check. |

A caller that keeps results can use `Identity` as its cache key: the same audio, model, beam
width and thread count give the same transcript.

## How the check decides

A meant word counts as heard when the recognizer wrote it, or wrote something that is the same
word in another form:

- case, punctuation, accents and hyphens do not count ("re-enter" and "reenter");
- numbers, money, years, ordinals and percentages in digits match their words
  ("$1,250" and "twelve hundred fifty dollars", "1999" and "nineteen ninety-nine", "3rd" and "third");
- British and American spellings, plurals, possessives and verb endings;
- two words written as one or one as two ("web site" and "website", "dot com" and ".com");
- names: a capitalized word matches what sounds like it (Double Metaphone, consonant skeleton
  and edit distance), since recognizers respell names freely;
- what the caller listed in `Mishearings`.

Words still unheard are then cut out of the audio with 0.4 s around them and transcribed on their
own, since a recognizer that had the sentence wrong often gets the words right: first each
stretch of words missed side by side, then any word that is still missing alone. A word heard
that way is reported under `reheard` and not under `unheard`.

The check is loose on purpose: it is there to catch a missing, extra or garbled word, not a
spelling. It will pass a name replaced by another that sounds alike. The tests marked
`KnownLimit` in `test/check_test.cc` record what it does not catch.

## Models

| Name | Size | Use |
| --- | --- | --- |
| `tiny.en` | 78 MB | tests |
| `base.en` | 148 MB | checking clear speech |
| `small.en` | 488 MB | |
| `large-v3-turbo` | 1.6 GB | transcription, any language |
| `large-v3` | 3.1 GB | transcription, any language, most accurate |

They are OpenAI's Whisper weights in ggml form from
`huggingface.co/ggerganov/whisper.cpp`, pinned to one revision and one SHA-256 each
(`src/models.cc`, and again in `MODULE.bazel` for Bazel targets `//models:<name>`). A model is
downloaded only by `stt fetch` or by a Bazel target that names it, never while transcribing.
The recognizer refuses a file named as a known model whose hash differs. Any other ggml Whisper
file works by path.

## Why it is built this way

**Bazel, with whisper.cpp compiled by plain `cc_library` rules.** Another
Bazel project can take the library as a module. `third_party/whisper_cpp.BUILD` lists the
whisper.cpp sources directly instead of running its CMake build through `rules_foreign_cc`. That
needs no CMake, builds in about a minute and a half, caches per file, and does not depend on how a
foreign-build rule behaves across Bazel versions. The cost: the file list has to be revisited when the whisper.cpp pin moves.

**CPU only.** No Metal, Core ML or Accelerate, so the result does not depend on the GPU or the
OS version. `base.en` transcribes 11 s of speech in about 1.5 s on an M-series Mac; `large-v3` on
CPU will be slow, and Metal is the first thing to add if long recordings matter.

**ggml's tinyBLAS kernels are compiled in** (`GGML_USE_LLAMAFILE`; whisper.cpp
leaves them off by default). They are plain C++ in the same source tree, so the point above still
holds. Without them `large-v3` took 23 s for an 8 s clip that takes 14 s with them.

**Four threads at most by default.** ggml's worker threads spin while they wait. Eight threads
on a Mac with four fast cores took 10 to 25 s for a clip that four threads did in 1.4 s.

**A new decoding state for every call.** whisper.cpp keeps values from one call in its state,
and a second transcription of the same audio through the same state gave different word times.

**Word times.** One token per segment (`max_len = 1`, `split_on_word`), tokens joined into words
by their leading space. A word ends at whisper.cpp's DTW time for its last token, which measured
against the waveform is where the token ends. It starts at the decoder's time where that is
believable and otherwise a usual word length before its end. DTW needs flash attention off:
whisper.cpp 1.8 turns flash attention on by default and then drops DTW with only a log line, so
this library turns it off. Without DTW, times in the 30-second windows after the first were
about a second early.

## Licences

stt itself has no licence file yet.

| Pulled in | Version | Licence | Used for |
| --- | --- | --- | --- |
| whisper.cpp with ggml | 1.8.6, commit `23ee0350` | MIT | recognition |
| miniaudio (from whisper.cpp's `examples/`) | 0.11.24 | public domain or MIT-0 | decoding WAV, MP3, FLAC |
| libsamplerate | 0.2.2 | BSD-2-Clause | resampling |
| nlohmann/json | 3.12.0 | MIT | JSON |
| Metaphone (Python package), ported to C++ in `src/double_metaphone.cc` | 0.6 | BSD-3-Clause, `third_party/licenses/Metaphone-LICENSE` | sound of names |
| GoogleTest | 1.17.0 | BSD-3-Clause | tests only |
| Whisper models in ggml form | revision `5359861c` | MIT | weights, downloaded, not in the repository |
| `samples/jfk.wav`, `jfk.mp3` from whisper.cpp | | public-domain recording | tests only, not in the repository |

`test/double_metaphone_cases.tsv` holds the Python package's output for 6,032 words, and the
port is tested against it. It also matched the package on all 234,524 words of the macOS
dictionary files.

## What is left out, and why

Left out for good, because it belongs to the caller:

- **Caches** of transcripts. `Identity` gives a caller what it needs for a key.
- **Audio editing** (tracks, mixing, muxing, effects). The converter does the one job a
  recognizer needs.
- **Chains of engines**, with fallbacks from one to another. That is how an application arranges
  engines, not recognition.
- **Anything about what the words mean.**
- **Paid network recognizers.** They need credentials and a network, and a caller that wants one
  can implement `Recognizer`.
- **A built-in list of mishearings.** Such pairs belong to a voice and a vocabulary; they go in
  the caller's mishearings file.
- **Speech-synthesizer markup** (phoneme links in the meant text). A caller strips it and passes
  the pronunciation as `sounds_like`.
- **A limit on how many words may go unheard.** The check reports; the caller decides.
- **YAML.** The mishearings file is JSON, which the library already reads.

Not yet, with what each would need:

- **Speaker diarization.** It could use sherpa-onnx on ONNX Runtime, a much larger build than
  everything here together. It should come as a separate target so that users of plain
  transcription do not pay for it.
- **Voice activity detection.** whisper.cpp has Silero VAD built in; it needs one more pinned
  model and matters for long recordings with silence.
- **Parakeet and other engines through sherpa-onnx.** The `Recognizer` interface and the
  choice by name are there for them; they come with the same ONNX Runtime build as diarization.
- **Metal or Accelerate.** See above.

## Known limits

- English is what was tested. Other languages transcribe (with a multilingual model), but the
  check's rules for numbers, spellings and inflections are English.
- Word starts are less exact than word ends, and `tiny.en` places ends up to 0.3 s late. Times
  are good enough to cut a word out with a margin or to time captions, not to edit on a
  consonant.
- The result depends on the thread count (sums are split across threads, and a last-bit
  difference can change the search), so the count is part of `Identity`.
- Audio is read whole into memory.
