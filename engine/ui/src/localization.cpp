// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/ui/localization.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <system_error>

#include "annokit/core/embedded_file.hpp"
#include "annokit/core/file.hpp"
#include "annokit/core/text.hpp"

#include "o1602/assets/game_directory.hpp"
#include "o1602/assets/text_table.hpp"

namespace o1602::ui {

// data/locale/*.lang, compiled in by o1602_embed_files (engine/ui/CMakeLists.txt).
namespace locales {
extern const annokit::core::EmbeddedFile kEmbeddedFiles[];
extern const std::size_t kEmbeddedFileCount;
}  // namespace locales

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

/// "\n" becomes a line break, "\\" a backslash; anything else after a backslash stays as it is.
std::string unescape(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            if (value[i + 1] == 'n') {
                out.push_back('\n');
                ++i;
                continue;
            }
            if (value[i + 1] == '\\') {
                out.push_back('\\');
                ++i;
                continue;
            }
        }
        out.push_back(value[i]);
    }
    return out;
}

/// The characters of Windows-1250 at 0x80..0xFF (0: none).
constexpr char16_t kWindows1250[128] = {
    0x20AC, 0x0000, 0x201A, 0x0000, 0x201E, 0x2026, 0x2020, 0x2021, 0x0000, 0x2030, 0x0160, 0x2039, 0x015A,
    0x0164, 0x017D, 0x0179, 0x0000, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0000, 0x2122,
    0x0161, 0x203A, 0x015B, 0x0165, 0x017E, 0x017A, 0x00A0, 0x02C7, 0x02D8, 0x0141, 0x00A4, 0x0104, 0x00A6,
    0x00A7, 0x00A8, 0x00A9, 0x015E, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x017B, 0x00B0, 0x00B1, 0x02DB, 0x0142,
    0x00B4, 0x00B5, 0x00B6, 0x00B7, 0x00B8, 0x0105, 0x015F, 0x00BB, 0x013D, 0x02DD, 0x013E, 0x017C, 0x0154,
    0x00C1, 0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7, 0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD,
    0x00CE, 0x010E, 0x0110, 0x0143, 0x0147, 0x00D3, 0x00D4, 0x0150, 0x00D6, 0x00D7, 0x0158, 0x016E, 0x00DA,
    0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF, 0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7,
    0x010D, 0x00E9, 0x0119, 0x00EB, 0x011B, 0x00ED, 0x00EE, 0x010F, 0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4,
    0x0151, 0x00F6, 0x00F7, 0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9,
};

std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

/// The texts tr() answers with: the current language over English.
struct State {
    std::string language{kFallbackLanguage};
    Catalogue texts = builtin_catalogue(kFallbackLanguage);
};

State& state() {
    static State s;
    return s;
}

}  // namespace

Encoding text_encoding(std::string_view language) {
    // The languages Windows-1250 is the code page of.
    constexpr std::string_view kCentral[] = {"cs", "hr", "hu", "pl", "sk", "sl"};
    const std::string code = lower_ascii(language.substr(0, language.find_first_of("-_")));
    return std::find(std::begin(kCentral), std::end(kCentral), code) != std::end(kCentral) ? Encoding::Windows1250
                                                                                           : Encoding::Windows1252;
}

