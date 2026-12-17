#include "xrm_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace xrm {

namespace {

void copy_str(char* dst, size_t cap, const std::string& src) {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

xrm_anchor_t parse_anchor(const std::string& s) {
    if (s == "screen_frame")  return XRM_ANCHOR_SCREEN_FRAME;
    if (s == "screen_wall")   return XRM_ANCHOR_SCREEN_WALL;
    if (s == "nearest_floor") return XRM_ANCHOR_FLOOR;
    if (s == "ceiling")       return XRM_ANCHOR_CEILING;
    if (s == "room_bounds")   return XRM_ANCHOR_ROOM_BOUNDS;
    if (s == "viewer_head")   return XRM_ANCHOR_VIEWER_HEAD;
    if (s == "viewer_palm")   return XRM_ANCHOR_VIEWER_PALM;
    return XRM_ANCHOR_SCREEN_FRAME;
}

xrm_event_type_t parse_event_type(const std::string& s) {
    if (s == "room_shader")            return XRM_EVENT_ROOM_SHADER;
    if (s == "entity_spawn")           return XRM_EVENT_ENTITY_SPAWN;
    if (s == "breakout_entity")        return XRM_EVENT_ENTITY_SPAWN;
    if (s == "environment_transition") return XRM_EVENT_ENVIRONMENT_TRANSITION;
    if (s == "haptic")                 return XRM_EVENT_HAPTIC;
    if (s == "atmospheric_field")      return XRM_EVENT_ATMOSPHERIC_FIELD;
    if (s == "surface_projection")     return XRM_EVENT_SURFACE_PROJECTION;
    if (s == "portal_world")           return XRM_EVENT_PORTAL_WORLD;
    return XRM_EVENT_UNKNOWN;
}

bool parse_haptics_json(const uint8_t* ptr, size_t size, std::vector<HapticCue>& out_haptics) {
    JsonValue root;
    if (!parse_json(reinterpret_cast<const char*>(ptr), size, root)) return false;
    auto* events = root.get("events");
    if (!events || events->type != JsonValue::Type::Array) return false;
    for (const auto& ev : events->arr) {
        HapticCue cue{};
        if (auto* v = ev.get("t_ms"))        cue.start_ms    = static_cast<uint32_t>(v->as_number());
        else if (auto* v = ev.get("start_ms")) cue.start_ms  = static_cast<uint32_t>(v->as_number());
        if (auto* v = ev.get("duration_ms")) cue.duration_ms = std::max<uint32_t>(20u, static_cast<uint32_t>(v->as_number(150.0)));
        if (auto* v = ev.get("intensity"))   cue.intensity   = std::clamp(static_cast<float>(v->as_number(0.5)), 0.0f, 1.0f);
        if (auto* v = ev.get("source"))      cue.source      = v->as_string("auto_bass");
        out_haptics.push_back(std::move(cue));
    }
    std::sort(out_haptics.begin(), out_haptics.end(),
              [](const HapticCue& a, const HapticCue& b) { return a.start_ms < b.start_ms; });
    return !out_haptics.empty();
}

bool parse_chunk_json(const uint8_t* ptr, size_t size, ChunkData& out_chunk) {
    JsonValue root;
    if (!parse_json(reinterpret_cast<const char*>(ptr), size, root)) return false;

    if (auto* pre = root.get("preload_assets"); pre && pre->type == JsonValue::Type::Array) {
        for (const auto& item : pre->arr) {
            const std::string uri = item.as_string();
            if (!uri.empty()) out_chunk.preload_assets.push_back(uri);
        }
    }

    if (auto* events = root.get("events"); events && events->type == JsonValue::Type::Array) {
        for (const auto& ev_val : events->arr) {
            TimelineEvent ev;
            if (auto* v = ev_val.get("id"))       ev.id = v->as_string();
            if (auto* v = ev_val.get("asset_id")) ev.asset_id = v->as_string();
            if (auto* v = ev_val.get("type"))     ev.type = parse_event_type(v->as_string());
            if (auto* v = ev_val.get("anchor"))   ev.anchor = parse_anchor(v->as_string());
            if (auto* v = ev_val.get("start_ms")) ev.start_ms = static_cast<uint32_t>(v->as_number());
            if (auto* v = ev_val.get("end_ms"))   ev.end_ms = static_cast<uint32_t>(v->as_number());

            if (auto* params = ev_val.get("params")) {
                if (auto* v = params->get("effect"))              ev.effect_name = v->as_string();
                if (auto* v = params->get("preset"))              ev.effect_name = v->as_string();
                if (auto* v = params->get("sprite_kind"))         ev.effect_name = v->as_string();
                if (auto* v = params->get("spz_uri"))             ev.spz_uri = v->as_string();
                if (auto* v = params->get("intensity"))           ev.intensity = static_cast<float>(v->as_number(1.0));
                if (auto* v = params->get("density"))             ev.density = static_cast<float>(v->as_number(0.5));
                if (auto* v = params->get("turbulence"))          ev.turbulence = static_cast<float>(v->as_number(0.25));
                if (auto* v = params->get("step_inside_scale"))   ev.step_inside_scale = static_cast<float>(v->as_number(4.0));
                if (auto* v = params->get("passthrough_opacity")) ev.passthrough_opacity = static_cast<float>(v->as_number(1.0));
                if (auto* uv = params->get("origin_screen_uv"); uv && uv->type == JsonValue::Type::Array && uv->arr.size() >= 2) {
                    ev.local_pos.x = static_cast<float>(uv->arr[0].as_number());
                    ev.local_pos.y = static_cast<float>(uv->arr[1].as_number());
                }
                if (auto* vel = params->get("velocity"); vel && vel->type == JsonValue::Type::Array && vel->arr.size() >= 3) {
                    ev.velocity.x = static_cast<float>(vel->arr[0].as_number());
                    ev.velocity.y = static_cast<float>(vel->arr[1].as_number());
                    ev.velocity.z = static_cast<float>(vel->arr[2].as_number());
                }
                if (auto* col = params->get("color_rgb"); col && col->type == JsonValue::Type::Array && col->arr.size() >= 3) {
                    ev.color.r = static_cast<uint8_t>(std::clamp(col->arr[0].as_number(180.0), 0.0, 255.0));
                    ev.color.g = static_cast<uint8_t>(std::clamp(col->arr[1].as_number(215.0), 0.0, 255.0));
                    ev.color.b = static_cast<uint8_t>(std::clamp(col->arr[2].as_number(255.0), 0.0, 255.0));
                }
            }

            if (auto* kfs = ev_val.get("keyframes"); kfs && kfs->type == JsonValue::Type::Array) {
                for (const auto& kf_val : kfs->arr) {
                    Keyframe kf;
                    if (auto* v = kf_val.get("t_ms"))  kf.t_ms = static_cast<uint32_t>(v->as_number());
                    if (auto* v = kf_val.get("scale")) kf.scale = static_cast<float>(v->as_number(1.0));
                    if (auto* p = kf_val.get("pos"); p && p->type == JsonValue::Type::Array && p->arr.size() >= 3) {
                        kf.pos.x = static_cast<float>(p->arr[0].as_number());
                        kf.pos.y = static_cast<float>(p->arr[1].as_number());
                        kf.pos.z = static_cast<float>(p->arr[2].as_number());
                    }
                    ev.keyframes.push_back(kf);
                }
            }

            if (auto* inter = ev_val.get("interaction")) {
                if (auto* t = inter->get("trigger"); t && t->as_string() == "viewer_palm_open") {
                    ev.has_palm_trigger = true;
                }
                if (auto* d = inter->get("max_distance_m")) {
                    ev.trigger_max_dist_m = static_cast<float>(d->as_number(0.8));
                }
            }

            out_chunk.events.push_back(std::move(ev));
        }
    }
    return true;
}

bool load_pack_internal(xrm_pack_t* pack, xrm_error_t* out_err) {
    const uint8_t* m_ptr = nullptr;
    size_t m_size = 0;
    if (!pack->archive.get_entry("manifest.json", m_ptr, m_size)) {
        if (out_err) *out_err = XRM_ERR_BAD_MANIFEST;
        return false;
    }

    JsonValue manifest;
    if (!parse_json(reinterpret_cast<const char*>(m_ptr), m_size, manifest)) {
        if (out_err) *out_err = XRM_ERR_BAD_MANIFEST;
        return false;
    }

    if (auto* v = manifest.get("id"))    copy_str(pack->info.id, XRM_ID_MAX_LEN, v->as_string());
    if (auto* v = manifest.get("title")) copy_str(pack->info.title, XRM_ID_MAX_LEN, v->as_string());

    if (auto* media = manifest.get("media")) {
        if (auto* v = media->get("duration_ms")) pack->info.duration_ms = static_cast<uint32_t>(v->as_number());
        if (auto* v = media->get("nominal_fps")) pack->info.nominal_fps = static_cast<float>(v->as_number(24.0));
        if (auto* hz = media->get("recommended_refresh_hz")) {
            if (auto* v = hz->get("visionos"))  pack->info.rec_hz_visionos  = static_cast<uint16_t>(v->as_number(96));
            if (auto* v = hz->get("quest"))     pack->info.rec_hz_quest     = static_cast<uint16_t>(v->as_number(72));
            if (auto* v = hz->get("androidxr")) pack->info.rec_hz_androidxr = static_cast<uint16_t>(v->as_number(72));
            if (auto* v = hz->get("pico"))      pack->info.rec_hz_pico      = static_cast<uint16_t>(v->as_number(72));
        }
        if (auto* afp = media->get("audio_fingerprint")) {
            const uint8_t* ptr = nullptr;
            size_t sz = 0;
            if (pack->archive.get_entry(afp->as_string(), ptr, sz)) {
                pack->info.has_audio_fp = pack->audio_fp.parse(ptr, sz);
            }
        }
    }

    if (auto* gt = manifest.get("global_tracks")) {
        if (auto* lgt = gt->get("lighting")) {
            if (auto* uri = lgt->get("uri")) {
                const uint8_t* ptr = nullptr;
                size_t sz = 0;
                if (pack->archive.get_entry(uri->as_string(), ptr, sz)) {
                    pack->info.has_lighting = pack->lighting.parse(ptr, sz);
                }
            }
        }
        if (auto* hap = gt->get("haptics")) {
            if (auto* uri = hap->get("uri")) {
                const uint8_t* ptr = nullptr;
                size_t sz = 0;
                if (pack->archive.get_entry(uri->as_string(), ptr, sz)) {
                    pack->info.has_haptics = parse_haptics_json(ptr, sz, pack->haptics);
                }
            }
        }
    }

    auto add_preload = [&](const std::string& uri) {
        if (uri.empty()) return;
        if (std::find(pack->preload_uris.begin(), pack->preload_uris.end(), uri) == pack->preload_uris.end()) {
            pack->preload_uris.push_back(uri);
        }
    };

    if (auto* chunks = manifest.get("chunks"); chunks && chunks->type == JsonValue::Type::Array) {
        for (const auto& c : chunks->arr) {
            ChunkData cd;
            if (auto* v = c.get("id"))       cd.id = v->as_string();
            if (auto* v = c.get("start_ms")) cd.start_ms = static_cast<uint32_t>(v->as_number());
            if (auto* v = c.get("end_ms"))   cd.end_ms = static_cast<uint32_t>(v->as_number());
            if (auto* uri = c.get("uri")) {
                const uint8_t* ptr = nullptr;
                size_t sz = 0;
                if (pack->archive.get_entry(uri->as_string(), ptr, sz)) {
                    parse_chunk_json(ptr, sz, cd);
                }
            }
            for (const auto& u : cd.preload_assets) add_preload(u);
            for (const auto& ev : cd.events) {
                if (!ev.spz_uri.empty()) add_preload(ev.spz_uri);
                if (ev.type == XRM_EVENT_ENTITY_SPAWN && !ev.asset_id.empty()) {
                    const std::string cands[3] = {
                        "assets/openxr/" + ev.asset_id + ".glb",
                        "props/" + ev.asset_id + ".glb",
                        ev.asset_id
                    };
                    for (const auto& cand : cands) {
                        uint64_t off = 0;
                        size_t esz = 0;
                        if (pack->archive.get_entry_range(cand, off, esz)) {
                            add_preload(cand);
                            break;
                        }
                    }
                }
            }
            pack->chunks.push_back(std::move(cd));
        }
        pack->info.chunk_count = static_cast<uint32_t>(pack->chunks.size());
    }
    pack->info.preload_asset_count = static_cast<uint32_t>(pack->preload_uris.size());

    if (out_err) *out_err = XRM_OK;
    return true;
}

} // namespace

} // namespace xrm

