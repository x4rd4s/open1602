// SPDX-License-Identifier: GPL-3.0-or-later
// The JSON of the online service (engine/app/menus/src/json.hpp).

#include <string>

#include "../test_framework.hpp"
#include "json.hpp"

using o1602::app::Json;

TEST_CASE("json: values, nested ones and what is missing") {
    const auto json = Json::parse(
        R"( {"name":"Merle","age":-15,"half":0.5,"huge":99999999999999999999,"on":true,"none":null,"list":["a",{"b":[]}]} )");
    REQUIRE(json.has_value());
    CHECK(json->text("name") == "Merle");
    CHECK(json->number("age") == -15);
    CHECK(json->number("half") == 0);
    CHECK(json->number("huge") == 0);
    CHECK(json->flag("on"));
    REQUIRE(json->list("list").size() == 2);
    CHECK(json->list("list")[0].text() == "a");
    CHECK(json->list("list")[1].find("b") != nullptr);
    // Missing or of another type: empty.
    CHECK(json->text("age").empty());
    CHECK(json->number("name") == 0);
    CHECK(!json->flag("none"));
    CHECK(json->list("nothing").empty());
    CHECK(json->list("list")[0].find("b") == nullptr);
}

TEST_CASE("json: escapes both ways") {
    const auto json = Json::parse(R"({"t":"\"\\\/\n\u00fc\u20ac\ud83d\ude00"})");
    REQUIRE(json.has_value());
    CHECK(json->text("t") == "\"\\/\n\xC3\xBC\xE2\x82\xAC\xF0\x9F\x98\x80");
    const std::string text = "a\"b\\c\n\x01\xC3\xBC";
    CHECK(o1602::app::json_quote(text) == "\"a\\\"b\\\\c\\u000a\\u0001\xC3\xBC\"");
    CHECK(Json::parse(o1602::app::json_quote(text))->text() == text);
}

TEST_CASE("json: what is no JSON is refused, whatever it is") {
    for (const char* bad : {"",      " ",      "{",    "[1,",       "[1 2]",       "{\"a\"}",     "{\"a\":}",
                            "{a:1}", "\"open", "\"\\", "\"\\u12\"", "\"\\ud83d\"", "\"\\udc00\"", "\"\\x\"",
                            "-",     "tru",    "nul",  "1 2",       "{} x",        "<html>"}) {
        CHECK(!Json::parse(bad).has_value());
    }
    CHECK(!Json::parse(std::string(100'000, '[')).has_value());
    CHECK(Json::parse(std::string(10, '[') + std::string(10, ']')).has_value());
}
