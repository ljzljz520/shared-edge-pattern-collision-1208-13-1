#pragma once

#include <cstdint>
#include <cmath>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace nest::json {

class Value {
public:
    enum Type { Null, Bool, Num, Str, Arr, Obj };

    Type type = Null;
    bool b = false;
    double num = 0.0;
    std::string raw;
    std::string str;
    std::vector<Value> arr;
    std::vector<std::pair<std::string, Value>> obj;

    Value() = default;
    Value(std::nullptr_t) : type(Null) {}
    Value(bool v) : type(Bool), b(v) {}
    Value(int v) : type(Num), num((double)v), raw(std::to_string(v)) {}
    Value(int64_t v) : type(Num), num((double)v), raw(std::to_string(v)) {}
    Value(uint64_t v) : type(Num), num((double)v), raw(std::to_string(v)) {}
    Value(double v) : type(Num), num(v) {}
    Value(const char* v) : type(Str), str(v) {}
    Value(const std::string& v) : type(Str), str(v) {}

    static Value rawNumber(const std::string& text, double d = 0.0) {
        Value v;
        v.type = Num;
        v.raw = text;
        v.num = d;
        return v;
    }
    static Value arrayOf(std::initializer_list<Value> items) {
        Value v;
        v.type = Arr;
        v.arr.assign(items.begin(), items.end());
        return v;
    }
    static Value objectOf(std::initializer_list<std::pair<std::string, Value>> items) {
        Value v;
        v.type = Obj;
        v.obj.assign(items.begin(), items.end());
        return v;
    }

    const Value* find(const std::string& key) const {
        if (type != Obj) return nullptr;
        for (const auto& kv : obj)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    Value* findMut(const std::string& key) {
        if (type != Obj) return nullptr;
        for (auto& kv : obj)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    std::string asString(const std::string& fallback = "") const {
        return type == Str ? str : fallback;
    }
    double asNum(double fallback = 0.0) const {
        return type == Num ? num : fallback;
    }
    int64_t asI64(int64_t fallback = 0) const {
        return type == Num ? (int64_t)llround(num) : fallback;
    }
    bool asBool(bool fallback = false) const {
        return type == Bool ? b : fallback;
    }
    const std::vector<Value>& asArr() const {
        static const std::vector<Value> empty;
        return type == Arr ? arr : empty;
    }
};

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    Value parse() {
        skipWs();
        Value v = parseValue();
        skipWs();
        if (pos_ != s_.size()) throw std::runtime_error("json: trailing characters");
        return v;
    }

private:
    const std::string& s_;
    size_t pos_ = 0;

    [[noreturn]] void fail(const std::string& msg) {
        throw std::runtime_error("json parse error at " + std::to_string(pos_) + ": " + msg);
    }

    char peek() const { return pos_ < s_.size() ? s_[pos_] : '\0'; }
    char get() { return pos_ < s_.size() ? s_[pos_++] : '\0'; }

    void skipWs() {
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++pos_;
            else break;
        }
    }

    Value parseValue() {
        skipWs();
        char c = peek();
        if (c == '{') return parseObject();
        if (c == '[') return parseArray();
        if (c == '"') return Value(parseString());
        if (c == 't' || c == 'f') return parseBool();
        if (c == 'n') return parseNull();
        if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
        fail("unexpected character");
    }

    Value parseObject() {
        get();
        Value v;
        v.type = Value::Obj;
        skipWs();
        if (peek() == '}') { get(); return v; }
        while (true) {
            skipWs();
            if (peek() != '"') fail("expected string key");
            std::string key = parseString();
            skipWs();
            if (get() != ':') fail("expected colon");
            Value val = parseValue();
            v.obj.emplace_back(std::move(key), std::move(val));
            skipWs();
            char c = get();
            if (c == ',') continue;
            if (c == '}') break;
            fail("expected comma or closing brace");
        }
        return v;
    }

    Value parseArray() {
        get();
        Value v;
        v.type = Value::Arr;
        skipWs();
        if (peek() == ']') { get(); return v; }
        while (true) {
            v.arr.push_back(parseValue());
            skipWs();
            char c = get();
            if (c == ',') continue;
            if (c == ']') break;
            fail("expected comma or closing bracket");
        }
        return v;
    }

