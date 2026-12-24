#pragma once

// Which block of ten workspaces each monitor gets when monitors come and go. A monitor is
// known by itself, not by its place or Windows' name for it: a dock renames both.

#include <QHash>
#include <QList>
#include <QString>

namespace winakase::wm {

struct BlockPlan {
  QHash<QString, int> blocks;      // monitor -> block
  QHash<QString, QString> replaces; // monitor -> the one that went and whose block it takes
};

// `now`: the monitors there are, left to right. `before`: those there were, with their
// blocks. `remembered`: the block each monitor had when it was last here; brought up to date.
//   - a monitor that stayed keeps its block, one that is back gets its own if it is free;
//   - a new one takes the place of one that went (a remote session's screen, another
//     monitor on the same cable), so its workspaces go on where they were;
//   - else it gets the lowest free block.
BlockPlan planBlocks(const QList<QString>& now, const QHash<QString, int>& before, QHash<QString, int>& remembered);

} // namespace winakase::wm
