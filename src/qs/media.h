#pragma once

// Quickshell.Services.Mpris on Windows: what plays, from the list behind Windows' own media
// controls. Windows is asked on a thread of its own, as its answers can take a while.

#include "hyprland.h" // ObjectList

#include <QDateTime>
#include <QObject>

#include <memory>

namespace winakase::qs {

class MprisPlayer : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString dbusName MEMBER key CONSTANT)
  Q_PROPERTY(QString identity MEMBER identity CONSTANT)
  Q_PROPERTY(QString desktopEntry MEMBER desktopEntry CONSTANT)
  Q_PROPERTY(QString trackTitle MEMBER title NOTIFY trackTitleChanged)
  Q_PROPERTY(QString trackArtist MEMBER artist NOTIFY trackArtistChanged)
  Q_PROPERTY(QString trackAlbum MEMBER album NOTIFY trackAlbumChanged)
  Q_PROPERTY(QString trackAlbumArtist MEMBER albumArtist NOTIFY trackAlbumChanged)
  Q_PROPERTY(QString trackArtUrl MEMBER art NOTIFY trackArtUrlChanged)
  Q_PROPERTY(bool isPlaying READ isPlaying NOTIFY isPlayingChanged)
  Q_PROPERTY(int playbackState READ playbackState WRITE setPlaybackState NOTIFY playbackStateChanged)
  Q_PROPERTY(bool canControl READ yes CONSTANT)
  Q_PROPERTY(bool canPlay MEMBER canPlay NOTIFY canChanged)
  Q_PROPERTY(bool canPause MEMBER canPause NOTIFY canChanged)
  Q_PROPERTY(bool canTogglePlaying READ canToggle NOTIFY canChanged)
  Q_PROPERTY(bool canGoNext MEMBER canNext NOTIFY canChanged)
  Q_PROPERTY(bool canGoPrevious MEMBER canPrevious NOTIFY canChanged)
  Q_PROPERTY(bool canSeek MEMBER canSeek NOTIFY canChanged)
  Q_PROPERTY(bool canRaise READ no CONSTANT)
  Q_PROPERTY(bool canQuit READ no CONSTANT)
  Q_PROPERTY(bool volumeSupported READ no CONSTANT)
  Q_PROPERTY(bool lengthSupported READ hasLength NOTIFY positionChanged)
  Q_PROPERTY(bool positionSupported READ hasLength NOTIFY positionChanged)
  Q_PROPERTY(qreal length MEMBER length NOTIFY positionChanged) // s
  Q_PROPERTY(qreal position READ position WRITE setPosition NOTIFY positionChanged)
public:
  using QObject::QObject;
  bool yes() const { return true; }
  bool no() const { return false; }
  bool isPlaying() const { return state == 1; }
  bool canToggle() const { return canPlay || canPause; }
  bool hasLength() const { return length > 0; }
  int playbackState() const { return state; }
  void setPlaybackState(int wanted);
  qreal position() const;
  void setPosition(qreal seconds);
  Q_INVOKABLE void play();
  Q_INVOKABLE void pause();
  Q_INVOKABLE void stop();
  Q_INVOKABLE void togglePlaying();
  Q_INVOKABLE void next();
  Q_INVOKABLE void previous();
  Q_INVOKABLE void seek(qreal offset) { setPosition(position() + offset); }
  Q_INVOKABLE void raise() {}
  Q_INVOKABLE void quit() {}

  QString key, identity, desktopEntry, title, artist, album, albumArtist, art;
  int state = 0; // MprisPlaybackState: stopped, playing, paused
  bool canPlay = false, canPause = false, canNext = false, canPrevious = false, canSeek = false;
  qreal length = 0, at = 0, rate = 1;
  qint64 asOf = 0; // when `at` was true, ms since 1970
signals:
  void trackTitleChanged();
  void trackArtistChanged();
  void trackAlbumChanged();
  void trackArtUrlChanged();
  void isPlayingChanged();
  void playbackStateChanged();
  void canChanged();
  void positionChanged();
  void trackChanged();
  void postTrackChanged();
};

class Mpris : public QObject {
  Q_OBJECT
  Q_PROPERTY(QObject* players READ players CONSTANT)
public:
  explicit Mpris(const QString& artDir, QObject* parent = nullptr);
  ~Mpris() override;
  void start();
  QObject* players() { return &mPlayers; }
  struct Track; // one player as Windows described it
  void show(const QList<Track>& tracks);
  struct Worker;
private:
  std::unique_ptr<Worker> mWorker;
  QString mArtDir;
  ObjectList mPlayers;
  QList<MprisPlayer*> mItems;
};

void registerMedia(Mpris* mpris);

} // namespace winakase::qs
