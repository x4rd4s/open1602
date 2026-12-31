// SPDX-License-Identifier: GPL-3.0-or-later
#include "json.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <system_error>
#include <utility>

namespace o1602::app {

class JsonReader {
public:
    explicit JsonReader(std::string_view text) : m_rest(text) {}

    std::optional<Json> whole() {
        Json out;
        if (!value(out, 0)) {
            return std::nullopt;
        }
        space();
        return m_rest.empty() ? std::optional(std::move(out)) : std::nullopt;
    }

private:
    void space() {
        const std::size_t n = m_rest.find_first_not_of(" \t\r\n");
        m_rest.remove_prefix(n == std::string_view::npos ? m_rest.size() : n);
    }
    bool take(std::string_view what) {
        if (!m_rest.starts_with(what)) {
            return false;
        }
        m_rest.remove_prefix(what.size());
        return true;
    }
    bool next(char c) {
        space();
        return take(std::string_view(&c, 1));
    }

    bool value(Json& out, int depth) {
        if (depth > Json::kMaxDepth) {
            return false;
        }
        space();
        if (m_rest.empty()) {
            return false;
        }
        switch (m_rest.front()) {
            case '{':
                return object(out.m_value.emplace<Json::Object>(), depth);
            case '[':
                return list(out.m_value.emplace<Json::List>(), depth);
            case '"':
                return string(out.m_value.emplace<std::string>());
            case 't':
                out.m_value = true;
                return take("true");
            case 'f':
                out.m_value = false;
                return take("false");
            case 'n':
                return take("null");
            default:
                return number(out.m_value.emplace<std::int64_t>());
        }
    }

    bool object(Json::Object& out, int depth) {
        m_rest.remove_prefix(1);
        if (next('}')) {
            return true;
        }
        do {
            space();
            std::string key;
            if (m_rest.empty() || m_rest.front() != '"' || !string(key) || !next(':') || !value(out[key], depth + 1)) {
                return false;
            }
        } while (next(','));
        return next('}');
    }

    bool list(Json::List& out, int depth) {
        m_rest.remove_prefix(1);
        if (next(']')) {
            return true;
        }
        do {
            if (!value(out.emplace_back(), depth + 1)) {
                return false;
            }
        } while (next(','));
        return next(']');
    }

    /// Whole numbers, all the service has; any other reads as 0.
    bool number(std::int64_t& out) {
        const std::size_t end = std::min(m_rest.find_first_not_of("+-.0123456789eE"), m_rest.size());
        const char* const last = m_rest.data() + end;
        const auto [read, error] = std::from_chars(m_rest.data(), last, out);
        if (error == std::errc::invalid_argument) {
            return false;
        }
        if (error != std::errc{} || read != last) {
            out = 0;
        }
        m_rest.remove_prefix(end);
        return true;
    }

    std::optional<std::uint32_t> unit() {  // the four digits of \uXXXX
        std::uint32_t v = 0;
        if (m_rest.size() < 4) {
            return std::nullopt;
        }
        const auto [end, error] = std::from_chars(m_rest.data(), m_rest.data() + 4, v, 16);
        if (error != std::errc{} || end != m_rest.data() + 4) {
            return std::nullopt;
        }
        m_rest.remove_prefix(4);
        return v;
    }

    static void append_utf8(std::string& out, std::uint32_t c) {
        const auto byte = [&](std::uint32_t b) { out.push_back(static_cast<char>(b)); };
        if (c < 0x80) {
            byte(c);
        } else if (c < 0x800) {
            byte(0xC0 | c >> 6);
            byte(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            byte(0xE0 | c >> 12);
            byte(0x80 | (c >> 6 & 0x3F));
            byte(0x80 | (c & 0x3F));
        } else {
            byte(0xF0 | c >> 18);
            byte(0x80 | (c >> 12 & 0x3F));
            byte(0x80 | (c >> 6 & 0x3F));
            byte(0x80 | (c & 0x3F));
        }
    }

    bool escape(std::string& out) {
        if (m_rest.empty()) {
            return false;
        }
        const char c = m_rest.front();
        m_rest.remove_prefix(1);
        switch (c) {
            case '"':
            case '\\':
            case '/':
                out.push_back(c);
                return true;
            case 'b':
                out.push_back('\b');
                return true;
            case 'f':
                out.push_back('\f');
                return true;
            case 'n':
                out.push_back('\n');
                return true;
            case 'r':
                out.push_back('\r');
                return true;
            case 't':
                out.push_back('\t');
                return true;
            case 'u': {
                auto v = unit();
                if (!v) {
                    return false;
                }
                if (*v >= 0xD800 && *v < 0xDC00) {  // the first half of a pair
                    const auto low = take("\\u") ? unit() : std::nullopt;
                    if (!low || *low < 0xDC00 || *low >= 0xE000) {
                        return false;
                    }
                    v = 0x10000 + ((*v - 0xD800) << 10) + (*low - 0xDC00);
                } else if (*v >= 0xDC00 && *v < 0xE000) {
                    return false;
                }
                append_utf8(out, *v);
                return true;
            }
            default:
                return false;
        }
    }

    bool string(std::string& out) {
        m_rest.remove_prefix(1);
        while (true) {
            const std::size_t n = m_rest.find_first_of("\"\\");
            if (n == std::string_view::npos) {
                return false;
            }
            out.append(m_rest.substr(0, n));
            const bool end = m_rest[n] == '"';
            m_rest.remove_prefix(n + 1);
            if (end) {
                return true;
            }
            if (!escape(out)) {
                return false;
            }
        }
    }

    std::string_view m_rest;
};

std::optional<Json> Json::parse(std::string_view text) {
    return JsonReader(text).whole();
}

const Json* Json::find(std::string_view key) const {
    const auto* object = std::get_if<Object>(&m_value);
    if (object == nullptr) {
        return nullptr;
    }
    const auto it = object->find(key);
    return it == object->end() ? nullptr : &it->second;
}

std::string Json::text() const {
    const auto* s = std::get_if<std::string>(&m_value);
    return s != nullptr ? *s : std::string{};
}

std::string Json::text(std::string_view key) const {
    const Json* v = find(key);
    return v != nullptr ? v->text() : std::string{};
}

std::int64_t Json::number(std::string_view key) const {
    const Json* v = find(key);
    const auto* n = v != nullptr ? std::get_if<std::int64_t>(&v->m_value) : nullptr;
    return n != nullptr ? *n : 0;
}

bool Json::flag(std::string_view key) const {
    const Json* v = find(key);
    const auto* b = v != nullptr ? std::get_if<bool>(&v->m_value) : nullptr;
    return b != nullptr && *b;
}

const Json::List& Json::list(std::string_view key) const {
    static const List none;
    const Json* v = find(key);
    const auto* l = v != nullptr ? std::get_if<List>(&v->m_value) : nullptr;
    return l != nullptr ? *l : none;
}

std::string json_quote(std::string_view utf8) {
    std::string out = "\"";
    for (const char c : utf8) {
        if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back(c);
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char code[8];
            std::snprintf(code, sizeof code, "\\u%04x", static_cast<unsigned>(c));
            out += code;
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

}  // namespace o1602::app
