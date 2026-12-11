// libvt: a minimal .ini reader/writer (port of LibVT/FileIO/IniFile.cs).
//
// Sections and keys keep their insertion order (as the C# Dictionary did)
// and are case-sensitive. Values are converted as the C# TypeConverters did
// for the types the app uses: string, bool ("True"/"False", any case),
// integers (decimal; "0x"/"#" hex accepted on read), floating point, and
// enums (by number, or by name where IniEnumNames<T> is specialised).
#pragma once

#include "vt/Constants.h"

#include <array>
#include <iosfwd>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace vt {

// Specialise to let IniFile read/write an enum by its C# member names.
template <class T>
struct IniEnumNames {
    static constexpr bool Defined = false;
};

template <>
struct IniEnumNames<FeaturesLevel> {
    static constexpr bool Defined = true;
    static constexpr std::array<std::pair<std::string_view, FeaturesLevel>, 4> Names{{
        {"PT35", FeaturesLevel::PT35},
        {"VTII_PT36", FeaturesLevel::VTII_PT36},
        {"PT37", FeaturesLevel::PT37},
        {"AutoDetect", FeaturesLevel::AutoDetect},
    }};
};

class IniFile {
public:
    // Line ending used by Save*. C#'s StreamWriter used Environment.NewLine.
#ifdef _WIN32
    inline static std::string NewLine = "\r\n";
#else
    inline static std::string NewLine = "\n";
#endif

    IniFile() = default;
    // Loads the file, creating it empty if it does not exist
    // (FileMode.OpenOrCreate). Save() writes back to it.
    explicit IniFile(const std::string& fileName);
    explicit IniFile(std::istream& stream);

    void Save();  // std::logic_error if constructed without a file name
    void SaveToFile(const std::string& fileName);
    void SaveToStream(std::ostream& stream);

    void AddSection(const std::string& section);
    void RemoveSection(const std::string& section);

    void SetValue(const std::string& section, const std::string& key, const std::string& value);
    void SetValue(const std::string& section, const std::string& key, const char* value)
    {
        SetValue(section, key, std::string(value ? value : ""));
    }
    template <class T>
    void SetValue(const std::string& section, const std::string& key, const T& value)
    {
        SetValue(section, key, ToIniString(value));
    }

    std::string GetValue(const std::string& section, const std::string& key, const std::string& defaultValue = "");
    std::string GetValue(const std::string& section, const std::string& key, const char* defaultValue)
    {
        return GetValue(section, key, std::string(defaultValue ? defaultValue : ""));
    }
    template <class T>
    T GetValue(const std::string& section, const std::string& key, T defaultValue = T())
    {
        const std::string* value = Find(section, key);
        if (value == nullptr)
            return defaultValue;
        std::optional<T> converted = FromIniString<T>(*value);
        return converted ? *converted : defaultValue;
    }

    bool ContainsKey(const std::string& section, const std::string& key) const;
    void RemoveKey(const std::string& section, const std::string& key);

    std::vector<std::string> EnumerateSections() const;
    std::vector<std::string> EnumerateKeys(const std::string& section) const;

    // Conversions (C# ToString() / TypeConverter.ConvertFromString).
    static std::string BoolToString(bool value) { return value ? "True" : "False"; }
    static std::optional<bool> ParseBool(std::string_view s);
    static std::optional<long long> ParseInteger(std::string_view s);
    static std::optional<double> ParseDouble(std::string_view s);
    static std::string DoubleToString(double value);

    template <class T>
    static std::string ToIniString(const T& value)
    {
        if constexpr (std::is_same_v<T, bool>)
            return BoolToString(value);
        else if constexpr (std::is_enum_v<T>) {
            if constexpr (IniEnumNames<T>::Defined) {
                for (const auto& [name, v] : IniEnumNames<T>::Names)
                    if (v == value)
                        return std::string(name);
            }
            return std::to_string(static_cast<long long>(value));
        } else if constexpr (std::is_integral_v<T>)
            return std::to_string(value);
        else if constexpr (std::is_floating_point_v<T>)
            return DoubleToString(static_cast<double>(value));
        else
            return std::string(value);
    }

    template <class T>
    static std::optional<T> FromIniString(const std::string& s)
    {
        if constexpr (std::is_same_v<T, std::string>)
            return s;
        else if constexpr (std::is_same_v<T, bool>)
            return ParseBool(s);
        else if constexpr (std::is_enum_v<T>) {
            if constexpr (IniEnumNames<T>::Defined) {
                const std::string t = Lower(Trim(s));
                for (const auto& [name, v] : IniEnumNames<T>::Names)
                    if (Lower(name) == t)
                        return v;
            }
            if (auto n = ParseInteger(s))
                return static_cast<T>(*n);
            return std::nullopt;
        } else if constexpr (std::is_integral_v<T>) {
            auto n = ParseInteger(s);
            if (!n || *n < static_cast<long long>(std::numeric_limits<T>::min()) ||
                (*n > 0 && static_cast<unsigned long long>(*n) > static_cast<unsigned long long>(std::numeric_limits<T>::max())))
                return std::nullopt;
            return static_cast<T>(*n);
        } else if constexpr (std::is_floating_point_v<T>) {
            auto d = ParseDouble(s);
            if (!d)
                return std::nullopt;
            return static_cast<T>(*d);
        } else
            return std::nullopt;
    }

private:
    using Section = std::vector<std::pair<std::string, std::string>>;
    std::vector<std::pair<std::string, Section>> _data;
    std::string _fileName;

    void LoadFromFile(const std::string& fileName);
    void LoadFromStream(std::istream& stream);
    Section* FindSection(const std::string& section);
    const Section* FindSection(const std::string& section) const;
    const std::string* Find(const std::string& section, const std::string& key) const;

    static std::string Trim(std::string_view s);
    static std::string Lower(std::string_view s);
};

} // namespace vt