    std::string parseString() {
        get();
        std::string out;
        while (pos_ < s_.size()) {
            char c = get();
            if (c == '"') return out;
            if (c == '\\') {
                char e = get();
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        unsigned code = parseHex4();
                        if (code >= 0xD800 && code <= 0xDBFF) {
                            if (get() != '\\' || get() != 'u') fail("bad surrogate pair");
                            unsigned lo = parseHex4();
                            code = 0x10000 + ((code - 0xD800) << 10) + (lo - 0xDC00);
                        }
                        appendUtf8(out, code);
                        break;
                    }
                    default: fail("bad escape");
                }
            } else {
                out.push_back(c);
            }
        }
        fail("unterminated string");
    }

    unsigned parseHex4() {
        unsigned code = 0;
        for (int i = 0; i < 4; ++i) {
            char c = get();
            code <<= 4;
            if (c >= '0' && c <= '9') code += (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') code += (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') code += (unsigned)(c - 'A' + 10);
            else fail("bad unicode hex");
        }
        return code;
    }

    static void appendUtf8(std::string& out, unsigned code) {
        if (code < 0x80) out.push_back((char)code);
        else if (code < 0x800) {
            out.push_back((char)(0xC0 | (code >> 6)));
            out.push_back((char)(0x80 | (code & 0x3F)));
        } else if (code < 0x10000) {
            out.push_back((char)(0xE0 | (code >> 12)));
            out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (code & 0x3F)));
        } else {
            out.push_back((char)(0xF0 | (code >> 18)));
            out.push_back((char)(0x80 | ((code >> 12) & 0x3F)));
            out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (code & 0x3F)));
        }
    }

    Value parseBool() {
        if (s_.compare(pos_, 4, "true") == 0) { pos_ += 4; return Value(true); }
        if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; return Value(false); }
        fail("bad literal");
    }

    Value parseNull() {
        if (s_.compare(pos_, 4, "null") == 0) { pos_ += 4; return Value(); }
        fail("bad literal");
    }

    Value parseNumber() {
        size_t start = pos_;
        if (peek() == '-') ++pos_;
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-')
                ++pos_;
            else break;
        }
        std::string token = s_.substr(start, pos_ - start);
        Value v;
        v.type = Value::Num;
        v.raw = token;
        v.num = std::stod(token);
        return v;
    }
};

inline Value parse(const std::string& s) { return Parser(s).parse(); }

inline void escapeString(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
        }
    }
    out.push_back('"');
}

inline std::string stringify(const Value& v, bool pretty = false, int indent = 0) {
    std::string out;
    auto pad = [&](int level) {
        if (pretty) out.append((size_t)level * 2, ' ');
    };
    switch (v.type) {
        case Value::Null: out += "null"; break;
        case Value::Bool: out += v.b ? "true" : "false"; break;
        case Value::Str: escapeString(out, v.str); break;
        case Value::Num:
            if (!v.raw.empty()) out += v.raw;
            else {
                std::ostringstream oss;
                oss << std::setprecision(17) << v.num;
                out += oss.str();
            }
            break;
        case Value::Arr: {
            if (v.arr.empty()) { out += "[]"; break; }
            out.push_back('[');
            for (size_t i = 0; i < v.arr.size(); ++i) {
                if (i) out.push_back(',');
                if (pretty) out.push_back('\n');
                pad(indent + 1);
                out += stringify(v.arr[i], pretty, indent + 1);
            }
            if (pretty) out.push_back('\n');
            pad(indent);
            out.push_back(']');
            break;
        }
        case Value::Obj: {
            if (v.obj.empty()) { out += "{}"; break; }
            out.push_back('{');
            for (size_t i = 0; i < v.obj.size(); ++i) {
                if (i) out.push_back(',');
                if (pretty) out.push_back('\n');
                pad(indent + 1);
                escapeString(out, v.obj[i].first);
                out.push_back(':');
                if (pretty) out.push_back(' ');
                out += stringify(v.obj[i].second, pretty, indent + 1);
            }
            if (pretty) out.push_back('\n');
            pad(indent);
            out.push_back('}');
            break;
        }
    }
    return out;
}

} // namespace nest::json
