// libvt: port of LibVT/FileIO/IniFile.cs.

#include "vt/IniFile.h"

#include "vt/Helpers.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <istream>
#include <iterator>
#include <ostream>
#include <sstream>
#include <stdexcept>

namespace vt {

IniFile::IniFile(const std::string& fileName)
    : _fileName(fileName)
{
    LoadFromFile(fileName);
}

IniFile::IniFile(std::istream& stream)
{
    LoadFromStream(stream);
}

void IniFile::LoadFromFile(const std::string& fileName)
{
    // FileMode.OpenOrCreate
    if (!std::filesystem::exists(fileName)) {
        std::ofstream create(fileName, std::ios::binary);
        if (!create.is_open())
            throw std::runtime_error("Could not create file: " + fileName);
    }
    std::ifstream stream(fileName, std::ios::binary);
    if (!stream.is_open())
        throw std::runtime_error("Could not open file: " + fileName);
    LoadFromStream(stream);
}

void IniFile::LoadFromStream(std::istream& stream)
{
    std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0)
        text.erase(0, 3);
    std::istringstream reader(Helpers::SanitizeUtf8(text));

    std::string line;
    std::optional<std::string> currentSection;

    while (Helpers::StreamReadLine(reader, line)) {
        line = Helpers::Trim(line);

        // Ignore comments
        if (line.starts_with("#"))
            continue;

        if (line.starts_with("[") && line.ends_with("]")) {
            currentSection = Helpers::Trim(Helpers::Substring(line, 1, static_cast<int>(line.size()) - 2));
            AddSection(*currentSection);
        } else if (currentSection && line.find('=') != std::string::npos) {
            const size_t eq = line.find('=');
            const std::string key = Helpers::Trim(line.substr(0, eq));
            const std::string value = Helpers::Trim(line.substr(eq + 1));
            SetValue(*currentSection, key, value);
        }
    }
}

void IniFile::Save()
{
    if (_fileName.empty())
        throw std::logic_error("IniFile::Save: no file name");
    SaveToFile(_fileName);
}

void IniFile::SaveToFile(const std::string& fileName)
{
    std::ofstream stream(fileName, std::ios::binary | std::ios::trunc);
    if (!stream.is_open())
        throw std::runtime_error("Could not open file: " + fileName);
    SaveToStream(stream);
}

void IniFile::SaveToStream(std::ostream& stream)
{
    for (const auto& [section, values] : _data) {
        stream << '[' << section << ']' << NewLine;
        for (const auto& [key, value] : values)
            stream << key << '=' << value << NewLine;
    }
}

IniFile::Section* IniFile::FindSection(const std::string& section)
{
    for (auto& [name, values] : _data)
        if (name == section)
            return &values;
    return nullptr;
}

const IniFile::Section* IniFile::FindSection(const std::string& section) const
{
    for (const auto& [name, values] : _data)
        if (name == section)
            return &values;
    return nullptr;
}

const std::string* IniFile::Find(const std::string& section, const std::string& key) const
{
    if (const Section* s = FindSection(section))
        for (const auto& [k, v] : *s)
            if (k == key)
                return &v;
    return nullptr;
}

void IniFile::AddSection(const std::string& section)
{
    if (FindSection(section) == nullptr)
        _data.emplace_back(section, Section{});
}

void IniFile::RemoveSection(const std::string& section)
{
    for (auto it = _data.begin(); it != _data.end(); ++it)
        if (it->first == section) {
            _data.erase(it);
            return;
        }
}

void IniFile::SetValue(const std::string& section, const std::string& key, const std::string& value)
{
    AddSection(section);
    Section& s = *FindSection(section);
    for (auto& [k, v] : s)
        if (k == key) {
            v = value;
            return;
        }
    s.emplace_back(key, value);
}

std::string IniFile::GetValue(const std::string& section, const std::string& key, const std::string& defaultValue)
{
    const std::string* value = Find(section, key);
    return value ? *value : defaultValue;
}

bool IniFile::ContainsKey(const std::string& section, const std::string& key) const
{
    return Find(section, key) != nullptr;
}

void IniFile::RemoveKey(const std::string& section, const std::string& key)
{
    if (Section* s = FindSection(section))
        for (auto it = s->begin(); it != s->end(); ++it)
            if (it->first == key) {
                s->erase(it);
                return;
            }
}

std::vector<std::string> IniFile::EnumerateSections() const
{
    std::vector<std::string> r;
    for (const auto& [name, values] : _data)
        r.push_back(name);
    return r;
}

std::vector<std::string> IniFile::EnumerateKeys(const std::string& section) const
{
    std::vector<std::string> r;
    if (const Section* s = FindSection(section))
        for (const auto& [k, v] : *s)
            r.push_back(k);
    return r;
}

std::optional<bool> IniFile::ParseBool(std::string_view s)
{
    const std::string t = Lower(Trim(s));
    if (t == "true")
        return true;
    if (t == "false")
        return false;
    return std::nullopt;
}

std::optional<long long> IniFile::ParseInteger(std::string_view s)
{
    const std::string t = Trim(s);
    // Int32Converter: "0x"/"&h"/"#" prefixes mean hex.
    std::string_view v = t;
    int base = 10;
    if (v.starts_with("0x") || v.starts_with("0X") || v.starts_with("&h") || v.starts_with("&H")) {
        v.remove_prefix(2);
        base = 16;
    } else if (v.starts_with("#")) {
        v.remove_prefix(1);
        base = 16;
    }
    if (base == 10 && v.starts_with("+"))
        v.remove_prefix(1);
    if (v.empty())
        return std::nullopt;
    long long n = 0;
    const auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), n, base);
    if (ec != std::errc() || end != v.data() + v.size())
        return std::nullopt;
    return n;
}

std::optional<double> IniFile::ParseDouble(std::string_view s)
{
    const std::string t = Trim(s);
    if (t.empty())
        return std::nullopt;
    char* end = nullptr;
    const double d = std::strtod(t.c_str(), &end);
    if (end != t.c_str() + t.size())
        return std::nullopt;
    return d;
}

std::string IniFile::DoubleToString(double value)
{
    // Shortest round-trip form, as .NET Core's double.ToString(): the fewest
    // significant digits that read back as the same double. (Not
    // std::to_chars: its floating-point overloads need macOS 13.3.)
    char buf[64];
    if (value == std::trunc(value) && std::fabs(value) < 1e15) {  // 1750000, not 1.75e+06
        std::snprintf(buf, sizeof buf, "%.0f", value);
        return buf;
    }
    for (int precision = 1; precision <= 17; precision++) {
        std::snprintf(buf, sizeof buf, "%.*g", precision, value);
        if (std::strtod(buf, nullptr) == value)
            break;
    }
    std::string s(buf);
    for (char& c : s)
        if (c == ',')  // a C locale with a decimal comma
            c = '.';
    return s;
}

std::string IniFile::Trim(std::string_view s)
{
    return Helpers::Trim(s);
}

std::string IniFile::Lower(std::string_view s)
{
    return Helpers::ToLower(s);
}

} // namespace vt