struct xrm_engine_t {
    const xrm_pack_t* pack = nullptr;
    xrm_room_state_t  room{};

    // Master PLL sync clock
    xrm_sync_state_t sync_state = XRM_SYNC_UNLOCKED;
    double           anchor_pts_ms = 0.0;
    double           anchor_dev_ms = 0.0;
    double           clock_rate = 1.0; // Estimated TV/device crystal ratio [0.998..1.002]
    bool             is_playing = false;
    float            last_confidence = 0.0f;
    uint32_t         last_votes = 0;

    // Silence hysteresis & channel-change unlock detection for real-TV mode
    double           consecutive_silence_ms = 0.0;
    double           unmatched_audio_ms = 0.0;

    // Rolling 4-second 16kHz mic buffer for real-TV audio-fingerprint sync
    static constexpr size_t kMicWindowSamples = 16000 * 4;
    std::vector<float> mic_buf;
    double             mic_window_end_dev_ms = 0.0;
};

extern "C" {

xrm_pack_t* xrm_pack_open_file(const char* path, xrm_error_t* out_err) {
    if (!path) {
        if (out_err) *out_err = XRM_ERR_INVALID_ARG;
        return nullptr;
    }

    auto* pack = new xrm_pack_t();

#if !defined(_WIN32)
    const int fd = ::open(path, O_RDONLY);
    if (fd >= 0) {
        struct stat st{};
        if (::fstat(fd, &st) == 0 && st.st_size > 0) {
            const size_t sz = static_cast<size_t>(st.st_size);
            void* mapped = ::mmap(nullptr, sz, PROT_READ, MAP_PRIVATE, fd, 0);
            ::close(fd);
            if (mapped != MAP_FAILED) {
                pack->archive.mmap_ptr  = mapped;
                pack->archive.mmap_size = sz;
                if (!pack->archive.parse(static_cast<const uint8_t*>(mapped), sz)) {
                    delete pack;
                    if (out_err) *out_err = XRM_ERR_BAD_ARCHIVE;
                    return nullptr;
                }
                if (!xrm::load_pack_internal(pack, out_err)) {
                    delete pack;
                    return nullptr;
                }
                return pack;
            }
        } else {
            ::close(fd);
        }
    }
#endif

    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        delete pack;
        if (out_err) *out_err = XRM_ERR_IO;
        return nullptr;
    }
    const auto sz = ifs.tellg();
    if (sz <= 0) {
        delete pack;
        if (out_err) *out_err = XRM_ERR_BAD_ARCHIVE;
        return nullptr;
    }
    ifs.seekg(0, std::ios::beg);

    pack->archive.owned_storage.resize(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(pack->archive.owned_storage.data()), sz)) {
        delete pack;
        if (out_err) *out_err = XRM_ERR_IO;
        return nullptr;
    }

    if (!pack->archive.parse(pack->archive.owned_storage.data(), pack->archive.owned_storage.size())) {
        delete pack;
        if (out_err) *out_err = XRM_ERR_BAD_ARCHIVE;
        return nullptr;
    }

    if (!xrm::load_pack_internal(pack, out_err)) {
        delete pack;
        return nullptr;
    }
    return pack;
}

