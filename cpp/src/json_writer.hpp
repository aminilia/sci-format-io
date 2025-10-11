#pragma once

#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace zarr {

inline std::string json_escape(const std::string& input) {
    std::ostringstream oss;
    oss << '"';
    for (unsigned char c : input) {
        switch (c) {
            case '"':  oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\b': oss << "\\b";  break;
            case '\f': oss << "\\f";  break;
            case '\n': oss << "\\n";  break;
            case '\r': oss << "\\r";  break;
            case '\t': oss << "\\t";  break;
            default:
                if (c < 0x20) {
                    oss << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                        << static_cast<int>(c) << std::dec;
                } else {
                    oss << static_cast<char>(c);
                }
                break;
        }
    }
    oss << '"';
    return oss.str();
}

struct JsonValue {
    enum class Kind { Null, Bool, Int64, UInt64, Double, String, Array, Object };

    Kind kind = Kind::Null;
    bool bool_val = false;
    std::int64_t int_val = 0;
    std::uint64_t uint_val = 0;
    double double_val = 0.0;
    std::string str_val;
    std::vector<JsonValue> arr_val;
    std::vector<std::pair<std::string, JsonValue>> obj_val;

    static JsonValue make_null() { return JsonValue{}; }

    static JsonValue make_bool(bool v) {
        JsonValue j;
        j.kind = Kind::Bool;
        j.bool_val = v;
        return j;
    }

    static JsonValue make_int(std::int64_t v) {
        JsonValue j;
        j.kind = Kind::Int64;
        j.int_val = v;
        return j;
    }

    static JsonValue make_uint(std::uint64_t v) {
        JsonValue j;
        j.kind = Kind::UInt64;
        j.uint_val = v;
        return j;
    }

    static JsonValue make_double(double v) {
        if (std::isnan(v)) return make_string("NaN");
        if (std::isinf(v)) return make_string(v > 0 ? "Infinity" : "-Infinity");
        JsonValue j;
        j.kind = Kind::Double;
        j.double_val = v;
        return j;
    }

    static JsonValue make_string(std::string v) {
        JsonValue j;
        j.kind = Kind::String;
        j.str_val = std::move(v);
        return j;
    }

    static JsonValue make_array(std::vector<JsonValue> v = {}) {
        JsonValue j;
        j.kind = Kind::Array;
        j.arr_val = std::move(v);
        return j;
    }

    static JsonValue make_object() {
        JsonValue j;
        j.kind = Kind::Object;
        return j;
    }

    void push_back(JsonValue v) {
        arr_val.push_back(std::move(v));
    }

    void set(const std::string& key, JsonValue v) {
        for (auto& kv : obj_val) {
            if (kv.first == key) {
                kv.second = std::move(v);
                return;
            }
        }
        obj_val.emplace_back(key, std::move(v));
    }

    std::string dump(int indent = 2) const {
        std::ostringstream oss;
        write_to(oss, indent, 0);
        return oss.str();
    }

private:
    static void write_indent(std::ostringstream& oss, int spaces) {
        for (int i = 0; i < spaces; ++i) oss << ' ';
    }

    void write_to(std::ostringstream& oss, int indent, int level) const {
        switch (kind) {
            case Kind::Null:
                oss << "null";
                break;
            case Kind::Bool:
                oss << (bool_val ? "true" : "false");
                break;
            case Kind::Int64:
                oss << int_val;
                break;
            case Kind::UInt64:
                oss << uint_val;
                break;
            case Kind::Double: {
                std::ostringstream num;
                num << std::setprecision(15) << double_val;
                std::string s = num.str();
                if (s.find('.') == std::string::npos &&
                    s.find('e') == std::string::npos &&
                    s.find('E') == std::string::npos) {
                    s += ".0";
                }
                oss << s;
                break;
            }
            case Kind::String:
                oss << json_escape(str_val);
                break;
            case Kind::Array: {
                if (arr_val.empty()) {
                    oss << "[]";
                    break;
                }
                bool simple = true;
                for (const auto& item : arr_val) {
                    if (item.kind == Kind::Array || item.kind == Kind::Object) {
                        simple = false;
                        break;
                    }
                }
                oss << '[';
                if (simple) {
                    for (std::size_t i = 0; i < arr_val.size(); ++i) {
                        if (i > 0) oss << ", ";
                        arr_val[i].write_to(oss, indent, level + 1);
                    }
                } else {
                    oss << '\n';
                    for (std::size_t i = 0; i < arr_val.size(); ++i) {
                        write_indent(oss, (level + 1) * indent);
                        arr_val[i].write_to(oss, indent, level + 1);
                        if (i + 1 < arr_val.size()) oss << ',';
                        oss << '\n';
                    }
                    write_indent(oss, level * indent);
                }
                oss << ']';
                break;
            }
            case Kind::Object: {
                if (obj_val.empty()) {
                    oss << "{}";
                    break;
                }
                oss << "{\n";
                for (std::size_t i = 0; i < obj_val.size(); ++i) {
                    write_indent(oss, (level + 1) * indent);
                    oss << json_escape(obj_val[i].first) << ": ";
                    obj_val[i].second.write_to(oss, indent, level + 1);
                    if (i + 1 < obj_val.size()) oss << ',';
                    oss << '\n';
                }
                write_indent(oss, level * indent);
                oss << '}';
                break;
            }
        }
    }
};

} // namespace zarr
