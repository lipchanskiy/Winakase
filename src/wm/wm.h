#pragma once

// winakase-wm: per-monitor workspaces over plain Win32 top-level windows.
//
// Like Omarchy's Hyprland setup every monitor owns a block of ten workspaces
// (monitor 0: 1-10, monitor 1: 11-20, ...). Windows of workspaces that are not
// shown are hidden with SW_HIDE; every window hidden by us is persisted so a
// crash can never leave a user's windows invisible (see restoreFromJournal()).

#include <QDeadlineTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QScreen>
#include <QSet>
#include <QSize>
#include <QString>
#include <QTimer>

#include <map>

#include <windows.h>

#include "rules.h"
#include "border.h"
#include "dwindle.h"
#include "scrolling.h"
#include "groupbar.h"



namespace winakase::wm {

// Brings hwnd to the foreground even when Windows' foreground lock would refuse.
// Returns whether it got there.
bool takeForeground(HWND hwnd);

QString screenName(const QString& deviceName); // as ShellScreen::name() has it
// The same for a screen of Qt's, whose own name is the monitor's model when it has one
// ("TYPE-C", twice for two alike) and Windows' name only when it has none.
QString screenName(const QScreen* screen);

// A monitor as Windows has it now, in physical pixels.
struct LiveMonitor {
  QString id; // the device itself (monitors.cpp)
  QString name;
  QRect full, work;
  QScreen* screen = nullptr;
  HMONITOR handle = nullptr; // what Qt's screen is matched by
};
QList<LiveMonitor> liveMonitors();

// The visible bounds of a window: without the invisible resize borders Windows adds.
QRect visibleRect(HWND hwnd);

// A window's place on a monitor, from its corner.
struct Spot {
  QString monitor;
  QRect rect;
};

struct Window {
  HWND hwnd = nullptr;
  int workspace = 0;
  bool hiddenByUs = false;
  bool cloakedByUs = false;    // hidden by cloaking (else SW_HIDE)
  bool unmanageable = false; // e.g. elevated windows we can't hide (UIPI)
  bool tiled = false;
  bool minimizedTiled = false;
  bool userFloating = false;
  bool inMoveSize = false;
  int group = 0;               // a group of tabs sharing one tile (Super+G)
  bool groupHidden = false;    // in a group, not the window it shows (cloaked)
  bool scrolledOut = false;    // scrolling layout: its column is out of view (cloaked)
  bool topmostByUs = false;    // floating over the tiles: in Windows' topmost band
  bool placing = false;        // new, kept cloaked until the layout has placed it     // the user is moving or sizing it by its frame   // floated with Super+T: stays free // tiled, then minimized: tiles again when restored
  int fullscreen = 0;          // 1 full screen, 2 full width (the work area)
  RECT beforeFullscreen{};
  QRect tileRect;              // where the layout last put it (visible bounds)
  bool hasPlacement = false;   // as it was before it was first tiled
  bool savedMaximized = false;
  bool savedMinimized = false; // then savedRect is its restored placement (GetWindowPlacement)
  RECT savedRect{};            // physical pixels, GetWindowRect
  bool transparent = false;    // see-through: layered by us
  int opacityToggle = 0;       // Super+Backspace: 1 more see-through than its rule, -1 less
  int alpha = 255;             // what it has now
  bool pinned = false;         // floating, on every workspace of its monitor (Super+O)
  QStringList tags;            // Omarchy's scripts keep notes on a window in them
  QSize askedSize;             // the size last asked for: it gets there on its own time
  qint64 askedAt = 0;
  Ruled rule;                  // what the window rules say of it
  bool game = false;           // tagged so: left alone, but for its workspace
  Spot spot, spotBefore;       // where it floats, and where before it last moved
  qint64 spotAt = 0;
  QHash<QString, QRect> away;  // where it was on monitors that are gone
  QString title;
  QString className;
  QString processName;
};

struct Monitor {
  QPointer<QScreen> screen;
  QString id;     // the device: it keeps its workspaces when it comes back
  QString name;   // matches ShellScreen::name()
  int block = 0;  // workspaces block * 10 + 1 .. block * 10 + 10
  int activeWorkspace = 1;
  int previousWorkspace = 0;
};

class WindowManager : public QObject {
  Q_OBJECT

public:
  static constexpr int kSlots = 10;

  explicit WindowManager(const QString& journalPath, QObject* parent = nullptr);
  ~WindowManager() override;

