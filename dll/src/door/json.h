// Minimal JSON for the dev door (requests and answers). Objects keep insertion order so answers read well.
#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace door {

struct Json {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Json> a;
    std::vector<std::pair<std::string, Json>> o;

    Json() = default;
    Json(bool v) : type(Bool), b(v) {}
    Json(int v) : type(Num), n(v) {}
    Json(unsigned v) : type(Num), n(v) {}
    Json(long v) : type(Num), n(v) {}
    Json(unsigned long v) : type(Num), n(v) {}
    Json(long long v) : type(Num), n((double)v) {}
    Json(unsigned long long v) : type(Num), n((double)v) {}
    Json(double v) : type(Num), n(v) {}
    Json(float v) : type(Num), n(v) {}
    Json(const char* v) : type(v ? Str : Null), s(v ? v : "") {}
    Json(const std::string& v) : type(Str), s(v) {}
    static Json Object() { Json j; j.type = Obj; return j; }
    static Json Array() { Json j; j.type = Arr; return j; }

    Json& operator[](const std::string& k) {  // object: get or add
        if (type != Obj) { type = Obj; o.clear(); }
        for (auto& p : o) if (p.first == k) return p.second;
        o.emplace_back(k, Json());
        return o.back().second;
    }
    const Json* get(const std::string& k) const {
        if (type != Obj) return nullptr;
        for (auto& p : o) if (p.first == k) return &p.second;
        return nullptr;
    }
    std::string str(const std::string& k, const std::string& def = "") const {
        const Json* j = get(k);
        if (!j) return def;
        if (j->type == Str) return j->s;
        if (j->type == Num || j->type == Bool) return j->dump();
        return def;
    }
    double num(const std::string& k, double def = 0) const {
        const Json* j = get(k);
        if (!j) return def;
        if (j->type == Num) return j->n;
        if (j->type == Bool) return j->b ? 1 : 0;
        if (j->type == Str && !j->s.empty()) return atof(j->s.c_str());
        return def;
    }
    bool flag(const std::string& k, bool def = false) const {
        const Json* j = get(k);
        if (!j) return def;
        if (j->type == Bool) return j->b;
        if (j->type == Num) return j->n != 0;
        if (j->type == Str) return j->s == "1" || j->s == "true" || j->s == "yes" || j->s == "on";
        return def;
    }
    void push(const Json& v) { if (type != Arr) { type = Arr; a.clear(); } a.push_back(v); }

    std::string dump() const { std::string out; write(out); return out; }
    void write(std::string& out) const {
        char buf[64];
        switch (type) {
        case Null: out += "null"; break;
        case Bool: out += b ? "true" : "false"; break;
        case Num:
            if (!std::isfinite(n)) { out += std::isnan(n) ? "\"nan\"" : (n > 0 ? "\"inf\"" : "\"-inf\""); break; }
            if (n == std::floor(n) && std::fabs(n) < 1e15) _snprintf_s(buf, _TRUNCATE, "%.0f", n);
            else _snprintf_s(buf, _TRUNCATE, "%.9g", n);
            out += buf;
            break;
        case Str: quote(out, s); break;
        case Arr:
            out += '[';
            for (size_t i = 0; i < a.size(); i++) { if (i) out += ','; a[i].write(out); }
            out += ']';
            break;
        case Obj:
            out += '{';
            for (size_t i = 0; i < o.size(); i++) {
                if (i) out += ',';
                quote(out, o[i].first);
                out += ':';
                o[i].second.write(out);
            }
            out += '}';
            break;
        }
    }
    // length of a valid UTF-8 sequence at v[i], else 0 (MissionDiff 2026-12-02)
    static size_t utf8len(const std::string& v, size_t i) {
        unsigned char c = (unsigned char)v[i];
        size_t n = (c >= 0xF0 && c <= 0xF4) ? 4 : (c >= 0xE0 && c <= 0xEF) ? 3 : (c >= 0xC2 && c <= 0xDF) ? 2 : 0;
        if (!n || i + n > v.size()) return 0;
        for (size_t k = 1; k < n; k++) if (((unsigned char)v[i + k] & 0xC0) != 0x80) return 0;
        return n;
    }
    static void quote(std::string& out, const std::string& v) {
        out += '"';
        for (size_t i = 0; i < v.size(); i++) {
            unsigned char c = (unsigned char)v[i];
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; _snprintf_s(b, _TRUNCATE, "\\u%04x", c); out += b; }
                else if (c < 0x80) out += (char)c;
                else if (size_t n = utf8len(v, i)) { out.append(v, i, n); i += n - 1; }
                // MissionDiff 2026-12-02 (Sound12): a byte that is not valid UTF-8 (a game string read from freed
                // memory) made the whole door answer unreadable (json.loads): it becomes U+FFFD
                else out += "\\ufffd";
            }
        }
        out += '"';
    }

    // parse; returns false on a syntax error
    static bool parse(const std::string& text, Json& out) {
        size_t i = 0;
        if (!value(text, i, out)) return false;
        ws(text, i);
        return i == text.size();
    }

private:
    static void ws(const std::string& t, size_t& i) { while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n')) i++; }
    static bool lit(const std::string& t, size_t& i, const char* w) {
        size_t n = strlen(w);
        if (t.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }
    static bool string(const std::string& t, size_t& i, std::string& out) {
        if (i >= t.size() || t[i] != '"') return false;
        i++;
        while (i < t.size() && t[i] != '"') {
            char c = t[i++];
            if (c != '\\') { out += c; continue; }
            if (i >= t.size()) return false;
            char e = t[i++];
            switch (e) {
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                if (i + 4 > t.size()) return false;
                unsigned cp = (unsigned)strtoul(t.substr(i, 4).c_str(), nullptr, 16);
                i += 4;
                if (cp < 0x80) out += (char)cp;
                else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
                else { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
                break;
            }
            default: out += e;
            }
        }
        if (i >= t.size()) return false;
        i++;
        return true;
    }
    static bool value(const std::string& t, size_t& i, Json& out) {
        ws(t, i);
        if (i >= t.size()) return false;
        char c = t[i];
        if (c == '{') {
            out = Object();
            i++;
            ws(t, i);
            if (i < t.size() && t[i] == '}') { i++; return true; }
            for (;;) {
                ws(t, i);
                std::string k;
                if (!string(t, i, k)) return false;
                ws(t, i);
                if (i >= t.size() || t[i] != ':') return false;
                i++;
                Json v;
                if (!value(t, i, v)) return false;
                out.o.emplace_back(k, v);
                ws(t, i);
                if (i < t.size() && t[i] == ',') { i++; continue; }
                if (i < t.size() && t[i] == '}') { i++; return true; }
                return false;
            }
        }
        if (c == '[') {
            out = Array();
            i++;
            ws(t, i);
            if (i < t.size() && t[i] == ']') { i++; return true; }
            for (;;) {
                Json v;
                if (!value(t, i, v)) return false;
                out.a.push_back(v);
                ws(t, i);
                if (i < t.size() && t[i] == ',') { i++; continue; }
                if (i < t.size() && t[i] == ']') { i++; return true; }
                return false;
            }
        }
        if (c == '"') { out = Json(""); return string(t, i, out.s); }
        if (lit(t, i, "true")) { out = Json(true); return true; }
        if (lit(t, i, "false")) { out = Json(false); return true; }
        if (lit(t, i, "null")) { out = Json(); return true; }
        const char* start = t.c_str() + i;
        char* end = nullptr;
        double d = strtod(start, &end);
        if (end == start) return false;
        i += end - start;
        out = Json(d);
        return true;
    }
};

}  // namespace door
