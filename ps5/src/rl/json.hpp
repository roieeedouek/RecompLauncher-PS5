// RecompLauncher for PS5 - A small JSON reader and writer.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The console build has no exceptions and a 128 MiB heap, and the catalog is
// about 11 MB of JSON. So there are two ways in: parse() builds a whole tree
// for small documents (one release list, one app), and Cursor walks a big
// document in place, so a caller turns each app into its own struct and drops
// the tree before reading the next one.

#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rl::json
{

enum class Type : unsigned char
{
    null,
    boolean,
    number,
    string,
    array,
    object,
};

class Value
{
  public:
    Type type() const
    {
        return type_;
    }
    bool is_null() const
    {
        return type_ == Type::null;
    }
    bool is_string() const
    {
        return type_ == Type::string;
    }
    bool is_array() const
    {
        return type_ == Type::array;
    }
    bool is_object() const
    {
        return type_ == Type::object;
    }

    // A missing key or index gives a null value, so lookups chain safely:
    // app["boot"]["files"]["how"].str().
    const Value &operator[](std::string_view key) const;
    const Value &at(std::size_t index) const;
    std::size_t size() const;

    std::string_view str(std::string_view fallback = {}) const;
    double num(double fallback = 0.0) const;
    bool boolean(bool fallback = false) const;

    const std::vector<Value> &items() const
    {
        return items_;
    }
    const std::vector<std::pair<std::string, Value>> &members() const
    {
        return members_;
    }

  private:
    friend class Cursor;
    Type type_ = Type::null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string text_;
    std::vector<Value> items_;
    std::vector<std::pair<std::string, Value>> members_;
};

// Reads one JSON document in place. Every call returns false on malformed
// input and leaves error() saying where.
class Cursor
{
  public:
    explicit Cursor(std::string_view text) : text_(text)
    {
    }

    // Reads the next value into a tree.
    bool read(Value *out);
    // Steps over the next value without building anything.
    bool skip();
    // Object walking: begin_object() then, while next_key() gives a key, read
    // or skip its value. next_key() returns false at the closing brace (or on
    // an error: check ok()).
    bool begin_object();
    bool next_key(std::string *key);
    // Array walking, the same way.
    bool begin_array();
    bool next_item();
    // Everything after the document is whitespace.
    bool at_end();

    bool ok() const
    {
        return error_.empty();
    }
    const std::string &error() const
    {
        return error_;
    }

  private:
    bool fail(const char *what);
    void space();
    bool literal(std::string_view word);
    bool string(std::string *out);
    bool number(double *out);
    bool value(Value *out, int depth);

    std::string_view text_;
    std::size_t at_ = 0;
    // Whether the container being walked has given its first member yet.
    std::vector<bool> started_;
    std::string error_;
};

// Parses a whole document. On failure *error says why (when given).
bool parse(std::string_view text, Value *out, std::string *error = nullptr);

// A JSON string literal for text, quotes included.
std::string quote(std::string_view text);

} // namespace rl::json