  static WindowManager* instance();
  // The files of window rules, the later ones over the earlier; what couldn't be read.
  QStringList loadRules(const QStringList& files);
  // Closes the open special workspace, back to the workspace beneath.
  void dismissSpecial();

  // Shows every window a previous (crashed) run hid. Safe to call without a running WM.
  static int restoreFromJournal(const QString& journalPath);

  void start();
  void restoreAll();
  // Lays every shown workspace out again (the work area changed: the bar reserved its edge).
  void relayoutShown();

  const QList<Monitor>& monitors() const { return mMonitors; }
  QList<Window> windows() const { return mWindows.values(); }
  int focusedMonitor() const { return mFocusedMonitor; }
  // Where a window that names no screen opens, as on Hyprland. Null when that isn't known.
  QScreen* focusedScreen() const { return mFocusedMonitor >= 0 && mFocusedMonitor < mMonitors.size() ? mMonitors[mFocusedMonitor].screen : nullptr; }
  int monitorIndexByName(const QString& name) const;
  int monitorOfWorkspace(int id) const;
  HWND activeWindow() const { return mActive; }
  int workspaceOf(HWND hwnd) const;

  // Hyprland-style operations.
  void focusWorkspace(int id);
  void focusSlot(int slot, int monitor = -1);
  void focusRelative(int delta);        // "m+1" / "m-1": next/prev existing on monitor
  void focusPreviousOnMonitor();        // "previous_per_monitor"
  void moveActiveToWorkspace(int id, bool follow);
  void moveActiveToSlot(int slot, bool follow);

  // Tiling (Hyprland's dwindle) and window commands from Omarchy's tiling.lua.
  QString layoutOf(int workspace) const;
  void setLayout(int workspace, const QString& mode); // "dwindle", "floating" or "scrolling"
  // For workspaces without a layout of their own. One with windows keeps what it has.
  QString defaultLayout() const { return mDefaultLayout; }
  void setDefaultLayout(const QString& mode);
  bool animationsOn() const { return mRules.look().animations && !mNoAnimations; }
  bool roundedCorners() const { return mRounded; }
  void cycleLayout(bool back);
  void closeActive();
  void toggleFloating();
  void toggleFullscreen(int mode);
  void toggleSplit();
  void focusDirection(QChar dir); // l r u d
  void swapDirection(QChar dir);
  void resizeActive(int dx, int dy); // logical pixels, Hyprland's resizeactive
  // Monitors (Omarchy's o.workspaces.move_to_monitor / move_window_to_monitor,
  // focusmonitor).
  void focusMonitorRelative(int delta);
  void moveActiveToMonitor(QChar dir);
  void moveWorkspaceToMonitor(QChar dir);
  // Hyprland's cycle_next: the next (or previous) window of the shown workspace.
  void cycleWindows(bool next);
  // Special workspaces ("special:scratchpad", "special:qconsole"): shown over the
  // monitor's workspace and hidden again with the same key.
  void toggleSpecial(const QString& name);
  void moveActiveToSpecial(const QString& name, bool follow);
  // Where tiles go on a workspace (physical pixels), and the gap between them.
  QRect tilingArea(int workspace, int* gap) const;
  int activeWorkspace() const { return mMonitors.isEmpty() ? 1 : mMonitors[mFocusedMonitor].activeWorkspace; }

  void activate(HWND hwnd);
  // Hyprland's focuswindow: shows the window's workspace if hidden, then activates it.
  void focusWindow(HWND hwnd);
  HWND target();
  // Runs a command on this window instead of the active one (Hyprland's window = "address:...").
  void withTarget(HWND hwnd, const std::function<void()>& command);
  void togglePin();
  void toggleTransparency();
  bool consoleShown() const { return mSpecialShown && isConsole(mSpecialShown); }
  bool consoleFocused() const {
    const auto it = mWindows.constFind(mActive);
    return consoleShown() && it != mWindows.cend() && it->workspace == mSpecialShown && GetForegroundWindow() == mActive;
  }
  bool seedConsole(); // asks for its agent when the console is open and empty
  void tagWindow(const QString& tag); // "+name", "-name" or "name" to toggle
  void centerWindow();
  COLORREF borderColor() const { return mBorderColor; }
  void moveWindowTo(int x, int y);        // logical pixels, as hyprctl gives them
  void resizeWindowTo(int width, int height);
  QString specialName(int id) const { return mSpecialIds.key(id); }
  // Omarchy's window toggles (~/.local/state/omarchy/toggles/hypr): what `hyprctl reload` re-reads.
  void reloadConfig();