xrm_pack_t* xrm_pack_open_memory(const uint8_t* data, size_t size, xrm_error_t* out_err) {
    if (!data || size == 0) {
        if (out_err) *out_err = XRM_ERR_INVALID_ARG;
        return nullptr;
    }
    auto* pack = new xrm_pack_t();
    if (!pack->archive.parse(data, size)) {
        delete pack;
        if (out_err) *out_err = XRM_ERR_BAD_ARCHIVE;
        return nullptr;
    }
    if (!xrm::load_pack_internal(pack, out_err)) {
        delete pack;
        return nullptr;
    }
    return pack;
}

xrm_pack_t* xrm_pack_open_stream(uint64_t total_size,
                                 xrm_read_range_fn read_fn,
                                 xrm_stream_close_fn close_fn,
                                 void* user_data,
                                 xrm_error_t* out_err) {
    if (!read_fn || total_size < 22) {
        if (close_fn) close_fn(user_data);
        if (out_err) *out_err = XRM_ERR_INVALID_ARG;
        return nullptr;
    }
    auto* pack = new xrm_pack_t();
    if (!pack->archive.parse_stream(total_size, read_fn, close_fn, user_data)) {
        delete pack;
        if (out_err) *out_err = XRM_ERR_BAD_ARCHIVE;
        return nullptr;
    }
    if (!xrm::load_pack_internal(pack, out_err)) {
        delete pack;
        return nullptr;
    }
    return pack;
}

