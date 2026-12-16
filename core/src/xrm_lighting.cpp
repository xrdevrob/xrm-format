#include "xrm_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace xrm {

namespace {

inline uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline float read_f32_le(const uint8_t* p) {
    const uint32_t bits = read_u32_le(p);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(float));
    return f;
}

inline uint8_t lerp_u8(uint8_t a, uint8_t b, float t) {
    const float v = static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * t;
    return static_cast<uint8_t>(std::clamp(std::lround(v), 0L, 255L));
}

} // namespace

bool LightingTrack::parse(const uint8_t* data, size_t size) {
    valid = false;
    if (!data || size < 24) return false;
    if (std::memcmp(data, "XRML", 4) != 0) return false;

    const uint16_t version = read_u16_le(data + 4);
    if (version != 1) return false;

    fps          = read_f32_le(data + 8);
    frame_count  = read_u32_le(data + 12);
    zones_top    = data[16];
    zones_bottom = data[17];
    zones_left   = data[18];
    zones_right  = data[19];

    const uint32_t total = static_cast<uint32_t>(zones_top) + zones_bottom + zones_left + zones_right;
    if (fps <= 0.0f || frame_count == 0 || total == 0 || total > XRM_MAX_LIGHTING_ZONES) {
        return false;
    }
    total_zones = static_cast<uint8_t>(total);
    frame_stride = static_cast<size_t>(total_zones) * 3 + 2;

    if (24 + frame_stride * frame_count > size) {
        return false;
    }

    payload = data + 24;
    valid = true;
    return true;
}

bool LightingTrack::sample(double pts_ms, xrm_lighting_sample_t& out_sample) const {
    if (!valid || !payload || frame_count == 0) return false;

    const double frame_f = std::max(0.0, (pts_ms / 1000.0) * static_cast<double>(fps));
    uint32_t idx0 = static_cast<uint32_t>(std::floor(frame_f));
    uint32_t idx1 = idx0 + 1;
    float frac = static_cast<float>(frame_f - static_cast<double>(idx0));

    if (idx0 >= frame_count - 1) {
        idx0 = frame_count - 1;
        idx1 = frame_count - 1;
        frac = 0.0f;
    }

    const uint8_t* f0 = payload + static_cast<size_t>(idx0) * frame_stride;
    const uint8_t* f1 = payload + static_cast<size_t>(idx1) * frame_stride;

    out_sample.zones_top    = zones_top;
    out_sample.zones_bottom = zones_bottom;
    out_sample.zones_left   = zones_left;
    out_sample.zones_right  = zones_right;
    out_sample.total_zones  = total_zones;

    for (uint8_t z = 0; z < total_zones; ++z) {
        const size_t off = static_cast<size_t>(z) * 3;
        out_sample.zones[z].r = lerp_u8(f0[off + 0], f1[off + 0], frac);
        out_sample.zones[z].g = lerp_u8(f0[off + 1], f1[off + 1], frac);
        out_sample.zones[z].b = lerp_u8(f0[off + 2], f1[off + 2], frac);
    }

    const size_t meta_off = static_cast<size_t>(total_zones) * 3;
    out_sample.avg_luma    = lerp_u8(f0[meta_off + 0], f1[meta_off + 0], frac);
    out_sample.bass_energy = lerp_u8(f0[meta_off + 1], f1[meta_off + 1], frac);
    return true;
}

} // namespace xrm