  // Super + mouse: move (or resize) the window under the cursor. begin runs inside the
  // mouse hook: it only decides and records.
  bool beginMouseDrag(bool resize, POINT at);
  void mouseDragMove(POINT at);
  void mouseDragEnd(POINT at);
  // Hyprland's follow_mouse = 1: the window under the pointer gets the focus.
  void focusUnderPointer(POINT at);

  // Omarchy's active border (theme's hyprland_active_border, else its accent).
  void reloadTheme();

  // Called from the WinEvent hook.
  void onWinEvent(DWORD event, HWND hwnd);

signals:
  void workspacesChanged();
  void monitorsChanged();
  void windowsChanged();
  void activeWindowChanged();
  // Hyprland socket2-style events, e.g. ("workspace", "3").
  void rawEvent(const QString& name, const QString& data);
  void consoleEmpty(); // the Quake console opened with nothing in it

private:
  void logLeftovers(int id);
  void applyRules(Window& w);
  void placeByRule(Window& w);
  bool coversMonitor(HWND hwnd) const;
  void displayResized();
  void gameOver(); // the screen is the desktop's again
  void updateInhibit();
  Rules mRules;
  bool mGameScreen = false;
  HANDLE mInhibit = nullptr; // Windows' request to keep the screen on
  bool mInhibited = false;
  // monitors.cpp
  void watchMonitors();
  void rebuildMonitors();
  int moveWorkspaces(const QHash<QString, int>& before, int focusedWorkspace);
  void renumber(int from, int to);
  void noteSpot(Window& w);
  void placeFloating();
  struct Guest {
    QString monitor; // where the workspace is at home, and as which of its ten
    int slot = 0;
  };
  QHash<int, Guest> mGuests;
  QHash<QString, int> mBlocks, mLastShown; // by monitor, also those that are gone
  QTimer* mMonitorTimer = nullptr;
  int mMonitorTries = 0; // for a monitor Windows has and Qt doesn't yet
  qint64 mMonitorsChangedAt = 0;
  void scanWindows();
  bool isManageable(HWND hwnd) const;
  void manage(HWND hwnd);
  void unmanage(HWND hwnd);
  int monitorIndexOf(HWND hwnd) const;
  void setShown(Window& w, bool shown);
  void writeJournal() const;
  void updateActive(HWND hwnd);
  int activeOn(int monitor) const;

  bool monitorRects(int monitor, QRect* full, QRect* work) const;
  qreal scaleOf(int monitor) const;
  void tile(Window& w);
  void untile(Window& w);
  void relayout(int workspace, int attempt = 0);
  bool shouldTile(HWND hwnd) const;
  bool isDialog(HWND hwnd) const;
  void raiseFloating(int workspace);
  void updateFloatingLayer();
  // Groups (Hyprland's togglegroup, moveintogroup, moveoutofgroup, changegroupactive).
public:
  void toggleGroup();
  void moveIntoGroup(QChar dir);
  void moveOutOfGroup();
  void groupCycle(int delta);
  void groupActivate(int index); // 1-based
private:
  struct Group {
    QList<HWND> members;
    HWND shown = nullptr;
    QRect barRect; // physical pixels, above the shown window
    std::unique_ptr<GroupBar> bar;
  };
  void joinGroup(Window& w, int group);
  // Takes the window out of its group; the group shows another of its windows in its
  // tile. True when the window keeps the tile (it was the group's last).
  bool leaveGroup(Window& w);
  void showInGroup(int group, HWND hwnd);
  void scheduleGroupBars();
  void updateGroupBars();
  std::map<int, Group> mGroups;
  int mNextGroup = 1;
  bool mGroupBarsPending = false;
  COLORREF mThemeBackground = RGB(0x2e, 0x34, 0x40);
  COLORREF mThemeForeground = RGB(0xd8, 0xde, 0xe9);
  void focusTile(HWND hwnd);
  bool tileableStyle(HWND hwnd) const;
  HWND lastFocusedTiled(int workspace, HWND except) const;
  HWND neighbour(HWND from, QChar dir, bool tiledOnly) const;
  void tileNewWindow(HWND hwnd);
  bool tooCrowded(int workspace, HWND incoming = nullptr) const;
  void measureMinSize(Window& w);
  void showPlaced(HWND hwnd);
  void newWindow(HWND hwnd);
  int freeWorkspace(int monitor, int after) const;
  void afterUserMoveSize(Window& w);
  void updateFullscreenBar();
  void savePlacement(Window& w);
  void refreshBorder();
  // No Windows taskbar while the shell runs (auto-hide frees its edge, then hidden).
  void hideTaskbar();
  void rehideTaskbar(HWND hwnd);
  bool mTaskbarHidden = false;
  void followPointerTo(POINT at, bool overWindow);
  QRect mPointerIn; // the monitor the pointer was last seen on
  HWND mHoverWindow = nullptr; // the window the pointer last entered
  UINT mTaskbarState = 0; // ABM_GETSTATE before we changed it
  void settle();
  void relieve(int workspace, int round = 0);
  void enforce(Window& w);
  void setSquareCorners(HWND hwnd, bool square);
  void applyOpacity(Window& w);
  void readLayouts();
  bool mNoAnimations = false, mRounded = false;
  QString mOpacity; // "opaque", "glassy", or empty for what the rules say
  QString mDefaultLayout = QStringLiteral("dwindle");