void xrm_pack_close(xrm_pack_t* pack) {
    delete pack;
}

xrm_error_t xrm_pack_get_info(const xrm_pack_t* pack, xrm_pack_info_t* out_info) {
    if (!pack || !out_info) return XRM_ERR_INVALID_ARG;
    *out_info = pack->info;
    return XRM_OK;
}

xrm_error_t xrm_pack_get_entry(const xrm_pack_t* pack, const char* entry_path,
                               const uint8_t** out_ptr, size_t* out_size) {
    if (!pack || !entry_path || !out_ptr || !out_size) return XRM_ERR_INVALID_ARG;
    if (!pack->archive.get_entry(entry_path, *out_ptr, *out_size)) {
        return XRM_ERR_NOT_FOUND;
    }
    return XRM_OK;
}

xrm_error_t xrm_pack_get_entry_range(const xrm_pack_t* pack, const char* entry_path,
                                     uint64_t* out_offset, size_t* out_size) {
    if (!pack || !entry_path || !out_offset || !out_size) return XRM_ERR_INVALID_ARG;
    if (!pack->archive.get_entry_range(entry_path, *out_offset, *out_size)) {
        return XRM_ERR_NOT_FOUND;
    }
    return XRM_OK;
}

const char* xrm_pack_get_preload_uri(const xrm_pack_t* pack, uint32_t index) {
    if (!pack || index >= pack->preload_uris.size()) return nullptr;
    return pack->preload_uris[index].c_str();
}

