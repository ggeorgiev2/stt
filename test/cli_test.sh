#!/bin/bash
# The command-line tool end to end, with the pinned tiny.en model and whisper.cpp's JFK clip.
set -euo pipefail

stt="$TEST_SRCDIR/_main/stt_cli"
model="$TEST_SRCDIR/$STT_TEST_MODEL"
clip="$TEST_SRCDIR/$STT_TEST_JFK_WAV"
out="$TEST_TMPDIR"

fail() {
    echo "cli_test: $*" >&2
    exit 1
}

# transcribe: JSON to a file, WebVTT beside it.
"$stt" transcribe "$clip" --model "$model" --json "$out/jfk.json" --vtt "$out/jfk.vtt" --vtt-max-chars 40
grep -q '"text": "[Aa]nd so,\{0,1\} my fellow Americans' "$out/jfk.json" || fail "transcript text: $(head -3 "$out/jfk.json")"
grep -q '"model": "tiny.en"' "$out/jfk.json" || fail "identity"
[ "$(grep -c '"start":' "$out/jfk.json")" = 22 ] || fail "expected 22 words"
[ "$(head -1 "$out/jfk.vtt")" = "WEBVTT" ] || fail "vtt header"
grep -q -- '-->' "$out/jfk.vtt" || fail "vtt cues"

# transcribe: JSON on standard output by default.
"$stt" transcribe "$clip" --model "$model" | grep -q '"words": \[' || fail "JSON on stdout"

# check: the speech as it is passes with status 0.
"$stt" check "$clip" --model "$model" --json "$out/ok.json" \
    --text "And so, my fellow Americans, ask not what your country can do for you, ask what you can do for your country." \
    || fail "check refused the right text"
grep -q '"ok": true' "$out/ok.json" || fail "ok.json"

# check: a deliberately wrong word is reported, with status 1.
set +e
"$stt" check "$clip" --model "$model" --json "$out/wrong.json" 2> "$out/wrong.err" \
    --text "And so, my fellow Americans, ask not what your country can do for you, ask what you can do for your planet."
status=$?
set -e
[ "$status" = 1 ] || fail "check exit status $status for a wrong word"
grep -q '"word": "planet."' "$out/wrong.json" || fail "wrong.json: $(cat "$out/wrong.json")"
grep -q 'not heard: planet.' "$out/wrong.err" || fail "wrong.err"

# check-text: no model.
set +e
"$stt" check-text --text "The doctor saw the marks." --heard "The dog saw the marks." > "$out/text.json" 2>/dev/null
status=$?
set -e
[ "$status" = 1 ] || fail "check-text exit status $status"
grep -q '"word": "doctor"' "$out/text.json" || fail "check-text"

# A mishearings file clears a listed word.
echo '{"mishearings": [{"said": "doctor", "heard": "dog"}]}' > "$out/m.json"
"$stt" check-text --text "The doctor saw the marks." --heard "The dog saw the marks." --mishearings "$out/m.json" > /dev/null \
    || fail "mishearings file"

# models and usage errors.
"$stt" models --models-dir "$out" | grep -q 'base.en .* absent' || fail "models"
set +e
"$stt" transcribe "$clip" --model base.en --models-dir "$out" 2> "$out/missing.err"
status=$?
set -e
[ "$status" = 2 ] || fail "missing model exit status $status"
grep -q 'stt fetch base.en' "$out/missing.err" || fail "missing model message"
set +e
"$stt" frobnicate 2>/dev/null
[ $? = 2 ] || fail "unknown command"
"$stt" transcribe /no/such.wav --model "$model" 2>/dev/null
[ $? = 2 ] || fail "missing audio"
set -e

echo "cli_test: ok"
