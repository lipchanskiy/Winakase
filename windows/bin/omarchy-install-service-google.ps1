# omarchy:summary=Install Google's web apps: Gmail, Calendar, Contacts, Docs, Drive, Meet, Messages, Photos, Sheets, Slides
$icons = 'https://cdn.jsdelivr.net/gh/homarr-labs/dashboard-icons/png'
foreach ($app in @('Gmail', 'https://mail.google.com/', 'gmail'),
  @('Google Calendar', 'https://calendar.google.com/', 'google-calendar'),
  @('Google Contacts', 'https://contacts.google.com/', 'google-contacts'),
  @('Google Docs', 'https://docs.google.com/document/', 'google-docs'),
  @('Google Drive', 'https://drive.google.com/', 'google-drive'),
  @('Google Meet', 'https://meet.google.com/', 'google-meet'),
  @('Google Messages', 'https://messages.google.com/web/conversations', 'google-messages'),
  @('Google Photos', 'https://photos.google.com/', 'google-photos'),
  @('Google Sheets', 'https://docs.google.com/spreadsheets/', 'google-sheets'),
  @('Google Slides', 'https://docs.google.com/presentation/', 'google-slides')) {
  & (Join-Path $PSScriptRoot 'omarchy-webapp-install.ps1') $app[0] $app[1] "$icons/$($app[2]).png"
}
