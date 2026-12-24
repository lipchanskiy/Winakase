# Dot-sourced by the scripts that start the user's own programs (a terminal, the browser,
# an agent): gives them the user's environment back, their HOME if they had one and none
# of the shell's sandbox or Omarchy plumbing, or git and the CLIs would look for their
# config in the shell's sandbox.
if ($env:WINAKASE_USER_HOME) { $env:HOME = $env:WINAKASE_USER_HOME } else { Remove-Item Env:HOME -ErrorAction SilentlyContinue }
foreach ($name in 'WINAKASE_USER_HOME', 'WINAKASE_EXE', 'WINAKASE_CLI', 'XDG_RUNTIME_DIR', 'XDG_STATE_HOME', 'XDG_CONFIG_HOME', 'XDG_CACHE_HOME', 'XDG_DATA_HOME',
  'OMARCHY_PATH', 'OMARCHY_SESSION_ID', 'OMARCHY_STARTUP_NO_INTRO', 'QT_QUICK_CONTROLS_STYLE', 'WINAKASE_WM_FILTER', 'WINAKASE_SELFTEST',
  'LC_MEASUREMENT', 'WINAKASE_MONOSPACE') {
  Remove-Item "Env:$name" -ErrorAction SilentlyContinue
}
