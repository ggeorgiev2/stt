#include "stt/stt.h"

#define MA_NO_DEVICE_IO
#define MA_NO_THREADING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#include "miniaudio.h"

#include <samplerate.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace stt {

Audio LoadAudio(const std::string& path) {
    if (path.empty()) {
        throw std::runtime_error("LoadAudio: empty path");
    }
    if (!std::filesystem::exists(path)) {
        throw std::runtime_error("audio file not found: " + path);
    }
    // Float samples, one channel (miniaudio averages the channels), the file's own rate.
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 1, 0);
    ma_decoder decoder;
    if (ma_decoder_init_file(path.c_str(), &config, &decoder) != MA_SUCCESS) {
        throw std::runtime_error("cannot decode audio (WAV, MP3 and FLAC are read): " + path);
    }
    Audio audio;
    audio.sample_rate = static_cast<int>(decoder.outputSampleRate);
    std::vector<float> chunk(1 << 16);
    for (;;) {
        ma_uint64 read = 0;
        const ma_result result = ma_decoder_read_pcm_frames(&decoder, chunk.data(), chunk.size(), &read);
        audio.samples.insert(audio.samples.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(read));
        if (result != MA_SUCCESS || read == 0) {
            break;
        }
    }
    ma_decoder_uninit(&decoder);
    if (audio.sample_rate <= 0) {
        throw std::runtime_error("audio has no sample rate: " + path);
    }
    return audio;
}

Audio Resample(const Audio& audio, int sample_rate) {
    if (sample_rate <= 0 || audio.sample_rate <= 0) {
        throw std::runtime_error("Resample: sample rates must be positive");
    }
    if (audio.sample_rate == sample_rate || audio.samples.empty()) {
        Audio out = audio;
        out.sample_rate = sample_rate;
        return out;
    }
    SRC_DATA data{};
    data.data_in = audio.samples.data();
    data.input_frames = static_cast<long>(audio.samples.size());
    data.src_ratio = static_cast<double>(sample_rate) / audio.sample_rate;
    data.end_of_input = 1;
    Audio out;
    out.sample_rate = sample_rate;
    out.samples.resize(static_cast<std::size_t>(std::ceil(audio.samples.size() * data.src_ratio)) + 16);
    data.data_out = out.samples.data();
    data.output_frames = static_cast<long>(out.samples.size());
    const int error = src_simple(&data, SRC_SINC_BEST_QUALITY, 1);
    if (error != 0) {
        throw std::runtime_error(std::string("resampling failed: ") + src_strerror(error));
    }
    out.samples.resize(static_cast<std::size_t>(data.output_frames_gen));
    return out;
}

Audio Cut(const Audio& audio, double start, double end) {
    Audio out;
    out.sample_rate = audio.sample_rate;
    if (audio.sample_rate <= 0) {
        return out;
    }
    const auto n = static_cast<double>(audio.samples.size());
    const auto first = static_cast<std::size_t>(std::clamp(start * audio.sample_rate, 0.0, n));
    const auto last = static_cast<std::size_t>(std::clamp(end * audio.sample_rate, 0.0, n));
    if (last > first) {
        out.samples.assign(audio.samples.begin() + static_cast<std::ptrdiff_t>(first),
                           audio.samples.begin() + static_cast<std::ptrdiff_t>(last));
    }
    return out;
}

}  // namespace stt
