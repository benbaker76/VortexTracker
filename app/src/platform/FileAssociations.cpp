#include "platform/FileAssociations.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <shlobj.h>
#include <windows.h>
#endif

namespace platform {

#if defined(_WIN32)

namespace {

std::wstring Wide(const std::string& s)
{
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.resize(static_cast<size_t>(n - 1));
    return w;
}

bool SetDefault(const std::wstring& key, const std::wstring& value)
{
    HKEY h = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, (L"Software\\Classes\\" + key).c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                        &h, nullptr) != ERROR_SUCCESS)
        return false;
    const LONG r = RegSetValueExW(h, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                                  static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(h);
    return r == ERROR_SUCCESS;
}

std::wstring GetDefault(const std::wstring& key)
{
    wchar_t buf[1024];
    DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, (L"Software\\Classes\\" + key).c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf,
                     &size) != ERROR_SUCCESS)
        return {};
    return buf;
}

} // namespace

bool ApplyFileAssociations(const std::vector<FileAssociation>& list)
{
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const std::wstring quoted = L"\"" + std::wstring(exe) + L"\"";
    bool changed = false;
    for (const FileAssociation& a : list) {
        const std::wstring ext = Wide(a.extension), prog = Wide(a.progId);
        // C# IsVortexFileAssociation: the extension points at our ProgID and
        // the ProgID opens this program
        const bool ours = GetDefault(ext) == prog && GetDefault(prog + L"\\shell\\open\\command") == quoted + L" \"%1\"";
        if (a.on == ours)
            continue;
        changed = true;
        // C# RemoveAssociation, then CreateAssociation when checked
        if (GetDefault(ext) == prog)
            RegDeleteTreeW(HKEY_CURRENT_USER, (L"Software\\Classes\\" + ext).c_str());
        RegDeleteTreeW(HKEY_CURRENT_USER, (L"Software\\Classes\\" + prog).c_str());
        if (a.on) {
            SetDefault(ext, prog);
            SetDefault(prog, Wide(a.description));
            SetDefault(prog + L"\\DefaultIcon", quoted + L",0");
            SetDefault(prog + L"\\shell\\open\\command", quoted + L" \"%1\"");
        }
    }
    if (changed)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

#else

bool ApplyFileAssociations(const std::vector<FileAssociation>&) { return false; }

#endif

} // namespace platform
