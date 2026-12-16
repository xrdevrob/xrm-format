#include "xrm_internal.hpp"

#include <algorithm>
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

constexpr uint32_t kZipEocdSig = 0x06054B50u;
constexpr uint32_t kZipCdSig   = 0x02014B50u;
constexpr uint32_t kZipLfhSig  = 0x04034B50u;

} // namespace

bool ZipArchive::parse(const uint8_t* ptr, size_t len) {
    entries.clear();
    data = ptr;
    size = len;
    if (!ptr || len < 22) {
        return false;
    }

    // Search backwards for End of Central Directory (max comment size 65535)
    const size_t min_pos = (len > 65557) ? (len - 65557) : 0;
    size_t eocd_pos = len;
    for (size_t pos = len - 22;; --pos) {
        if (read_u32_le(ptr + pos) == kZipEocdSig) {
            const uint16_t comment_len = read_u16_le(ptr + pos + 20);
            if (pos + 22 + comment_len == len) {
                eocd_pos = pos;
                break;
            }
        }
        if (pos == min_pos) break;
    }
    if (eocd_pos == len) {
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

        // Directories end with '/'
        if (!name.empty() && name.back() == '/') {
            continue;
        }
        // .xrm requires ZIP_STORED (method 0) for zero-copy streaming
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

        entries.emplace(std::move(name), ZipEntryView{data_offset, uncomp_size});
    }

    return true;
}

bool ZipArchive::get_entry(const std::string& name, const uint8_t*& out_ptr, size_t& out_size) const {
    auto it = entries.find(name);
    if (it == entries.end()) {
        return false;
    }
    out_ptr = data + it->second.offset;
    out_size = it->second.size;
    return true;
}

} // namespace xrm
