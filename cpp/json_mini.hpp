#pragma once

#include <cctype>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace json_mini {

struct Value;
using Array = std::vector<Value>;
using Object = std::map<std::string, Value>;

struct Value {
    using Variant = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;
    Variant data;

    Value() : data(nullptr) {}
    Value(std::nullptr_t) : data(nullptr) {}
    Value(bool b) : data(b) {}
    Value(int i) : data(static_cast<double>(i)) {}
    Value(double d) : data(d) {}
    Value(const char* s) : data(std::string(s)) {}
    Value(std::string s) : data(std::move(s)) {}
    Value(Array a) : data(std::move(a)) {}
    Value(Object o) : data(std::move(o)) {}

    bool is_null() const { return std::holds_alternative<std::nullptr_t>(data); }
    bool is_bool() const { return std::holds_alternative<bool>(data); }
    bool is_number() const { return std::holds_alternative<double>(data); }
    bool is_string() const { return std::holds_alternative<std::string>(data); }
    bool is_array() const { return std::holds_alternative<Array>(data); }
    bool is_object() const { return std::holds_alternative<Object>(data); }

    std::string as_string(const std::string& fallback = "") const {
        return is_string() ? std::get<std::string>(data) : fallback;
    }

    int as_int(int fallback = 0) const {
        return is_number() ? static_cast<int>(std::get<double>(data)) : fallback;
    }

    const Array& as_array() const {
        static const Array empty;
        return is_array() ? std::get<Array>(data) : empty;
    }

    const Object& as_object() const {
        static const Object empty;
        return is_object() ? std::get<Object>(data) : empty;
    }

    const Value& get(const std::string& key) const {
        static const Value null_val;
        if (!is_object()) return null_val;
        const auto& obj = std::get<Object>(data);
        auto it = obj.find(key);
        return it != obj.end() ? it->second : null_val;
    }
};

inline std::string escape_string(const std::string& s) {
    std::ostringstream oss;
    oss << '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\b': oss << "\\b"; break;
            case '\f': oss << "\\f"; break;
            case '\n': oss << "\\n"; break;
            case '\r': oss << "\\r"; break;
            case '\t': oss << "\\t"; break;
            default:
                if (c < 0x20) {
                    oss << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c);
                } else {
                    oss << static_cast<char>(c);
                }
        }
    }
    oss << '"';
    return oss.str();
}

inline std::string dump(const Value& v) {
    if (v.is_null()) return "null";
    if (v.is_bool()) return std::get<bool>(v.data) ? "true" : "false";
    if (v.is_number()) {
        double d = std::get<double>(v.data);
        std::ostringstream oss;
        if (d == static_cast<long long>(d)) {
            oss << static_cast<long long>(d);
        } else {
            oss << d;
        }
        return oss.str();
    }
    if (v.is_string()) return escape_string(std::get<std::string>(v.data));
    if (v.is_array()) {
        std::string out = "[";
        const auto& arr = v.as_array();
        for (size_t i = 0; i < arr.size(); ++i) {
            if (i > 0) out += ",";
            out += dump(arr[i]);
        }
        out += "]";
        return out;
    }
    std::string out = "{";
    const auto& obj = v.as_object();
    bool first = true;
    for (const auto& [k, val] : obj) {
        if (!first) out += ",";
        first = false;
        out += escape_string(k) + ":" + dump(val);
    }
    out += "}";
    return out;
}

class Parser {
public:
    explicit Parser(const std::string& src) : src_(src), pos_(0) {}

    Value parse() {
        skip_ws();
        Value v = parse_value();
        skip_ws();
        return v;
    }

private:
    const std::string& src_;
    size_t pos_;

    void skip_ws() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    char peek() const { return pos_ < src_.size() ? src_[pos_] : '\0'; }
    char get() { return pos_ < src_.size() ? src_[pos_++] : '\0'; }

    Value parse_value() {
        skip_ws();
        char c = peek();
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        if (c == '"') return Value(parse_string());
        if (c == 't') { pos_ += 4; return Value(true); }
        if (c == 'f') { pos_ += 5; return Value(false); }
        if (c == 'n') { pos_ += 4; return Value(nullptr); }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parse_number();
        throw std::runtime_error("Unexpected JSON token");
    }

    std::string parse_string() {
        get(); // '"'
        std::string out;
        while (pos_ < src_.size()) {
            char c = get();
            if (c == '"') return out;
            if (c == '\\') {
                char e = get();
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        if (pos_ + 4 <= src_.size()) {
                            unsigned int cp = std::stoul(src_.substr(pos_, 4), nullptr, 16);
                            pos_ += 4;
                            if (cp < 0x80) out += static_cast<char>(cp);
                        }
                        break;
                    }
                    default: out += e; break;
                }
            } else {
                out += c;
            }
        }
        throw std::runtime_error("Unterminated JSON string");
    }

    Value parse_number() {
        size_t start = pos_;
        if (peek() == '-') ++pos_;
        while (pos_ < src_.size() && (std::isdigit(static_cast<unsigned char>(src_[pos_])) ||
               src_[pos_] == '.' || src_[pos_] == 'e' || src_[pos_] == 'E' ||
               src_[pos_] == '+' || src_[pos_] == '-')) {
            ++pos_;
        }
        return Value(std::stod(src_.substr(start, pos_ - start)));
    }

    Value parse_array() {
        get(); // '['
        Array arr;
        skip_ws();
        if (peek() == ']') { get(); return Value(std::move(arr)); }
        while (pos_ < src_.size()) {
            arr.push_back(parse_value());
            skip_ws();
            if (peek() == ',') { get(); continue; }
            if (peek() == ']') { get(); break; }
            throw std::runtime_error("Expected ',' or ']' in JSON array");
        }
        return Value(std::move(arr));
    }

    Value parse_object() {
        get(); // '{'
        Object obj;
        skip_ws();
        if (peek() == '}') { get(); return Value(std::move(obj)); }
        while (pos_ < src_.size()) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            if (get() != ':') throw std::runtime_error("Expected ':' in JSON object");
            obj[std::move(key)] = parse_value();
            skip_ws();
            if (peek() == ',') { get(); continue; }
            if (peek() == '}') { get(); break; }
            throw std::runtime_error("Expected ',' or '}' in JSON object");
        }
        return Value(std::move(obj));
    }
};

inline Value parse(const std::string& src) {
    return Parser(src).parse();
}

} // namespace json_mini

