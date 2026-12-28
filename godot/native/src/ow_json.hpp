// Minimal JSON reader for the cached OSM replies. No dependencies.
#pragma once

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace ow {

struct JValue {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<JValue> arr;
    std::vector<std::pair<std::string, JValue>> obj;

    const JValue *get(const char *key) const {
        if (type != Obj) return nullptr;
        for (const auto &kv : obj)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    // String value of a key, or "" when absent / not a string.
    std::string s(const char *key) const {
        const JValue *v = get(key);
        return (v && v->type == Str) ? v->str : std::string();
    }
    bool has(const char *key) const { return get(key) != nullptr; }
    double n(const char *key, double def = 0) const {
        const JValue *v = get(key);
        return (v && v->type == Num) ? v->num : def;
    }
};

class JParser {
public:
    explicit JParser(const std::string &text) : p_(text.c_str()), end_(text.c_str() + text.size()) {}
    bool parse(JValue &out) {
        skip();
        if (!value(out)) return false;
        return true;
    }

private:
    const char *p_;
    const char *end_;

    void skip() {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\n' || *p_ == '\r' || *p_ == '\t')) ++p_;
    }
    bool value(JValue &v) {
        skip();
        if (p_ >= end_) return false;
        char c = *p_;
        if (c == '{') return object(v);
        if (c == '[') return array(v);
        if (c == '"') { v.type = JValue::Str; return string(v.str); }
        if (c == 't' && end_ - p_ >= 4 && !std::strncmp(p_, "true", 4)) { p_ += 4; v.type = JValue::Bool; v.b = true; return true; }
        if (c == 'f' && end_ - p_ >= 5 && !std::strncmp(p_, "false", 5)) { p_ += 5; v.type = JValue::Bool; v.b = false; return true; }
        if (c == 'n' && end_ - p_ >= 4 && !std::strncmp(p_, "null", 4)) { p_ += 4; v.type = JValue::Null; return true; }
        char *stop = nullptr;
        v.type = JValue::Num;
        v.num = std::strtod(p_, &stop);
        if (stop == p_) return false;
        p_ = stop;
        return true;
    }
    bool string(std::string &out) {
        if (*p_ != '"') return false;
        ++p_;
        out.clear();
        while (p_ < end_) {
            char c = *p_++;
            if (c == '"') return true;
            if (c == '\\') {
                if (p_ >= end_) return false;
                char e = *p_++;
                switch (e) {
                    case 'n': out.push_back('\n'); break;
                    case 't': out.push_back('\t'); break;
                    case 'r': out.push_back('\r'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'u': {
                        if (end_ - p_ < 4) return false;
                        unsigned cp = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = *p_++;
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                        }
                        if (cp < 0x80) out.push_back((char)cp);
                        else if (cp < 0x800) { out.push_back((char)(0xC0 | (cp >> 6))); out.push_back((char)(0x80 | (cp & 0x3F))); }
                        else { out.push_back((char)(0xE0 | (cp >> 12))); out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F))); }
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    bool array(JValue &v) {
        v.type = JValue::Arr;
        ++p_;
        skip();
        if (p_ < end_ && *p_ == ']') { ++p_; return true; }
        while (p_ < end_) {
            JValue e;
            if (!value(e)) return false;
            v.arr.push_back(std::move(e));
            skip();
            if (p_ >= end_) return false;
            if (*p_ == ',') { ++p_; continue; }
            if (*p_ == ']') { ++p_; return true; }
            return false;
        }
        return false;
    }
    bool object(JValue &v) {
        v.type = JValue::Obj;
        ++p_;
        skip();
        if (p_ < end_ && *p_ == '}') { ++p_; return true; }
        while (p_ < end_) {
            skip();
            std::string key;
            if (!string(key)) return false;
            skip();
            if (p_ >= end_ || *p_ != ':') return false;
            ++p_;
            JValue e;
            if (!value(e)) return false;
            v.obj.emplace_back(std::move(key), std::move(e));
            skip();
            if (p_ >= end_) return false;
            if (*p_ == ',') { ++p_; continue; }
            if (*p_ == '}') { ++p_; return true; }
            return false;
        }
        return false;
    }
};

} // namespace ow
