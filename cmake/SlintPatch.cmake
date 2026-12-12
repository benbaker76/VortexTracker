# Run by Slint's FetchContent as its PATCH_COMMAND, in Slint's source folder.
#
# Slint 1.19's macOS system tray (internal/core/items/system_tray/appkit.rs)
# uses NSControlStateValueOn and NSMenuItem::setState, which objc2-app-kit
# only has with its "NSCell" feature, and i-slint-core doesn't ask for it:
# with the winit backend on, winit's own objc2-app-kit features bring it in;
# with it off, as here, the build fails. Add the feature (once).
set(_toml internal/core/Cargo.toml)
file(READ ${_toml} _text)
if(NOT _text MATCHES "\"NSCell\"")
    string(REPLACE "\"NSMenuItem\", \"NSApplication\"" "\"NSMenuItem\", \"NSCell\", \"NSApplication\"" _patched "${_text}")
    if(_patched STREQUAL _text)
        message(FATAL_ERROR "SlintPatch.cmake: objc2-app-kit's feature list in ${_toml} has changed; update the patch")
    endif()
    file(WRITE ${_toml} "${_patched}")
    message(STATUS "Slint: added objc2-app-kit's NSCell feature (macOS tray without winit)")
endif()
