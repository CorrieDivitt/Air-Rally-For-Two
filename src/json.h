// SPDX-License-Identifier: GPL-3.0-or-later
// A small JSON reader, enough for the files our own importer writes.
#pragma once
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

struct Json {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    double number = 0;
    std::string text;
    std::vector<Json> items;
    std::map<std::string, Json> fields;

    bool has(const std::string& k) const { return fields.count(k) != 0; }
    const Json& operator[](const std::string& k) const {
        auto it = fields.find(k);
        if (it == fields.end()) throw std::runtime_error("missing \"" + k + "\" in the imported data");
        return it->second;
    }
    const Json& at(size_t i) const { return items.at(i); }
    size_t size() const { return items.size(); }
    bool null() const { return type == Null; }
    double num() const { return number; }
    float f() const { return static_cast<float>(number); }
    int i() const { return static_cast<int>(number); }
    bool b() const { return number != 0; }

    static Json parse(const std::string& s) {
        size_t p = 0;
        Json v = value(s, p);
        return v;
    }
    static Json load(const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) throw std::runtime_error("cannot open " + path);
        std::stringstream ss;
        ss << in.rdbuf();
        return parse(ss.str());
    }

private:
    static void space(const std::string& s, size_t& p) {
        while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
    }
    static std::string str(const std::string& s, size_t& p) {
        std::string out;
        for (++p; p < s.size() && s[p] != '"'; ++p) {
            if (s[p] == '\\' && p + 1 < s.size()) ++p;
            out += s[p];
        }
        ++p;
        return out;
    }
    static Json value(const std::string& s, size_t& p) {
        space(s, p);
        if (p >= s.size()) throw std::runtime_error("unexpected end of JSON");
        Json v;
        const char c = s[p];
        if (c == '{' || c == '[') {
            const char close = c == '{' ? '}' : ']';
            v.type = c == '{' ? Object : Array;
            ++p;
            for (space(s, p); p < s.size() && s[p] != close; space(s, p)) {
                if (s[p] == ',') { ++p; continue; }
                if (v.type == Object) {
                    std::string k = str(s, p);
                    space(s, p);
                    ++p;  // ':'
                    v.fields[k] = value(s, p);
                } else {
                    v.items.push_back(value(s, p));
                }
            }
            ++p;
        } else if (c == '"') {
            v.type = String;
            v.text = str(s, p);
        } else if (s.compare(p, 4, "true") == 0) {
            v.type = Bool; v.number = 1; p += 4;
        } else if (s.compare(p, 5, "false") == 0) {
            v.type = Bool; p += 5;
        } else if (s.compare(p, 4, "null") == 0) {
            p += 4;
        } else {
            char* end = nullptr;
            v.type = Number;
            v.number = std::strtod(s.c_str() + p, &end);
            if (end == s.c_str() + p) throw std::runtime_error("bad JSON");
            p = end - s.c_str();
        }
        return v;
    }
};