xrm_engine_t* xrm_engine_create(const xrm_pack_t* pack) {
    if (!pack) return nullptr;
    auto* eng = new xrm_engine_t();
    eng->pack = pack;
    // Sensible default virtual screen 2.5m ahead of seated viewer
    eng->room.screen.center   = {0.0f, 1.3f, -2.5f};
    eng->room.screen.right    = {1.0f, 0.0f, 0.0f};
    eng->room.screen.up       = {0.0f, 1.0f, 0.0f};
    eng->room.screen.normal   = {0.0f, 0.0f, 1.0f};
    eng->room.screen.width_m  = 2.6f;
    eng->room.screen.height_m = 1.46f;
    eng->room.floor_y_m       = 0.0f;
    eng->room.ceiling_y_m     = 2.6f;
    eng->room.viewer_head_pos = {0.0f, 1.25f, 0.0f};
    eng->room.viewer_head_forward = {0.0f, 0.0f, -1.0f};
    eng->mic_buf.reserve(xrm_engine_t::kMicWindowSamples * 2);
    return eng;
}

void xrm_engine_destroy(xrm_engine_t* eng) {
    delete eng;
}

void xrm_engine_set_room(xrm_engine_t* eng, const xrm_room_state_t* room) {
    if (!eng || !room) return;
    eng->room = *room;
}

void xrm_engine_set_direct_pts(xrm_engine_t* eng, double pts_ms, double device_time_ms, bool is_playing) {
    if (!eng) return;
    eng->anchor_pts_ms = pts_ms;
    eng->anchor_dev_ms = device_time_ms;
    eng->clock_rate    = 1.0;
    eng->is_playing    = is_playing;
    eng->sync_state    = is_playing ? XRM_SYNC_LOCKED : XRM_SYNC_PAUSED;
    eng->last_confidence = 1.0f;
    eng->consecutive_silence_ms = 0.0;
    eng->unmatched_audio_ms = 0.0;
}

