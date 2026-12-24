#pragma once

#include <QString>
#include <QStringList>

#include <functional>

class QObject;

namespace winakase {
namespace wm { class Hotkeys; }

// The user's own keys, ~/.config/hypr/bindings.lua, as Omarchy has them: o.bind, o.rebind,
// o.bind_toggle, hl.bind and hl.unbind, one after the other over Omarchy's. The statements
// are read, not run: Lua's own logic round them is not followed. Returns what couldn't be
// taken, "line 12: ...".
QStringList applyUserKeys(wm::Hotkeys& hotkeys, const QString& file, const std::function<QObject*()>& shellRoot);

} // namespace winakase
