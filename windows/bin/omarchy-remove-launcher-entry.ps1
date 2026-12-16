# Omarchy's "Uninstall" on an app in the launcher. Windows apps are removed where Windows
# removes them: Settings > Apps > Installed apps, which runs each app's own uninstaller.
# Args: <desktop id> <name>
Start-Process 'ms-settings:appsfeatures'
