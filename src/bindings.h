#pragma once

#include <QString>
#include <functional>

class QObject;

namespace winakase {
namespace wm {
class Hotkeys;
class WindowManager;
} // namespace wm

// Omarchy's default hotkeys (default/hypr/bindings/*.lua) that winakase can honour:
// - the workspace bindings from tiling.lua, reproduced here (they are a Lua loop);
// - every `o.bind("<chord>", "<description>", { panel = "<plugin>" })`, read from the files.
// TODO: embed Lua and evaluate Omarchy's bindings for real.
void setupBindings(wm::Hotkeys& hotkeys, wm::WindowManager& wm, const QString& omarchyPath,
                   std::function<QObject*()> shellRoot);

} // namespace winakase
