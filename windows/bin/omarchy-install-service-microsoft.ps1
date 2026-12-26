# omarchy:summary=Install Microsoft's web apps: Outlook, Word, Excel, PowerPoint, Teams, OneDrive
$icons = 'https://cdn.jsdelivr.net/gh/homarr-labs/dashboard-icons/png'
foreach ($app in @('Outlook', 'https://outlook.office.com/mail/'), @('Word', 'https://word.cloud.microsoft/'), @('Excel', 'https://excel.cloud.microsoft/'),
  @('PowerPoint', 'https://powerpoint.cloud.microsoft/'), @('Teams', 'https://teams.cloud.microsoft/'), @('OneDrive', 'https://www.office.com/launch/onedrive')) {
  & (Join-Path $PSScriptRoot 'omarchy-webapp-install.ps1') "Microsoft $($app[0])" $app[1] "$icons/microsoft-$($app[0].ToLowerInvariant()).png"
}
