// RecompLauncher for PS5 - A small JSON reader and writer.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/json.hpp"

#include <cstdio>
#include <cstdlib>

namespace rl::json
{

namespace
{

// Deeper than any real catalog entry; stops a hostile file from using up the
// small worker stack.
constexpr int kMaxDepth = 64;

const Value &null_value()
{
    static const Value value;
    return value;
}

void append_utf8(std::string *out, unsigned code)
{
    if (code < 0x80)
    {
        out->push_back(static_cast<char>(code));
        return;
    }
    if (code < 0x800)
    {
        out->push_back(static_cast<char>(0xC0 | (code >> 6)));
        out->push_back(static_cast<char>(0x80 | (code & 0x3F)));
        return;
    }
    if (code < 0x10000)
    {
        out->push_back(static_cast<char>(0xE0 | (code >> 12)));
        out->push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | (code & 0x3F)));
        return;
    }
    out->push_back(static_cast<char>(0xF0 | (code >> 18)));
    out->push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | (code & 0x3F)));
}

int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

} // namespace

const Value &Value::operator[](std::string_view key) const
{
    for (const auto &member : members_)
    {
        if (member.first == key)
            return member.second;
    }
    return null_value();
}

const Value &Value::at(std::size_t index) const
{
    if (index >= items_.size())
        return null_value();
    return items_[index];
}

std::size_t Value::size() const
{
    if (type_ == Type::array)
        return items_.size();
    if (type_ == Type::object)
        return members_.size();
    return 0;
}

std::string_view Value::str(std::string_view fallback) const
{
    if (type_ != Type::string)
        return fallback;
    return text_;
}

double Value::num(double fallback) const
{
    if (type_ != Type::number)
        return fallback;
    return number_;
}

bool Value::boolean(bool fallback) const
{
    if (type_ != Type::boolean)
        return fallback;
    return bool_;
}

bool Cursor::fail(const char *what)
{
    if (!error_.empty())
        return false;
    char where[48];
    std::snprintf(where, sizeof(where), " at byte %zu", at_);
    error_ = std::string(what) + where;
    return false;
}

void Cursor::space()
{
    while (at_ < text_.size())
    {
        const char c = text_[at_];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
            return;
        ++at_;
    }
}

bool Cursor::literal(std::string_view word)
{
    if (text_.substr(at_, word.size()) != word)
        return fail("unknown word");
    at_ += word.size();
    return true;
}

bool Cursor::string(std::string *out)
{
    if (at_ >= text_.size() || text_[at_] != '"')
        return fail("expected a string");
    ++at_;
    if (out != nullptr)
        out->clear();
    while (at_ < text_.size())
    {
        const char c = text_[at_++];
        if (c == '"')
            return true;
        if (static_cast<unsigned char>(c) < 0x20)
            return fail("control character in a string");
        if (c != '\\')
        {
            if (out != nullptr)
                out->push_back(c);
            continue;
        }
        if (at_ >= text_.size())
            break;
        const char escape = text_[at_++];
        char plain = 0;
        switch (escape)
        {
        case '"':
            plain = '"';
            break;
        case '\\':
            plain = '\\';
            break;
        case '/':
            plain = '/';
            break;
        case 'b':
            plain = '\b';
            break;
        case 'f':
            plain = '\f';
            break;
        case 'n':
            plain = '\n';
            break;
        case 'r':
            plain = '\r';
            break;
        case 't':
            plain = '\t';
            break;
        case 'u':
            break;
        default:
            return fail("unknown escape");
        }
        if (plain != 0)
        {
            if (out != nullptr)
                out->push_back(plain);
            continue;
        }
        unsigned code = 0;
        for (int i = 0; i < 4; ++i)
        {
            const int digit = at_ < text_.size() ? hex_digit(text_[at_]) : -1;
            if (digit < 0)
                return fail("bad \\u escape");
            code = code * 16 + static_cast<unsigned>(digit);
            ++at_;
        }
        // A surrogate pair is one character written as two escapes.
        const bool high = code >= 0xD800 && code <= 0xDBFF;
        if (high && text_.substr(at_, 2) == "\\u")
        {
            unsigned low = 0;
            bool good = true;
            for (int i = 0; i < 4; ++i)
            {
                const int digit = at_ + 2 + i < text_.size() ? hex_digit(text_[at_ + 2 + i]) : -1;
                good = good && digit >= 0;
                low = low * 16 + static_cast<unsigned>(digit < 0 ? 0 : digit);
            }
            if (good && low >= 0xDC00 && low <= 0xDFFF)
            {
                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                at_ += 6;
            }
        }
        if (out != nullptr)
            append_utf8(out, code);
    }
    return fail("unterminated string");
}

