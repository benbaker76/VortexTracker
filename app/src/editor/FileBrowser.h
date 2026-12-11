// The data side of the samples/ornaments file browser (port of the C#
// FileBrowser list box, FileBrowser.cs): a folder's sub-folders and its
// .vts / .vto files, "[..]" to go up, and the roots (drives on Windows) when
// the folder is empty. The host draws the items and calls Open() on a click
// (preview) or a double click / Enter (load).
#pragma once

#include <string>
#include <vector>

namespace editor {

class FileBrowser {
public:
    struct Item {
        std::string text;  // as listed: "[..]", "[folder]", "[C:]" or "file.vts"
        std::string path;  // the full path (empty for "[..]")
        bool isDir = false;
        bool isUp = false;
    };

    // ext without the dot: "vts" or "vto".
    explicit FileBrowser(std::string ext = "vts") : fileExt(std::move(ext)) {}

    std::string fileExt;
    std::string currentDir;  // empty: the roots
    std::vector<Item> items;
    std::string error;       // set when the folder cannot be read

    // ReadDir: lists currentDir (folders sorted, then files sorted, case
    // insensitively; system folders hidden).
    void ReadDir();
    // InitDir: falls back to `fallbackDir` (or the roots) if currentDir is gone.
    void InitDir(const std::string& fallbackDir = {});

    struct OpenResult {
        bool navigated = false;  // the list changed (entered a folder / went up)
        std::string file;        // a file was chosen: load it (or preview it)
    };
    // OpenItem: a folder is entered, "[..]" goes up, a file is returned.
    OpenResult Open(int index);
    // The index of the item with this text, or -1 (GetIndex).
    int IndexOf(const std::string& text) const;
};

} // namespace editor
