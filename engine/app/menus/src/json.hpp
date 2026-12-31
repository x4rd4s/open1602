// SPDX-License-Identifier: GPL-3.0-or-later
//
// JSON as the online service speaks it (online/docs/api.md): reading its answers, which are not
// trusted, and quoting texts for the requests.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace o1602::app {

class Json {
public:
    using List = std::vector<Json>;
    using Object = std::map<std::string, Json, std::less<>>;

    /// Nothing for what is no JSON, or nested deeper than kMaxDepth.
    [[nodiscard]] static std::optional<Json> parse(std::string_view text);
    static constexpr int kMaxDepth = 16;

    /// A member of an object; nullptr if this is none or has no such member.
    [[nodiscard]] const Json* find(std::string_view key) const;
    /// The member's value if it has the type, else the empty one.
    [[nodiscard]] std::string text(std::string_view key) const;
    [[nodiscard]] std::int64_t number(std::string_view key) const;
    [[nodiscard]] bool flag(std::string_view key) const;
    [[nodiscard]] const List& list(std::string_view key) const;
    /// This value as a text; empty if it is none.
    [[nodiscard]] std::string text() const;

private:
    friend class JsonReader;
    std::variant<std::monostate, bool, std::int64_t, std::string, List, Object> m_value;
};

/// `utf8` as a JSON string, with its quotation marks.
[[nodiscard]] std::string json_quote(std::string_view utf8);

}  // namespace o1602::app
