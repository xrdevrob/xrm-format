#include "xrm_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstring>
#include <fstream>

namespace xrm {

namespace {

constexpr uint16_t kSampleRate = 16000;
constexpr uint16_t kFftSize    = 1024;
constexpr uint16_t kHopSize    = 512; // 32ms per frame
constexpr float    kPi         = 3.14159265358979323846f;

// 6 logarithmic frequency bands spanning ~156Hz to ~5500Hz (robust to TV speakers & room noise)
constexpr std::array<std::pair<int, int>, 6> kBands = {{
    {10, 22},   // ~156 - 344 Hz
    {22, 40},   // ~344 - 625 Hz
    {40, 72},   // ~625 - 1125 Hz
    {72, 128},  // ~1125 - 2000 Hz
    {128, 220}, // ~2000 - 3437 Hz
    {220, 352}  // ~3437 - 5500 Hz
}};

struct SpectralPeak {
    uint32_t frame;
    uint16_t bin;
    float    mag;
};

void fft_radix2(std::array<std::complex<float>, kFftSize>& a) {
    // Bit-reversal permutation
    for (size_t i = 1, j = 0; i < kFftSize; ++i) {
        size_t bit = kFftSize >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(a[i], a[j]);
        }
    }
    // Cooley-Tukey butterflies
    for (size_t len = 2; len <= kFftSize; len <<= 1) {
        const float ang = -2.0f * kPi / static_cast<float>(len);
        const std::complex<float> wlen(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < kFftSize; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            const size_t half = len >> 1;
            for (size_t j = 0; j < half; ++j) {
                const auto u = a[i + j];
                const auto v = a[i + j + half] * w;
                a[i + j]        = u + v;
                a[i + j + half] = u - v;
                w *= wlen;
            }
        }
    }
}

inline uint32_t pack_hash(uint16_t f1, uint16_t f2, uint16_t dt) {
    return ((static_cast<uint32_t>(f1) & 0x3FFu) << 22) |
           ((static_cast<uint32_t>(f2) & 0x3FFu) << 12) |
           (static_cast<uint32_t>(dt) & 0xFFFu);
}

inline uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void write_u16_le(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

inline void write_u32_le(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

} // namespace

std::vector<AfpLandmark> extract_audio_landmarks(const float* samples_16khz, size_t count) {
    std::vector<AfpLandmark> landmarks;
    if (!samples_16khz || count < kFftSize) {
        return landmarks;
    }

    // Precompute Hann window
    std::array<float, kFftSize> hann{};
    for (size_t i = 0; i < kFftSize; ++i) {
        hann[i] = 0.5f * (1.0f - std::cos(2.0f * kPi * static_cast<float>(i) / static_cast<float>(kFftSize - 1)));
    }

    const size_t num_frames = (count - kFftSize) / kHopSize + 1;
    std::vector<std::array<float, kFftSize / 2>> spec(num_frames);
    std::array<std::complex<float>, kFftSize> buf{};

    for (size_t f = 0; f < num_frames; ++f) {
        const float* frame_ptr = samples_16khz + f * kHopSize;
        for (size_t i = 0; i < kFftSize; ++i) {
            buf[i] = std::complex<float>(frame_ptr[i] * hann[i], 0.0f);
        }
        fft_radix2(buf);
        for (size_t b = 0; b < kFftSize / 2; ++b) {
            const float mag = std::abs(buf[b]);
            spec[f][b] = std::log1p(mag);
        }
    }

    // Pick band peaks that are local maxima over a 3-frame temporal window
    std::vector<SpectralPeak> peaks;
    peaks.reserve(num_frames * 3);

    for (size_t f = 1; f + 1 < num_frames; ++f) {
        // Compute frame spectral mean to ignore near-silence
        float band_avg = 0.0f;
        for (int b = 10; b < 352; ++b) {
            band_avg += spec[f][static_cast<size_t>(b)];
        }
        band_avg /= 342.0f;
        if (band_avg < 0.05f) continue;

        for (const auto& [b_lo, b_hi] : kBands) {
            int best_bin = -1;
            float best_val = band_avg * 1.45f;
            for (int b = b_lo; b < b_hi; ++b) {
                const float v = spec[f][static_cast<size_t>(b)];
                if (v > best_val &&
                    v >= spec[f - 1][static_cast<size_t>(b)] &&
                    v >= spec[f + 1][static_cast<size_t>(b)] &&
                    v >= spec[f][static_cast<size_t>(b - 1)] &&
                    v >= spec[f][static_cast<size_t>(b + 1)]) {
                    best_val = v;
                    best_bin = b;
                }
            }
            if (best_bin >= 0) {
                peaks.push_back(SpectralPeak{static_cast<uint32_t>(f), static_cast<uint16_t>(best_bin), best_val});
            }
        }
    }

    // Pair anchor peaks with targets in dt ∈ [2, 48] frames (~64ms - 1.54s)
    constexpr uint32_t kMinDt = 2;
    constexpr uint32_t kMaxDt = 48;
    constexpr size_t   kFanOut = 5;

    landmarks.reserve(peaks.size() * kFanOut);
    for (size_t i = 0; i < peaks.size(); ++i) {
        size_t paired = 0;
        for (size_t j = i + 1; j < peaks.size() && paired < kFanOut; ++j) {
            const uint32_t dt = peaks[j].frame - peaks[i].frame;
            if (dt < kMinDt) continue;
            if (dt > kMaxDt) break;
            const uint32_t hash = pack_hash(peaks[i].bin, peaks[j].bin, static_cast<uint16_t>(dt));
            const uint32_t time_ms = static_cast<uint32_t>(
                std::lround(static_cast<double>(peaks[i].frame) * kHopSize * 1000.0 / kSampleRate));
            landmarks.push_back(AfpLandmark{hash, time_ms});
            ++paired;
        }
    }

    return landmarks;
}

bool AudioFpIndex::parse(const uint8_t* data, size_t size) {
    valid = false;
    landmarks.clear();
    if (!data || size < 24) return false;
    if (std::memcmp(data, "XRMA", 4) != 0) return false;

    const uint16_t version = read_u16_le(data + 4);
    if (version != 1) return false;

    sample_rate_hz = read_u16_le(data + 6);
    fft_size       = read_u16_le(data + 8);
    hop_size       = read_u16_le(data + 10);
    duration_ms    = read_u32_le(data + 12);
    const uint32_t count = read_u32_le(data + 16);

    if (24 + static_cast<size_t>(count) * 8 > size) {
        return false;
    }

    landmarks.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* p = data + 24 + static_cast<size_t>(i) * 8;
        landmarks[i].hash    = read_u32_le(p);
        landmarks[i].time_ms = read_u32_le(p + 4);
    }

    valid = true;
    return true;
}

AfpMatchResult match_audio_landmarks(const AudioFpIndex& index,
                                     const std::vector<AfpLandmark>& query) {
    AfpMatchResult res{};
    if (!index.valid || index.landmarks.empty() || query.empty()) {
        return res;
    }

    // Quantize candidate offsets into 64ms histogram bins
    constexpr int32_t kBinMs = 64;
    std::unordered_map<int32_t, std::vector<int32_t>> bins;
    bins.reserve(query.size() * 2);

    for (const auto& q : query) {
        auto it = std::lower_bound(
            index.landmarks.begin(), index.landmarks.end(), q.hash,
            [](const AfpLandmark& lm, uint32_t h) { return lm.hash < h; });

        size_t hits_for_hash = 0;
        while (it != index.landmarks.end() && it->hash == q.hash && hits_for_hash < 16) {
            const int32_t offset_ms = static_cast<int32_t>(it->time_ms) - static_cast<int32_t>(q.time_ms);
            const int32_t bin_id = static_cast<int32_t>(std::floor(static_cast<double>(offset_ms) / kBinMs));
            bins[bin_id].push_back(offset_ms);
            ++it;
            ++hits_for_hash;
        }
    }

    if (bins.empty()) {
        return res;
    }

    // Score each bin including its ±1 immediate neighbors to avoid bin-edge splitting
    int32_t best_bin = 0;
    uint32_t best_score = 0;
    uint32_t second_score = 0;

    for (const auto& [bin_id, vec] : bins) {
        uint32_t score = static_cast<uint32_t>(vec.size());
        if (auto it_l = bins.find(bin_id - 1); it_l != bins.end()) {
            score += static_cast<uint32_t>(it_l->second.size());
        }
        if (auto it_r = bins.find(bin_id + 1); it_r != bins.end()) {
            score += static_cast<uint32_t>(it_r->second.size());
        }
        if (score > best_score) {
            second_score = best_score;
            best_score = score;
            best_bin = bin_id;
        } else if (score > second_score && std::abs(bin_id - best_bin) > 2) {
            second_score = score;
        }
    }

    if (best_score < 6) {
        return res;
    }

    // Gather all offsets in best_bin ± 1 and take exact median for sub-frame precision
    std::vector<int32_t> cluster;
    for (int32_t d = -1; d <= 1; ++d) {
        if (auto it = bins.find(best_bin + d); it != bins.end()) {
            cluster.insert(cluster.end(), it->second.begin(), it->second.end());
        }
    }
    std::sort(cluster.begin(), cluster.end());
    const int32_t median_offset = cluster[cluster.size() / 2];

    const float snr = (second_score > 0)
        ? static_cast<float>(best_score) / static_cast<float>(second_score)
        : static_cast<float>(best_score);

    res.matched = (snr >= 1.5f);
    res.offset_ms = static_cast<double>(median_offset);
    res.votes = best_score;
    res.confidence = std::clamp((snr - 1.0f) / 4.0f, 0.0f, 1.0f);
    return res;
}

} // namespace xrm