  struct Drag {
    HWND hwnd = nullptr;
    bool resize = false;
    bool right = true, bottom = true; // the edges a resize moves
    POINT start{}, last{};
    RECT startRect{};
    bool wasTiled = false;
  } mDrag;
  COLORREF mBorderColor = 0xFFFFFFFF; // DWMWA_COLOR_DEFAULT: none

  QString mJournalPath;
  QList<Monitor> mMonitors;
  QHash<HWND, Window> mWindows;
  QList<HWND> mFocusOrder; // most recent first
  int mFocusedMonitor = 0;
  HWND mActive = nullptr;
  HWND mTarget = nullptr; // see withTarget
  bool mTargeted = false;
  bool mNoGaps = false, mSquareSingle = false;
  void readToggles();
  HWINEVENTHOOK mHooks[6] = {};
  // motion.cpp
  bool animated() const;
  void startMotion();
  void motionStep();
  bool slide(const Window& w, QPoint at);
  bool framed(const Window& w) const;
  void frameWindow(const Window& w);
  struct Slide {
    QPoint from, to;
    qint64 since;
  };
  struct Frame {
    Border border;
    bool active = false;
    double from = 0;  // of the fade between the two colours
    qint64 since = 0; // 0: none
  };
  QHash<HWND, Slide> mSlides;
  std::map<HWND, Frame> mFrames;
  Gradient mActiveBorder, mInactiveBorder;
  QTimer* mMotionTimer = nullptr;
  // The layout owns where a tile is. A tile that moved, resized or maximized on its
  // own is put back once it settles; one that can't shrink to its tile teaches us its
  // minimum size, which the layout then respects.
  QHash<HWND, QSize> mMinSize;
  QHash<HWND, int> mEnforced; // put back since its tile last changed
  QSet<HWND> mSettling;
  // Windows their app hid while we had them cloaked. A hidden window can't be uncloaked,
  // so they are uncloaked when they show again (or, at exit, while they still hide).
  QSet<HWND> mCloakedHidden;
  QHash<HWND, qint64> mPlacedAt; // when the layout last asked it to move (ms)
  QTimer* mSettleTimer = nullptr;
  QTimer* mLayerTimer = nullptr;
  std::map<int, std::unique_ptr<Tiler>> mTrees;
  // The workspace's tiled layout, made on first use (dwindle or scrolling).
  Tiler& tiler(int workspace);
  static bool isTiled(const QString& layout) { return layout == QLatin1String("dwindle") || layout == QLatin1String("scrolling"); }
  QHash<int, QString> mLayouts;
  bool mSwitching = false;
  int specialId(const QString& name);
  void hideSpecial();
  void showDim();
  int monitorInDirection(int from, QChar dir) const;
  QHash<QString, int> mSpecialIds; // name -> id below zero
  HWND mDim = nullptr;              // the dim over the workspace beneath an open special one
  QDeadlineTimer mConsoleSeed{0};   // the agent's terminal is on its way to the console
  bool isConsole(int workspace) const { return workspace < 0 && workspace == mSpecialIds.value(QStringLiteral("qconsole")); }
  int mSpecialShown = 0;           // the special workspace on screen, 0 for none
  int mSpecialMonitor = 0;
};

} // namespace winakase::wm