std::string from_utf8(std::string_view utf8, Encoding encoding) {
    if (encoding == Encoding::Windows1252) {
        return annokit::core::utf8_to_cp1252(utf8);
    }
    std::string out;
    for (std::size_t i = 0; i < utf8.size();) {
        const auto c = static_cast<unsigned char>(utf8[i]);
        const std::size_t len = c < 0x80             ? 1
                                : (c & 0xE0) == 0xC0 ? 2
                                : (c & 0xF0) == 0xE0 ? 3
                                : (c & 0xF8) == 0xF0 ? 4
                                                     : 0;
        if (len == 0 || i + len > utf8.size()) {
            ++i;  // a stray continuation byte or a cut-off character
            continue;
        }
        char32_t cp = len == 1 ? c : c & (0x7FU >> len);
        bool ok = true;
        for (std::size_t k = 1; k < len; ++k) {
            const auto cc = static_cast<unsigned char>(utf8[i + k]);
            ok = ok && (cc & 0xC0) == 0x80;
            cp = (cp << 6U) | (cc & 0x3FU);
        }
        i += len;
        if (!ok) {
            continue;
        }
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
            continue;
        }
        const auto* at = std::find(std::begin(kWindows1250), std::end(kWindows1250), cp);
        if (cp <= 0xFFFF && at != std::end(kWindows1250)) {
            out.push_back(static_cast<char>(0x80 + (at - std::begin(kWindows1250))));
        }
    }
    return out;
}

