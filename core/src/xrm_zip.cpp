#include "xrm_internal.hpp"

#include <algorithm>
#include <cstring>

#if !defined(_WIN32)
#include <sys/mman.h>
#endif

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

constexpr uint32_t kZipEocdSig = 0x06054B50u;
constexpr uint32_t kZipCdSig   = 0x02014B50u;
constexpr uint32_t kZipLfhSig  = 0x04034B50u;

bool find_eocd_in_tail(const uint8_t* tail, size_t tail_len, size_t& out_pos) {
    if (!tail || tail_len < 22) return false;
    const size_t min_pos = (tail_len > 65557) ? (tail_len - 65557) : 0;
    for (size_t pos = tail_len - 22;; --pos) {
        if (read_u32_le(tail + pos) == kZipEocdSig) {
            const uint16_t comment_len = read_u16_le(tail + pos + 20);
            if (pos + 22 + comment_len == tail_len) {
                out_pos = pos;
                return true;
            }
        }
        if (pos == min_pos) break;
    }
    return false;
}

} // namespace

ZipArchive::~ZipArchive() {
    release_resources();
}

void ZipArchive::release_resources() {
    if (close_fn) {
        close_fn(stream_user_data);
        close_fn = nullptr;
        stream_user_data = nullptr;
    }
    read_fn = nullptr;
    is_stream = false;
    stream_total_size = 0;
    stream_cache.clear();
#if !defined(_WIN32)
    if (mmap_ptr && mmap_size > 0) {
        munmap(mmap_ptr, mmap_size);
    }
#endif
    mmap_ptr = nullptr;
    mmap_size = 0;
    owned_storage.clear();
    data = nullptr;
    size = 0;
    entries.clear();
}

bool ZipArchive::parse(const uint8_t* ptr, size_t len) {
    entries.clear();
    data = ptr;
    size = len;
    is_stream = false;
    if (!ptr || len < 22) {
        return false;
    }

    size_t eocd_pos = 0;
    if (!find_eocd_in_tail(ptr, len, eocd_pos)) {
        return false;
    }

    const uint16_t entry_count = read_u16_le(ptr + eocd_pos + 10);
    const uint32_t cd_size     = read_u32_le(ptr + eocd_pos + 12);
    const uint32_t cd_offset   = read_u32_le(ptr + eocd_pos + 16);
    if (static_cast<size_t>(cd_offset) + cd_size > len) {
        return false;
    }

    size_t cursor = cd_offset;
    for (uint16_t i = 0; i < entry_count; ++i) {
        if (cursor + 46 > len || read_u32_le(ptr + cursor) != kZipCdSig) {
            return false;
        }
        const uint16_t method      = read_u16_le(ptr + cursor + 10);
        const uint32_t comp_size   = read_u32_le(ptr + cursor + 20);
        const uint32_t uncomp_size = read_u32_le(ptr + cursor + 24);
        const uint16_t name_len    = read_u16_le(ptr + cursor + 28);
        const uint16_t extra_len   = read_u16_le(ptr + cursor + 30);
        const uint16_t cmt_len     = read_u16_le(ptr + cursor + 32);
        const uint32_t lfh_offset  = read_u32_le(ptr + cursor + 42);

        if (cursor + 46 + name_len + extra_len + cmt_len > len) {
            return false;
        }

        std::string name(reinterpret_cast<const char*>(ptr + cursor + 46), name_len);
        cursor += 46 + name_len + extra_len + cmt_len;

        if (!name.empty() && name.back() == '/') {
            continue;
        }
        // .xrm requires ZIP_STORED (method 0) for zero-copy & range streaming
        if (method != 0 || comp_size != uncomp_size) {
            return false;
        }
        if (static_cast<size_t>(lfh_offset) + 30 > len ||
            read_u32_le(ptr + lfh_offset) != kZipLfhSig) {
            return false;
        }
        const uint16_t lfh_name_len  = read_u16_le(ptr + lfh_offset + 26);
        const uint16_t lfh_extra_len = read_u16_le(ptr + lfh_offset + 28);
        const size_t data_offset = static_cast<size_t>(lfh_offset) + 30 + lfh_name_len + lfh_extra_len;
        if (data_offset + uncomp_size > len) {
            return false;
        }

        entries.emplace(std::move(name), ZipEntryView{lfh_offset, data_offset, uncomp_size, true});
    }

    return true;
}