bool xrm_engine_push_mic_pcm(xrm_engine_t* eng, const float* samples_16khz, size_t sample_count,
                             double device_time_ms, xrm_sync_status_t* out_status) {
    if (!eng || !samples_16khz || sample_count == 0 || !eng->pack->audio_fp.valid) {
        return false;
    }

    const double chunk_dur_ms = static_cast<double>(sample_count) * 1000.0 / 16000.0;

    // Check RMS energy to detect silence / paused TV
    double sum_sq = 0.0;
    for (size_t i = 0; i < sample_count; ++i) {
        sum_sq += static_cast<double>(samples_16khz[i]) * static_cast<double>(samples_16khz[i]);
    }
    const double rms = std::sqrt(sum_sq / static_cast<double>(sample_count));

    eng->mic_buf.insert(eng->mic_buf.end(), samples_16khz, samples_16khz + sample_count);
    if (eng->mic_buf.size() > xrm_engine_t::kMicWindowSamples) {
        const size_t excess = eng->mic_buf.size() - xrm_engine_t::kMicWindowSamples;
        eng->mic_buf.erase(eng->mic_buf.begin(), eng->mic_buf.begin() + static_cast<std::ptrdiff_t>(excess));
    }
    eng->mic_window_end_dev_ms = device_time_ms;

    if (rms < 0.002) {
        eng->consecutive_silence_ms += chunk_dur_ms;
        // Require >= 450ms cumulative silence before pausing (avoids flickering on 250ms dialogue beats)
        if (eng->sync_state == XRM_SYNC_LOCKED && eng->consecutive_silence_ms >= 450.0) {
            eng->anchor_pts_ms = eng->anchor_pts_ms + (device_time_ms - eng->anchor_dev_ms) * eng->clock_rate;
            eng->anchor_dev_ms = device_time_ms;
            eng->is_playing = false;
            eng->sync_state = XRM_SYNC_PAUSED;
        }
        if (out_status) {
            xrm_engine_get_sync_status(eng, device_time_ms, out_status);
            if (eng->sync_state == XRM_SYNC_PAUSED) {
                out_status->confidence = 0.0f;
                out_status->matched_votes = 0;
            }
        }
        return false;
    }

    eng->consecutive_silence_ms = 0.0;

    // Need at least 2.0 seconds of audio before attempting fingerprint match
    if (eng->mic_buf.size() < 16000 * 2) {
        if (eng->sync_state == XRM_SYNC_UNLOCKED) {
            eng->sync_state = XRM_SYNC_LOCKING;
        }
        if (out_status) {
            xrm_engine_get_sync_status(eng, device_time_ms, out_status);
        }
        return false;
    }

    const auto query = xrm::extract_audio_landmarks(eng->mic_buf.data(), eng->mic_buf.size());
    const auto match = xrm::match_audio_landmarks(eng->pack->audio_fp, query);

    if (match.matched) {
        eng->unmatched_audio_ms = 0.0;
        // offset_ms is movie PTS at the start of mic_buf; advance by mic_buf duration to get PTS at device_time_ms
        const double window_dur_ms = static_cast<double>(eng->mic_buf.size()) * 1000.0 / 16000.0;
        const double measured_pts_ms = match.offset_ms + window_dur_ms;

        if (eng->sync_state == XRM_SYNC_LOCKED) {
            const double prev_anchor_pts = eng->anchor_pts_ms;
            const double dt_dev = std::max(1.0, device_time_ms - eng->anchor_dev_ms);
            const double predicted_pts_ms = prev_anchor_pts + dt_dev * eng->clock_rate;
            const double err_ms = measured_pts_ms - predicted_pts_ms;
            if (std::fabs(err_ms) < 400.0) {
                // Smooth PLL phase correction + gentle clock-rate drift tracking (±2000 ppm cap)
                eng->anchor_pts_ms = predicted_pts_ms + 0.25 * err_ms;
                if (dt_dev >= 200.0) {
                    const double inst_rate = std::clamp((measured_pts_ms - prev_anchor_pts) / dt_dev,
                                                        0.998, 1.002);
                    eng->clock_rate = std::clamp(eng->clock_rate * 0.92 + inst_rate * 0.08, 0.998, 1.002);
                }
            } else {
                // Seek / chapter skip detected — hard lock immediately and reset crystal skew estimate
                eng->anchor_pts_ms = measured_pts_ms;
                eng->clock_rate    = 1.0;
            }
        } else {
            eng->anchor_pts_ms = measured_pts_ms;
            eng->clock_rate    = 1.0;
        }

        eng->anchor_dev_ms   = device_time_ms;
        eng->is_playing      = true;
        eng->sync_state      = XRM_SYNC_LOCKED;
        eng->last_confidence = match.confidence;
        eng->last_votes      = match.votes;
    } else if (eng->sync_state == XRM_SYNC_LOCKED) {
        eng->unmatched_audio_ms += chunk_dur_ms;
        if (eng->unmatched_audio_ms > 12000.0) {
            eng->last_confidence = std::max(0.0f, eng->last_confidence * 0.85f);
        }
        if (eng->unmatched_audio_ms > 30000.0) {
            // TV likely switched channels/content — drop lock cleanly so stale overlays fade out
            eng->is_playing      = false;
            eng->sync_state      = XRM_SYNC_UNLOCKED;
            eng->last_confidence = 0.0f;
            eng->last_votes      = 0;
        }
    }

    if (out_status) {
        xrm_engine_get_sync_status(eng, device_time_ms, out_status);
    }
    return match.matched;
}

