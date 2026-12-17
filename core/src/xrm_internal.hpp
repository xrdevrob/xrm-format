#pragma once

#include "xrm/xrm.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace xrm {

struct ZipEntryView {
    uint64_t lfh_offset = 0;
    uint64_t data_offset = 0; // Resolved lazily in streaming mode if data_offset == UINT64_MAX
    size_t   size = 0;
    bool     data_offset_known = false;
};

struct ZipArchive {
    std::vector<uint8_t> owned_storage;
    void*                mmap_ptr = nullptr;
    size_t               mmap_size = 0;
    const uint8_t*       data = nullptr;
    size_t               size = 0;

    // Optional byte-range streaming backend (for HTTP Range / remote .xrm playback)
    bool                 is_stream = false;
    uint64_t             stream_total_size = 0;
    xrm_read_range_fn    read_fn = nullptr;
    xrm_stream_close_fn  close_fn = nullptr;
    void*                stream_user_data = nullptr;
    mutable std::mutex   stream_mu;
    mutable std::unordered_map<std::string, std::unique_ptr<std::vector<uint8_t>>> stream_cache;

    mutable std::unordered_map<std::string, ZipEntryView> entries;

    ~ZipArchive();
    void release_resources();

    bool parse(const uint8_t* ptr, size_t len);
    bool parse_stream(uint64_t total_size,
                      xrm_read_range_fn rfn,
                      xrm_stream_close_fn cfn,
                      void* user_data);
    bool get_entry(const std::string& name, const uint8_t*& out_ptr, size_t& out_size) const;
    bool get_entry_range(const std::string& name, uint64_t& out_offset, size_t& out_size) const;
};

// Lightweight JSON DOM for manifest & chunks (zero external deps)
struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<JsonValue> arr;
    std::unordered_map<std::string, JsonValue> obj;

    const JsonValue* get(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = obj.find(key);
        return (it == obj.end()) ? nullptr : &it->second;
    }
    std::string as_string(const std::string& fallback = "") const {
        return (type == Type::String) ? str : fallback;
    }
    double as_number(double fallback = 0.0) const {
        return (type == Type::Number) ? num : fallback;
    }
    bool as_bool(bool fallback = false) const {
        return (type == Type::Bool) ? b : fallback;
    }
};

bool parse_json(const char* data, size_t size, JsonValue& out_val);

// Binary .lgt track
struct LightingTrack {
    bool valid = false;
    float fps = 24.0f;
    uint32_t frame_count = 0;
    uint8_t zones_top = 0;
    uint8_t zones_bottom = 0;
    uint8_t zones_left = 0;
    uint8_t zones_right = 0;
    uint8_t total_zones = 0;
    const uint8_t* payload = nullptr;
    size_t frame_stride = 0;

    bool parse(const uint8_t* data, size_t size);
    bool sample(double pts_ms, xrm_lighting_sample_t& out_sample) const;
};

// Binary .afp audio-fingerprint index
struct AfpLandmark {
    uint32_t hash;
    uint32_t time_ms;
};

struct AudioFpIndex {
    bool valid = false;
    uint16_t sample_rate_hz = 16000;
    uint16_t fft_size = 1024;
    uint16_t hop_size = 512;
    uint32_t duration_ms = 0;
    std::vector<AfpLandmark> landmarks; // Sorted by hash

    bool parse(const uint8_t* data, size_t size);
};

// Extract constellation landmarks from 16kHz mono PCM
std::vector<AfpLandmark> extract_audio_landmarks(const float* samples_16khz, size_t count);

// Match query landmarks against sorted reference index; returns best offset (ref_ms - query_ms)
struct AfpMatchResult {
    bool matched = false;
    double offset_ms = 0.0;
    uint32_t votes = 0;
    float confidence = 0.0f;
};

AfpMatchResult match_audio_landmarks(const AudioFpIndex& index,
                                     const std::vector<AfpLandmark>& query);

struct Keyframe {
    uint32_t t_ms = 0;
    xrm_vec3_t pos{0, 0, 0};
    float scale = 1.0f;
};

struct TimelineEvent {
    std::string id;
    std::string asset_id;
    std::string effect_name;
    std::string spz_uri;
    xrm_event_type_t type = XRM_EVENT_UNKNOWN;
    xrm_anchor_t anchor = XRM_ANCHOR_SCREEN_FRAME;
    uint32_t start_ms = 0;
    uint32_t end_ms = 0;
    xrm_vec3_t local_pos{0, 0, 0};
    xrm_vec3_t velocity{0, -0.5f, 0};
    xrm_rgb_t  color{180, 215, 255};
    float density = 0.5f;
    float turbulence = 0.25f;
    float step_inside_scale = 4.0f;
    float scale = 1.0f;
    float intensity = 1.0f;
    float passthrough_opacity = 1.0f;
    bool has_palm_trigger = false;
    float trigger_max_dist_m = 0.8f;
    std::vector<Keyframe> keyframes;
};

struct HapticCue {
    uint32_t    start_ms = 0;
    uint32_t    duration_ms = 120;
    float       intensity = 0.5f;
    std::string source;
};

struct ChunkData {
    std::string id;
    uint32_t start_ms = 0;
    uint32_t end_ms = 0;
    std::vector<std::string> preload_assets;
    std::vector<TimelineEvent> events;
};

// Room-anchor resolver
xrm_vec3_t resolve_anchor_position(const xrm_room_state_t& room,
                                   xrm_anchor_t anchor,
                                   xrm_vec3_t local_pos);

} // namespace xrm

struct xrm_pack_t {
    xrm::ZipArchive archive;
    xrm_pack_info_t info{};
    xrm::LightingTrack lighting;
    xrm::AudioFpIndex audio_fp;
    std::vector<xrm::HapticCue> haptics;
    std::vector<std::string> preload_uris;
    std::vector<xrm::ChunkData> chunks;
};