bool ZipArchive::parse_stream(uint64_t total_size,
                              xrm_read_range_fn rfn,
                              xrm_stream_close_fn cfn,
                              void* user_data) {
    release_resources();
    if (!rfn || total_size < 22) {
        if (cfn) cfn(user_data);
        return false;
    }

    is_stream         = true;
    stream_total_size = total_size;
    read_fn           = rfn;
    close_fn          = cfn;
    stream_user_data  = user_data;

    // Fetch up to 64 KiB tail to find EOCD (and often the entire Central Directory in 1 round-trip!)
    const size_t tail_len = static_cast<size_t>(std::min<uint64_t>(total_size, 65557u));
    const uint64_t tail_off = total_size - tail_len;
    std::vector<uint8_t> tail(tail_len);
    if (read_fn(stream_user_data, tail_off, tail.data(), tail_len) != tail_len) {
        release_resources();
        return false;
    }

    size_t eocd_pos = 0;
    if (!find_eocd_in_tail(tail.data(), tail.size(), eocd_pos)) {
        release_resources();
        return false;
    }

    const uint16_t entry_count = read_u16_le(tail.data() + eocd_pos + 10);
    const uint32_t cd_size     = read_u32_le(tail.data() + eocd_pos + 12);
    const uint64_t cd_offset   = read_u32_le(tail.data() + eocd_pos + 16);
    if (cd_offset + cd_size > total_size) {
        release_resources();
        return false;
    }

    std::vector<uint8_t> cd_buf;
    const uint8_t* cd_ptr = nullptr;
    if (cd_offset >= tail_off && (cd_offset - tail_off) + cd_size <= tail.size()) {
        cd_ptr = tail.data() + static_cast<size_t>(cd_offset - tail_off);
    } else {
        cd_buf.resize(cd_size);
        if (read_fn(stream_user_data, cd_offset, cd_buf.data(), cd_size) != cd_size) {
            release_resources();
            return false;
        }
        cd_ptr = cd_buf.data();
    }

    size_t cursor = 0;
    for (uint16_t i = 0; i < entry_count; ++i) {
        if (cursor + 46 > cd_size || read_u32_le(cd_ptr + cursor) != kZipCdSig) {
            release_resources();
            return false;
        }
        const uint16_t method      = read_u16_le(cd_ptr + cursor + 10);
        const uint32_t comp_size   = read_u32_le(cd_ptr + cursor + 20);
        const uint32_t uncomp_size = read_u32_le(cd_ptr + cursor + 24);
        const uint16_t name_len    = read_u16_le(cd_ptr + cursor + 28);
        const uint16_t extra_len   = read_u16_le(cd_ptr + cursor + 30);
        const uint16_t cmt_len     = read_u16_le(cd_ptr + cursor + 32);
        const uint32_t lfh_offset  = read_u32_le(cd_ptr + cursor + 42);

        if (cursor + 46 + name_len + extra_len + cmt_len > cd_size) {
            release_resources();
            return false;
        }

        std::string name(reinterpret_cast<const char*>(cd_ptr + cursor + 46), name_len);
        cursor += 46 + name_len + extra_len + cmt_len;

        if (!name.empty() && name.back() == '/') {
            continue;
        }
        if (method != 0 || comp_size != uncomp_size) {
            release_resources();
            return false;
        }
        if (static_cast<uint64_t>(lfh_offset) + 30 > total_size) {
            release_resources();
            return false;
        }

        entries.emplace(std::move(name), ZipEntryView{lfh_offset, 0, uncomp_size, false});
    }

    return true;
}

bool ZipArchive::get_entry_range(const std::string& name, uint64_t& out_offset, size_t& out_size) const {
    auto it = entries.find(name);
    if (it == entries.end()) {
        return false;
    }
    if (!is_stream) {
        out_offset = it->second.data_offset;
        out_size   = it->second.size;
        return true;
    }

    std::lock_guard<std::mutex> lock(stream_mu);
    auto& view = it->second;
    if (!view.data_offset_known) {
        uint8_t lfh[30]{};
        if (read_fn(stream_user_data, view.lfh_offset, lfh, sizeof(lfh)) != sizeof(lfh)) {
            return false;
        }
        if (read_u32_le(lfh) != kZipLfhSig) {
            return false;
        }
        const uint16_t lfh_name_len  = read_u16_le(lfh + 26);
        const uint16_t lfh_extra_len = read_u16_le(lfh + 28);
        const uint64_t data_off = view.lfh_offset + 30u + lfh_name_len + lfh_extra_len;
        if (data_off + view.size > stream_total_size) {
            return false;
        }
        view.data_offset = data_off;
        view.data_offset_known = true;
    }
    out_offset = view.data_offset;
    out_size   = view.size;
    return true;
}

bool ZipArchive::get_entry(const std::string& name, const uint8_t*& out_ptr, size_t& out_size) const {
    auto it = entries.find(name);
    if (it == entries.end()) {
        return false;
    }
    if (!is_stream) {
        out_ptr  = data + it->second.data_offset;
        out_size = it->second.size;
        return true;
    }

    {
        std::lock_guard<std::mutex> lock(stream_mu);
        auto cit = stream_cache.find(name);
        if (cit != stream_cache.end()) {
            out_ptr  = cit->second->data();
            out_size = cit->second->size();
            return true;
        }
    }

    uint64_t data_off = 0;
    size_t entry_sz = 0;
    if (!get_entry_range(name, data_off, entry_sz)) {
        return false;
    }

    auto buf = std::make_unique<std::vector<uint8_t>>(entry_sz);
    if (entry_sz > 0) {
        std::lock_guard<std::mutex> lock(stream_mu);
        if (read_fn(stream_user_data, data_off, buf->data(), entry_sz) != entry_sz) {
            return false;
        }
    }

    std::lock_guard<std::mutex> lock(stream_mu);
    auto [ins_it, inserted] = stream_cache.emplace(name, std::move(buf));
    (void)inserted;
    out_ptr  = ins_it->second->data();
    out_size = ins_it->second->size();
    return true;
}

} // namespace xrm
