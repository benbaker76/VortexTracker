#include "editor/FileBrowser.h"

#include <algorithm>
#include <filesystem>
#include <system_error>

namespace fs = std::filesystem;

namespace editor {

namespace {

std::string Upper(std::string s)
{
    for (char& c : s)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
    return s;
}

bool IsSystemDirectory(const fs::path& p)
{
    static const char* sysDirs[] = {"$RECYCLE.BIN", "SYSTEM VOLUME INFORMATION", "WINDOWS", "PROGRAM FILES",
                                    "PROGRAM FILES (X86)", "RECOVERY", "PROGRAMDATA", ".TRASHES",
                                    ".TEMPORARYITEMS"};
    const std::string name = Upper(p.filename().string());
    return std::any_of(std::begin(sysDirs), std::end(sysDirs), [&](const char* d) { return name == d; });
}

bool LessNoCase(const std::string& a, const std::string& b) { return Upper(a) < Upper(b); }

std::vector<std::string> Roots()
{
    std::vector<std::string> roots;
#ifdef _WIN32
    for (char d = 'A'; d <= 'Z'; d++) {
        const std::string root = std::string(1, d) + ":\\";
        std::error_code ec;
        if (fs::exists(root, ec))
            roots.push_back(root);
    }
#else
    roots.push_back("/");
#endif
    return roots;
}

} // namespace

void FileBrowser::ReadDir()
{
    items.clear();
    error.clear();

    if (currentDir.empty()) {
        for (const std::string& r : Roots()) {
            std::string text = r;
            while (text.size() > 1 && (text.back() == '\\' || text.back() == '/'))
                text.pop_back();
            items.push_back({"[" + text + "]", r, true, false});
        }
        return;
    }

    std::vector<Item> dirs, files;
    std::error_code ec;
    fs::directory_iterator it(currentDir, fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        error = "Error Reading Directory: " + ec.message();
        return;
    }
    for (const fs::directory_entry& e : it) {
        std::error_code ec2;
        const fs::path& p = e.path();
        if (e.is_directory(ec2)) {
            if (!IsSystemDirectory(p))
                dirs.push_back({"[" + p.filename().string() + "]", p.string(), true, false});
        } else if (e.is_regular_file(ec2)) {
            std::string ext = p.extension().string();
            if (!ext.empty() && ext[0] == '.')
                ext.erase(0, 1);
            if (Upper(ext) == Upper(fileExt))
                files.push_back({p.filename().string(), p.string(), false, false});
        }
    }
    const auto byText = [](const Item& a, const Item& b) { return LessNoCase(a.text, b.text); };
    std::sort(dirs.begin(), dirs.end(), byText);
    std::sort(files.begin(), files.end(), byText);

    items.push_back({"[..]", "", true, true});
    items.insert(items.end(), dirs.begin(), dirs.end());
    items.insert(items.end(), files.begin(), files.end());
}

void FileBrowser::InitDir(const std::string& fallbackDir)
{
    std::error_code ec;
    if (!currentDir.empty() && !fs::is_directory(currentDir, ec)) {
        error = "Directory \"" + currentDir + "\" Is Not Found.";
        currentDir = (!fallbackDir.empty() && fs::is_directory(fallbackDir, ec)) ? fallbackDir : std::string();
        const std::string keep = error;
        ReadDir();
        error = keep;
        return;
    }
    ReadDir();
}

FileBrowser::OpenResult FileBrowser::Open(int index)
{
    OpenResult result;
    if (index < 0 || index >= static_cast<int>(items.size()))
        return result;
    const Item item = items[static_cast<size_t>(index)];

    if (item.isUp) {
        fs::path dir = fs::path(currentDir);
        std::error_code ec;
        fs::path abs = fs::absolute(dir, ec);
        abs = abs.lexically_normal();
        std::string s = abs.string();
        while (s.size() > 1 && (s.back() == '/' || s.back() == '\\') && abs.root_path().string() != s)
            s.pop_back();
        abs = fs::path(s);
        const fs::path parent = abs.parent_path();
        // at a root: back to the list of roots
        currentDir = (parent == abs || abs == abs.root_path()) ? std::string() : parent.string();
        InitDir();
        result.navigated = true;
    } else if (item.isDir) {
        currentDir = item.path;
        InitDir();
        result.navigated = true;
    } else {
        std::error_code ec;
        if (!fs::is_regular_file(item.path, ec)) {
            error = "File \"" + item.path + "\" Is Not Found.";
            InitDir();
            return result;
        }
        result.file = item.path;
    }
    return result;
}

int FileBrowser::IndexOf(const std::string& text) const
{
    for (size_t i = 0; i < items.size(); i++)
        if (items[i].text == text)
            return static_cast<int>(i);
    return -1;
}

} // namespace editor