bool Cursor::number(double *out)
{
    const std::size_t start = at_;
    while (at_ < text_.size())
    {
        const char c = text_[at_];
        const bool part = (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' ||
                          c == 'E';
        if (!part)
            break;
        ++at_;
    }
    if (at_ == start)
        return fail("expected a value");
    if (out == nullptr)
        return true;
    // strtod needs a terminated string; numbers are short.
    const std::string digits(text_.substr(start, at_ - start));
    char *end = nullptr;
    *out = std::strtod(digits.c_str(), &end);
    if (end != digits.c_str() + digits.size())
        return fail("bad number");
    return true;
}

bool Cursor::value(Value *out, int depth)
{
    if (depth > kMaxDepth)
        return fail("nested too deeply");
    space();
    if (at_ >= text_.size())
        return fail("unexpected end");
    const char c = text_[at_];
    if (c == '"')
    {
        if (out != nullptr)
            out->type_ = Type::string;
        return string(out != nullptr ? &out->text_ : nullptr);
    }
    if (c == 't' || c == 'f')
    {
        if (out != nullptr)
        {
            out->type_ = Type::boolean;
            out->bool_ = c == 't';
        }
        return literal(c == 't' ? "true" : "false");
    }
    if (c == 'n')
        return literal("null");
    if (c == '[')
    {
        ++at_;
        if (out != nullptr)
            out->type_ = Type::array;
        space();
        if (at_ < text_.size() && text_[at_] == ']')
        {
            ++at_;
            return true;
        }
        for (;;)
        {
            Value *item = nullptr;
            if (out != nullptr)
                item = &out->items_.emplace_back();
            if (!value(item, depth + 1))
                return false;
            space();
            if (at_ >= text_.size())
                return fail("unterminated array");
            const char next = text_[at_++];
            if (next == ']')
                return true;
            if (next != ',')
                return fail("expected , or ]");
        }
    }
    if (c == '{')
    {
        ++at_;
        if (out != nullptr)
            out->type_ = Type::object;
        space();
        if (at_ < text_.size() && text_[at_] == '}')
        {
            ++at_;
            return true;
        }
        std::string key;
        for (;;)
        {
            space();
            if (!string(out != nullptr ? &key : nullptr))
                return false;
            space();
            if (at_ >= text_.size() || text_[at_] != ':')
                return fail("expected :");
            ++at_;
            Value *member = nullptr;
            if (out != nullptr)
            {
                out->members_.emplace_back(key, Value());
                member = &out->members_.back().second;
            }
            if (!value(member, depth + 1))
                return false;
            space();
            if (at_ >= text_.size())
                return fail("unterminated object");
            const char next = text_[at_++];
            if (next == '}')
                return true;
            if (next != ',')
                return fail("expected , or }");
        }
    }
    if (out != nullptr)
        out->type_ = Type::number;
    return number(out != nullptr ? &out->number_ : nullptr);
}

bool Cursor::read(Value *out)
{
    *out = Value();
    return value(out, static_cast<int>(started_.size()));
}

bool Cursor::skip()
{
    return value(nullptr, static_cast<int>(started_.size()));
}

bool Cursor::begin_object()
{
    space();
    if (at_ >= text_.size() || text_[at_] != '{')
        return fail("expected an object");
    ++at_;
    started_.push_back(false);
    return true;
}

bool Cursor::next_key(std::string *key)
{
    if (!ok() || started_.empty())
        return false;
    space();
    if (at_ >= text_.size())
        return fail("unterminated object");
    if (text_[at_] == '}')
    {
        ++at_;
        started_.pop_back();
        return false;
    }
    if (started_.back())
    {
        if (text_[at_] != ',')
            return fail("expected , or }");
        ++at_;
        space();
    }
    started_.back() = true;
    if (!string(key))
        return false;
    space();
    if (at_ >= text_.size() || text_[at_] != ':')
        return fail("expected :");
    ++at_;
    return true;
}

bool Cursor::begin_array()
{
    space();
    if (at_ >= text_.size() || text_[at_] != '[')
        return fail("expected an array");
    ++at_;
    started_.push_back(false);
    return true;
}

bool Cursor::next_item()
{
    if (!ok() || started_.empty())
        return false;
    space();
    if (at_ >= text_.size())
        return fail("unterminated array");
    if (text_[at_] == ']')
    {
        ++at_;
        started_.pop_back();
        return false;
    }
    if (started_.back())
    {
        if (text_[at_] != ',')
            return fail("expected , or ]");
        ++at_;
    }
    started_.back() = true;
    return true;
}

bool Cursor::at_end()
{
    space();
    return at_ == text_.size();
}

bool parse(std::string_view text, Value *out, std::string *error)
{
    Cursor cursor(text);
    const bool good = cursor.read(out) && cursor.at_end();
    if (!good && error != nullptr)
        *error = cursor.ok() ? "text after the document" : cursor.error();
    return good;
}

std::string quote(std::string_view text)
{
    std::string out = "\"";
    for (const char c : text)
    {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\')
        {
            out.push_back('\\');
            out.push_back(c);
            continue;
        }
        if (c == '\n')
        {
            out += "\\n";
            continue;
        }
        if (byte < 0x20)
        {
            char escaped[8];
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", byte);
            out += escaped;
            continue;
        }
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

} // namespace rl::json
