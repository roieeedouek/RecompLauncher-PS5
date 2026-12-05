// RecompLauncher for PS5 - JSON reader tests.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/json.hpp"

#include <gtest/gtest.h>

namespace
{

TEST(RlJson, ReadsNestedValues)
{
    rl::json::Value value;
    ASSERT_TRUE(rl::json::parse(R"({"a": {"b": [1, "two", true, null]}})", &value));
    EXPECT_EQ(value["a"]["b"].size(), 4u);
    EXPECT_EQ(value["a"]["b"].at(0).num(), 1.0);
    EXPECT_EQ(value["a"]["b"].at(1).str(), "two");
    EXPECT_TRUE(value["a"]["b"].at(2).boolean());
    EXPECT_TRUE(value["a"]["b"].at(3).is_null());
}

TEST(RlJson, MissingKeysChainToNull)
{
    rl::json::Value value;
    ASSERT_TRUE(rl::json::parse(R"({"a": 1})", &value));
    EXPECT_TRUE(value["boot"]["files"]["how"].is_null());
    EXPECT_EQ(value["boot"]["files"]["how"].str("none"), "none");
}

TEST(RlJson, DecodesEscapesAndSurrogatePairs)
{
    rl::json::Value value;
    ASSERT_TRUE(rl::json::parse(R"("Pokémon 🎮 \"x\"\n")", &value));
    EXPECT_EQ(value.str(), "Pok\xC3\xA9mon \xF0\x9F\x8E\xAE \"x\"\n");
}

TEST(RlJson, RefusesBrokenDocuments)
{
    rl::json::Value value;
    std::string error;
    EXPECT_FALSE(rl::json::parse(R"({"a": )", &value, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(rl::json::parse(R"([1, 2] x)", &value));
    EXPECT_FALSE(rl::json::parse(R"({"a" 1})", &value));
}

TEST(RlJson, RefusesDeepNesting)
{
    const std::string deep = std::string(200, '[') + std::string(200, ']');
    rl::json::Value value;
    EXPECT_FALSE(rl::json::parse(deep, &value));
}

TEST(RlJson, CursorWalksAnObjectAndSkipsValues)
{
    rl::json::Cursor cursor(R"({"skip": {"x": [1, {"y": 2}]}, "apps": [{"id": "a"}, {"id": "b"}]})");
    std::string key;
    std::vector<std::string> ids;
    ASSERT_TRUE(cursor.begin_object());
    while (cursor.next_key(&key))
    {
        if (key != "apps")
        {
            ASSERT_TRUE(cursor.skip());
            continue;
        }
        ASSERT_TRUE(cursor.begin_array());
        while (cursor.next_item())
        {
            rl::json::Value app;
            ASSERT_TRUE(cursor.read(&app));
            ids.emplace_back(app["id"].str());
        }
    }
    EXPECT_TRUE(cursor.ok());
    EXPECT_TRUE(cursor.at_end());
    EXPECT_EQ(ids, (std::vector<std::string>{"a", "b"}));
}

TEST(RlJson, QuoteEscapesForWriting)
{
    EXPECT_EQ(rl::json::quote("a\"b\\c\n\x01"), "\"a\\\"b\\\\c\\n\\u0001\"");
}

} // namespace