void xrm_engine_get_sync_status(const xrm_engine_t* eng, double device_time_ms,
                                xrm_sync_status_t* out_status) {
    if (!out_status) return;
    std::memset(out_status, 0, sizeof(xrm_sync_status_t));
    if (!eng) return;

    double pts_ms = eng->anchor_pts_ms;
    if (eng->is_playing && eng->sync_state == XRM_SYNC_LOCKED) {
        pts_ms += (device_time_ms - eng->anchor_dev_ms) * eng->clock_rate;
    }
    if (pts_ms < 0.0) pts_ms = 0.0;

    out_status->state            = eng->sync_state;
    out_status->estimated_pts_ms = pts_ms;
    out_status->confidence       = eng->last_confidence;
    out_status->matched_votes    = eng->last_votes;
}

void xrm_engine_reset_sync(xrm_engine_t* eng) {
    if (!eng) return;
    eng->sync_state             = XRM_SYNC_UNLOCKED;
    eng->anchor_pts_ms          = 0.0;
    eng->anchor_dev_ms          = 0.0;
    eng->clock_rate             = 1.0;
    eng->is_playing             = false;
    eng->last_confidence        = 0.0f;
    eng->last_votes             = 0;
    eng->consecutive_silence_ms = 0.0;
    eng->unmatched_audio_ms     = 0.0;
    eng->mic_buf.clear();
}