std::string to_utf8(std::string_view text, Encoding encoding) {
    if (encoding == Encoding::Windows1252) {
        return annokit::core::cp1252_to_utf8(text);
    }
    std::string out;
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        const char32_t cp = c < 0x80 ? c : kWindows1250[c - 0x80];
        if (cp < 0x80) {
            if (cp != 0 || c == 0) {
                out.push_back(static_cast<char>(cp));
            }
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

Catalogue Catalogue::parse(std::string_view utf8, Encoding encoding) {
    Catalogue c;
    if (utf8.starts_with("\xEF\xBB\xBF")) {
        utf8.remove_prefix(3);  // a byte order mark from an editor
    }
    while (!utf8.empty()) {
        const std::size_t nl = utf8.find('\n');
        const std::string_view line = trim(utf8.substr(0, nl));
        utf8 = nl == std::string_view::npos ? std::string_view{} : utf8.substr(nl + 1);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string_view key = trim(line.substr(0, eq));
        if (!key.empty()) {
            c.m_texts.insert_or_assign(std::string(key), from_utf8(unescape(trim(line.substr(eq + 1))), encoding));
        }
    }
    return c;
}

const std::string* Catalogue::find(std::string_view key) const {
    const auto it = m_texts.find(key);
    return it == m_texts.end() ? nullptr : &it->second;
}

std::vector<std::string> Catalogue::keys() const {
    std::vector<std::string> out;
    out.reserve(m_texts.size());
    for (const auto& entry : m_texts) {
        out.push_back(entry.first);
    }
    return out;
}

void Catalogue::merge(const Catalogue& other) {
    for (const auto& [key, value] : other.m_texts) {
        m_texts.insert_or_assign(key, value);
    }
}

std::vector<std::string> builtin_languages() {
    std::vector<std::string> codes;
    for (std::size_t i = 0; i < locales::kEmbeddedFileCount; ++i) {
        codes.emplace_back(locales::kEmbeddedFiles[i].name);
    }
    return codes;
}

Catalogue builtin_catalogue(std::string_view code) {
    return builtin_catalogue(code, text_encoding(code));
}

Catalogue builtin_catalogue(std::string_view code, Encoding encoding) {
    for (std::size_t i = 0; i < locales::kEmbeddedFileCount; ++i) {
        if (annokit::core::equals_ignore_case(locales::kEmbeddedFiles[i].name, code)) {
            return Catalogue::parse(locales::kEmbeddedFiles[i].text(), encoding);
        }
    }
    return {};
}

std::string detect_language(const assets::TextTable& texts) {
    const std::vector<std::string>& colours = texts.section("PLAYCOL");
    for (const std::string& code : builtin_languages()) {
        const Catalogue c = builtin_catalogue(code);
        const std::string* detect = c.find("language.detect");
        if (detect == nullptr) {
            continue;
        }
        // Both sides are in the language's code page: Text.cod as read, the catalogue as parsed.
        std::string_view rest = *detect;
        while (!rest.empty()) {
            const std::size_t bar = rest.find('|');
            const std::string_view wanted = trim(rest.substr(0, bar));
            rest = bar == std::string_view::npos ? std::string_view{} : rest.substr(bar + 1);
            const bool found = std::any_of(colours.begin(), colours.end(), [&](const std::string& line) {
                return !wanted.empty() && annokit::core::equals_ignore_case(trim(line), wanted);
            });
            if (found) {
                return code;
            }
        }
    }
    return {};
}

namespace {

/// The language of the goggame-<id>.info in `folder`, or "".
std::string gog_language_of(const std::filesystem::path& folder) {
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        const std::u8string file = entry.path().filename().u8string();  // never throws, unlike string()
        const std::string name = lower_ascii(std::string(file.begin(), file.end()));
        if (!name.starts_with("goggame-") || !name.ends_with(".info")) {
            continue;
        }
        const auto bytes = annokit::core::read_file(entry.path());
        if (!bytes) {
            continue;
        }
        const std::string_view json(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        const std::size_t key = json.find("\"languages\"");
        const std::size_t open = key == std::string_view::npos ? key : json.find('[', key);
        const std::size_t quote = open == std::string_view::npos ? open : json.find('"', open);
        if (quote == std::string_view::npos) {
            continue;
        }
        const std::size_t end = json.find_first_of("-_\"", quote + 1);
        if (end != std::string_view::npos && end > quote + 1) {
            return lower_ascii(json.substr(quote + 1, end - quote - 1));
        }
    }
    return {};
}

}  // namespace

std::string gog_language(const assets::GameDirectory& game) {
    // goggame-<id>.info is JSON with "languages": ["de-DE"]; a look for the first entry is enough.
    // A language installation's tells first: its texts are the ones shown.
    for (const std::filesystem::path& folder : {game.language_installation(), game.root()}) {
        if (folder.empty()) {
            continue;
        }
        if (std::string code = gog_language_of(folder); !code.empty()) {
            return code;
        }
    }
    return {};
}

std::string installation_language(const assets::GameDirectory& game, const assets::TextTable* texts) {
    if (texts != nullptr) {
        if (std::string code = detect_language(*texts); !code.empty()) {
            return code;
        }
    }
    if (std::string code = gog_language(game); !code.empty()) {
        return code;
    }
    // The History Edition's language folder (Loca/de-DE gives de).
    if (const auto& folder = game.localized_root(); !folder.empty()) {
        const std::u8string file = folder.filename().u8string();
        const std::string name(file.begin(), file.end());
        if (std::string code = lower_ascii(name.substr(0, name.find_first_of("-_"))); !code.empty()) {
            return code;
        }
    }
    return std::string(kFallbackLanguage);
}

void set_language(std::string_view code, const std::filesystem::path& user_folder,
                  std::span<const std::filesystem::path> package_folders) {
    State next;
    next.language = lower_ascii(code);
    const Encoding encoding = text_encoding(next.language);
    next.texts = builtin_catalogue(kFallbackLanguage, encoding);  // English in the language's code page
    next.texts.merge(builtin_catalogue(next.language, encoding));
    const auto merge_file = [&](const std::filesystem::path& path) {
        if (const auto bytes = annokit::core::read_file(path)) {
            next.texts.merge(Catalogue::parse(
                std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()), encoding));
        }
    };
    const std::string file = next.language + ".lang";
    for (const std::filesystem::path& folder : package_folders) {
        merge_file(folder / kPackageLocaleFolder / file);
    }
    if (!user_folder.empty()) {
        merge_file(user_folder / file);
    }
    state() = std::move(next);
}

void check_catalogue(std::string_view utf8, std::string_view where, std::vector<std::string>& problems) {
    const Catalogue english = builtin_catalogue(kFallbackLanguage);
    // The highest {N} of a text, 0 if it has none.
    const auto highest = [](std::string_view text) {
        int n = 0;
        for (std::size_t i = 0; i + 2 < text.size(); ++i) {
            if (text[i] == '{' && text[i + 2] == '}' && text[i + 1] >= '1' && text[i + 1] <= '9') {
                n = std::max(n, text[i + 1] - '0');
            }
        }
        return n;
    };
    if (utf8.starts_with("\xEF\xBB\xBF")) {
        utf8.remove_prefix(3);
    }
    std::size_t number = 0;
    while (!utf8.empty()) {
        ++number;
        const std::size_t nl = utf8.find('\n');
        const std::string_view line = trim(utf8.substr(0, nl));
        utf8 = nl == std::string_view::npos ? std::string_view{} : utf8.substr(nl + 1);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::string at = std::string(where) + " line " + std::to_string(number) + ": ";
        const std::size_t eq = line.find('=');
        const std::string_view key = eq == std::string_view::npos ? std::string_view{} : trim(line.substr(0, eq));
        if (key.empty()) {
            problems.push_back(at + "is no \"key = text\" line and is passed over");
            continue;
        }
        const std::string* original = english.find(key);
        if (original == nullptr) {
            problems.push_back(at + "'" + std::string(key) + "' is no text of Open1602; nothing shows it");
            continue;
        }
        if (const int used = highest(line.substr(eq + 1)); used > highest(*original)) {
            problems.push_back(at + "'" + std::string(key) + "' uses {" + std::to_string(used) +
                               "}, which the game does not fill in there");
        }
    }
}

const std::string& current_language() {
    return state().language;
}

const std::string& tr(std::string_view key) {
    if (const std::string* text = state().texts.find(key)) {
        return *text;
    }
    // A key without text shows as itself, so a missing line is easy to spot. Kept for the
    // program's lifetime, as callers hold the reference.
    static std::map<std::string, std::string, std::less<>> missing;
    auto it = missing.find(key);
    if (it == missing.end()) {
        it = missing.emplace(std::string(key), std::string(key)).first;
    }
    return it->second;
}

std::string tr(std::string_view key, std::initializer_list<std::string_view> args) {
    const std::string& pattern = tr(key);
    std::string out;
    out.reserve(pattern.size());
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        // {1} .. {9}: the argument of that number; anything else stays as it is.
        if (pattern[i] == '{' && i + 2 < pattern.size() && pattern[i + 2] == '}' && pattern[i + 1] >= '1' &&
            pattern[i + 1] <= '9') {
            const auto n = static_cast<std::size_t>(pattern[i + 1] - '1');
            if (n < args.size()) {
                out += *(args.begin() + n);
            }
            i += 2;
            continue;
        }
        out.push_back(pattern[i]);
    }
    return out;
}

