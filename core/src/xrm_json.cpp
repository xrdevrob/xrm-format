#include "xrm_internal.hpp"

#include <cctype>
#include <cstdlib>

namespace xrm {

namespace {

class JsonParser {
public:
    JsonParser(const char* data, size_t size) : p_(data), end_(data + size) {}

    bool parse(JsonValue& out) {
        skip_ws();
        if (!parse_value(out)) return false;
        skip_ws();
        return p_ == end_;
    }

private:
    const char* p_;
    const char* end_;

    void skip_ws() {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) {
            ++p_;
        }
    }

    bool parse_value(JsonValue& out) {
        skip_ws();
        if (p_ >= end_) return false;
        const char c = *p_;
        if (c == '{') return parse_object(out);
        if (c == '[') return parse_array(out);
        if (c == '"') {
            out.type = JsonValue::Type::String;
            return parse_string(out.str);
        }
        if (c == 't' && end_ - p_ >= 4 && std::string(p_, 4) == "true") {
            p_ += 4;
            out.type = JsonValue::Type::Bool;
            out.b = true;
            return true;
        }
        if (c == 'f' && end_ - p_ >= 5 && std::string(p_, 5) == "false") {
            p_ += 5;
            out.type = JsonValue::Type::Bool;
            out.b = false;
            return true;
        }
        if (c == 'n' && end_ - p_ >= 4 && std::string(p_, 4) == "null") {
            p_ += 4;
            out.type = JsonValue::Type::Null;
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parse_number(out);
        }
        return false;
    }

    bool parse_string(std::string& out) {
        if (p_ >= end_ || *p_ != '"') return false;
        ++p_;
        out.clear();
        while (p_ < end_) {
            const char c = *p_++;
            if (c == '"') return true;
            if (c == '\\') {
                if (p_ >= end_) return false;
                const char esc = *p_++;
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    default:   out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_number(JsonValue& out) {
        const char* start = p_;
        if (*p_ == '-') ++p_;
        while (p_ < end_ && std::isdigit(static_cast<unsigned char>(*p_))) ++p_;
        if (p_ < end_ && *p_ == '.') {
            ++p_;
            while (p_ < end_ && std::isdigit(static_cast<unsigned char>(*p_))) ++p_;
        }
        if (p_ < end_ && (*p_ == 'e' || *p_ == 'E')) {
            ++p_;
            if (p_ < end_ && (*p_ == '+' || *p_ == '-')) ++p_;
            while (p_ < end_ && std::isdigit(static_cast<unsigned char>(*p_))) ++p_;
        }
        std::string token(start, p_);
        char* endptr = nullptr;
        out.num = std::strtod(token.c_str(), &endptr);
        if (endptr != token.c_str() + token.size()) return false;
        out.type = JsonValue::Type::Number;
        return true;
    }

    bool parse_array(JsonValue& out) {
        ++p_; // '['
        out.type = JsonValue::Type::Array;
        out.arr.clear();
        skip_ws();
        if (p_ < end_ && *p_ == ']') {
            ++p_;
            return true;
        }
        while (p_ < end_) {
            JsonValue elem;
            if (!parse_value(elem)) return false;
            out.arr.push_back(std::move(elem));
            skip_ws();
            if (p_ < end_ && *p_ == ',') {
                ++p_;
                continue;
            }
            if (p_ < end_ && *p_ == ']') {
                ++p_;
                return true;
            }
            return false;
        }
        return false;
    }

    bool parse_object(JsonValue& out) {
        ++p_; // '{'
        out.type = JsonValue::Type::Object;
        out.obj.clear();
        skip_ws();
        if (p_ < end_ && *p_ == '}') {
            ++p_;
            return true;
        }
        while (p_ < end_) {
            skip_ws();
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (p_ >= end_ || *p_ != ':') return false;
            ++p_;
            JsonValue val;
            if (!parse_value(val)) return false;
            out.obj.emplace(std::move(key), std::move(val));
            skip_ws();
            if (p_ < end_ && *p_ == ',') {
                ++p_;
                continue;
            }
            if (p_ < end_ && *p_ == '}') {
                ++p_;
                return true;
            }
            return false;
        }
        return false;
    }
};

} // namespace

bool parse_json(const char* data, size_t size, JsonValue& out_val) {
    if (!data || size == 0) return false;
    JsonParser parser(data, size);
    return parser.parse(out_val);
}

} // namespace xrm
