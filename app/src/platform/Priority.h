// Options' Priority (C# MainForm.SetPriority): the process's priority class.
#pragma once

namespace platform {

// 0 normal, 1 high. Raising it may need a privilege (Linux, macOS): then it
// stays as it is.
void ApplyPriority(int priority);

} // namespace platform