std::string from_utf8(std::string_view utf8) {
    return from_utf8(utf8, text_encoding(current_language()));
}

std::string to_utf8(std::string_view text) {
    return to_utf8(text, text_encoding(current_language()));
}

std::string error_text(const annokit::core::Error& error, std::string_view context) {
    std::fprintf(stderr, "%.*s: %s\n", static_cast<int>(context.size()), context.data(), error.message.c_str());
    switch (error.code) {
        case annokit::core::ErrorCode::IoError:
            return tr("error.io");
        case annokit::core::ErrorCode::NotFound:
            if (error.message.starts_with(kMissingModsError)) {
                return tr("error.mods", {from_utf8(std::string_view(error.message).substr(kMissingModsError.size()))});
            }
            return tr("error.not_found");
        case annokit::core::ErrorCode::InvalidFormat:
        case annokit::core::ErrorCode::OutOfRange:
            return tr("error.damaged");
        case annokit::core::ErrorCode::LimitExceeded:
            return tr("error.limit", {from_utf8(error.message)});
        case annokit::core::ErrorCode::Unsupported:
            return tr("error.unsupported");
        case annokit::core::ErrorCode::ScriptError:
            return tr("error.script", {from_utf8(error.message)});
        case annokit::core::ErrorCode::PlatformError:
        case annokit::core::ErrorCode::Cancelled:
            break;
    }
    return tr("error.platform");
}

}  // namespace o1602::ui
