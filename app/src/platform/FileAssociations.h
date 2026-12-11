// Options' File Associations (C# MainForm.SetFileAssociations): on Windows
// the checked extensions open in this program (HKCU\Software\Classes:
// extension -> ProgID -> open command and icon), the unchecked ones lose a
// Vortex Tracker association. Elsewhere the desktop takes associations from
// the package's metadata: nothing is written.
#pragma once

#include <string>
#include <vector>

namespace platform {

struct FileAssociation {
    std::string extension;    // ".vt2"
    std::string progId;       // "VortexTracker2"
    std::string description;  // "VortexTracker 2 Module"
    bool on = false;
};

// false if the platform has nothing to apply.
bool ApplyFileAssociations(const std::vector<FileAssociation>& list);

} // namespace platform