void xrm_engine_tick(xrm_engine_t* eng, double device_time_ms, xrm_frame_output_t* out_frame) {
    if (!eng || !out_frame) return;
    std::memset(out_frame, 0, sizeof(xrm_frame_output_t));

    double pts_ms = eng->anchor_pts_ms;
    if (eng->is_playing && eng->sync_state == XRM_SYNC_LOCKED) {
        pts_ms += (device_time_ms - eng->anchor_dev_ms) * eng->clock_rate;
    }
    if (pts_ms < 0.0) pts_ms = 0.0;

    out_frame->pts_ms     = pts_ms;
    out_frame->sync_state = eng->sync_state;

    // Tier 1: Zero-alloc Ambilight sampling
    if (eng->pack->lighting.valid) {
        out_frame->has_lighting = eng->pack->lighting.sample(pts_ms, out_frame->lighting);
    }

    // Tier 1: Global tactile haptic cues (tracks/haptics.json)
    if (!eng->pack->haptics.empty()) {
        for (size_t i = 0; i < eng->pack->haptics.size(); ++i) {
            const auto& hc = eng->pack->haptics[i];
            if (static_cast<double>(hc.start_ms) > pts_ms) break;
            const uint32_t end_ms = hc.start_ms + hc.duration_ms;
            if (pts_ms <= static_cast<double>(end_ms) && out_frame->active_event_count < XRM_MAX_ACTIVE_EVENTS) {
                auto& dst = out_frame->active_events[out_frame->active_event_count++];
                xrm::copy_str(dst.id, XRM_ID_MAX_LEN, "haptic_" + std::to_string(i));
                xrm::copy_str(dst.effect_name, XRM_ID_MAX_LEN, hc.source);
                dst.type       = XRM_EVENT_HAPTIC;
                dst.anchor     = XRM_ANCHOR_VIEWER_PALM;
                dst.start_ms   = hc.start_ms;
                dst.end_ms     = end_ms;
                dst.progress   = static_cast<float>(std::clamp((pts_ms - hc.start_ms) / std::max(1.0, static_cast<double>(hc.duration_ms)), 0.0, 1.0));
                dst.intensity  = hc.intensity;
                dst.passthrough_opacity = 1.0f;
            }
        }
    }

    // Tier 2 & 3: Active timeline events & room-anchor resolution
    for (const auto& chunk : eng->pack->chunks) {
        if (pts_ms < static_cast<double>(chunk.start_ms) || pts_ms > static_cast<double>(chunk.end_ms)) {
            continue;
        }
        for (const auto& ev : chunk.events) {
            if (out_frame->active_event_count >= XRM_MAX_ACTIVE_EVENTS) break;
            if (pts_ms < static_cast<double>(ev.start_ms) || pts_ms > static_cast<double>(ev.end_ms)) {
                continue;
            }

            auto& dst = out_frame->active_events[out_frame->active_event_count++];
            xrm::copy_str(dst.id, XRM_ID_MAX_LEN, ev.id);
            xrm::copy_str(dst.asset_id, XRM_ID_MAX_LEN, ev.asset_id);
            xrm::copy_str(dst.effect_name, XRM_ID_MAX_LEN, ev.effect_name);
            xrm::copy_str(dst.spz_uri, XRM_URI_MAX_LEN, ev.spz_uri);
            dst.type              = ev.type;
            dst.anchor            = ev.anchor;
            dst.start_ms          = ev.start_ms;
            dst.end_ms            = ev.end_ms;
            dst.velocity          = ev.velocity;
            dst.color             = ev.color;
            dst.density           = ev.density;
            dst.turbulence        = ev.turbulence;
            dst.step_inside_scale = ev.step_inside_scale;

            const double dur = std::max(1.0, static_cast<double>(ev.end_ms - ev.start_ms));
            dst.progress = static_cast<float>(std::clamp((pts_ms - ev.start_ms) / dur, 0.0, 1.0));

            // Interpolate keyframes if present
            xrm_vec3_t local_pos = ev.local_pos;
            float scale = ev.scale;
            if (!ev.keyframes.empty()) {
                local_pos = ev.keyframes.front().pos;
                scale     = ev.keyframes.front().scale;
                for (size_t k = 0; k + 1 < ev.keyframes.size(); ++k) {
                    const auto& a = ev.keyframes[k];
                    const auto& b = ev.keyframes[k + 1];
                    if (pts_ms >= a.t_ms && pts_ms <= b.t_ms) {
                        const float t = (b.t_ms > a.t_ms)
                            ? static_cast<float>((pts_ms - a.t_ms) / static_cast<double>(b.t_ms - a.t_ms))
                            : 0.0f;
                        local_pos = {
                            a.pos.x + (b.pos.x - a.pos.x) * t,
                            a.pos.y + (b.pos.y - a.pos.y) * t,
                            a.pos.z + (b.pos.z - a.pos.z) * t
                        };
                        scale = a.scale + (b.scale - a.scale) * t;
                        break;
                    } else if (pts_ms > b.t_ms) {
                        local_pos = b.pos;
                        scale     = b.scale;
                    }
                }
            }

            dst.world_pos           = xrm::resolve_anchor_position(eng->room, ev.anchor, local_pos);
            dst.scale               = scale;
            dst.intensity           = ev.intensity;
            dst.passthrough_opacity = ev.passthrough_opacity;

            // Evaluate optional hand/palm trigger
            dst.interaction_active = false;
            if (ev.has_palm_trigger && eng->room.viewer_palm_open) {
                const float dx = dst.world_pos.x - eng->room.viewer_palm_pos.x;
                const float dy = dst.world_pos.y - eng->room.viewer_palm_pos.y;
                const float dz = dst.world_pos.z - eng->room.viewer_palm_pos.z;
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dist <= ev.trigger_max_dist_m) {
                    dst.interaction_active = true;
                    dst.world_pos = eng->room.viewer_palm_pos;
                }
            }
        }
    }
}

} // extern "C"