extern "C" xrm_error_t xrm_afp_build_to_file(const float* samples_16khz, size_t sample_count,
                                             uint32_t duration_ms, const char* out_afp_path,
                                             uint32_t* out_landmark_count) {
    if (!samples_16khz || sample_count < 1024 || !out_afp_path) {
        return XRM_ERR_INVALID_ARG;
    }

    auto landmarks = xrm::extract_audio_landmarks(samples_16khz, sample_count);
    std::sort(landmarks.begin(), landmarks.end(), [](const xrm::AfpLandmark& a, const xrm::AfpLandmark& b) {
        if (a.hash != b.hash) return a.hash < b.hash;
        return a.time_ms < b.time_ms;
    });

    std::vector<uint8_t> out;
    out.reserve(24 + landmarks.size() * 8);
    out.push_back('X'); out.push_back('R'); out.push_back('M'); out.push_back('A');
    xrm::write_u16_le(out, 1);     // version
    xrm::write_u16_le(out, 16000); // sample_rate_hz
    xrm::write_u16_le(out, 1024);  // fft_size
    xrm::write_u16_le(out, 512);   // hop_size
    xrm::write_u32_le(out, duration_ms);
    xrm::write_u32_le(out, static_cast<uint32_t>(landmarks.size()));
    xrm::write_u32_le(out, 0);     // reserved

    for (const auto& lm : landmarks) {
        xrm::write_u32_le(out, lm.hash);
        xrm::write_u32_le(out, lm.time_ms);
    }

    std::ofstream ofs(out_afp_path, std::ios::binary);
    if (!ofs) return XRM_ERR_IO;
    ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!ofs) return XRM_ERR_IO;

    if (out_landmark_count) {
        *out_landmark_count = static_cast<uint32_t>(landmarks.size());
    }
    return XRM_OK;
}
