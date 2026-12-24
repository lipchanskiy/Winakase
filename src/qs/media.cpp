// C++/WinRT first: Qt's keyword macros (signals, slots, emit) must not reach its headers.
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

#include "media.h"

#include "apps.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QPointer>
#include <QUrl>

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace winakase::qs {

using namespace winrt::Windows::Media::Control;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Session = GlobalSystemMediaTransportControlsSession;

struct Mpris::Track {
  QString app, key, title, artist, album, albumArtist, art;
  int state = 0;
  bool play = false, pause = false, next = false, previous = false, seek = false;
  double length = 0, at = 0, rate = 1;
  qint64 asOf = 0;
};

namespace {

QString str(const winrt::hstring& s) { return QString::fromWCharArray(s.c_str(), int(s.size())); }

double seconds(winrt::Windows::Foundation::TimeSpan t) { return std::chrono::duration<double>(t).count(); }

// An answer of Windows, waited for a moment only: a player that hangs must not hold the rest.
template <typename Async> auto answer(const Async& async) {
  if (async.wait_for(std::chrono::seconds(3)) != winrt::Windows::Foundation::AsyncStatus::Completed) {
    async.Cancel();
    throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
  }
  return async.GetResults();
}

} // namespace

// Everything of Windows' lives on this thread.
struct Mpris::Worker {
  QPointer<Mpris> owner;
  QString artDir;
  std::mutex lock;
  std::condition_variable wake;
  std::deque<std::function<void()>> tasks;
  bool dirty = true, quit = false;
  std::thread thread;

  Manager manager{nullptr};
  struct Known {
    Session session{nullptr};
    winrt::event_token media, playback, timeline;
    QString title, album, art;
  };
  QHash<QString, Known> known;

  void changed() {
    {
      std::lock_guard hold(lock);
      dirty = true;
    }
    wake.notify_one();
  }
  void post(std::function<void()> task) {
    {
      std::lock_guard hold(lock);
      tasks.push_back(std::move(task));
      dirty = true; // see what came of it
    }
    wake.notify_one();
  }
  void with(const QString& key, std::function<void(const Session&)> act) {
    post([this, key, act = std::move(act)] {
      if (const auto it = known.constFind(key); it != known.cend()) act(it->session);
    });
  }

  void run() {
    winrt::init_apartment();
    winrt::event_token sessions{};
    try {
      manager = Manager::RequestAsync().get();
      sessions = manager.SessionsChanged([this](auto&&, auto&&) { changed(); });
    } catch (const winrt::hresult_error& e) {
      qWarning("media: Windows doesn't say what plays: %s", qPrintable(str(e.message())));
      return;
    }
    std::unique_lock hold(lock);
    while (true) {
      wake.wait(hold, [this] { return quit || dirty || !tasks.empty(); });
      if (quit) break;
      while (!tasks.empty()) {
        const auto task = std::move(tasks.front());
        tasks.pop_front();
        hold.unlock();
        try {
          task();
        } catch (const winrt::hresult_error&) { // the player went away
        }
        hold.lock();
      }
      if (!dirty) continue;
      dirty = false;
      hold.unlock();
      try {
        const QList<Track> tracks = read();
        QMetaObject::invokeMethod(owner.data(), [mpris = owner, tracks] { if (mpris) mpris->show(tracks); }, Qt::QueuedConnection);
      } catch (const winrt::hresult_error&) {
      }
      hold.lock();
      // A change brings several events: one reading for all of them.
      wake.wait_for(hold, std::chrono::milliseconds(60), [this] { return quit; });
    }
    hold.unlock();
    for (Known& k : known) forget(k);
    known.clear();
    manager.SessionsChanged(sessions);
    manager = nullptr;
  }

  void forget(Known& k) {
    try {
      k.session.MediaPropertiesChanged(k.media);
      k.session.PlaybackInfoChanged(k.playback);
      k.session.TimelinePropertiesChanged(k.timeline);
    } catch (const winrt::hresult_error&) {
    }
  }

  QList<Track> read() {
    QList<Track> tracks;
    QHash<QString, Known> now;
    for (const Session& session : manager.GetSessions()) {
      Track t;
      t.app = str(session.SourceAppUserModelId());
      t.key = t.app;
      for (int n = 2; now.contains(t.key); n++) t.key = t.app + QStringLiteral(".instance%1").arg(n);
      Known k = known.take(t.key);
      if (k.session != session) {
        if (k.session) forget(k);
        k = Known{session};
        k.media = session.MediaPropertiesChanged([this](auto&&, auto&&) { changed(); });
        k.playback = session.PlaybackInfoChanged([this](auto&&, auto&&) { changed(); });
        k.timeline = session.TimelinePropertiesChanged([this](auto&&, auto&&) { changed(); });
      }
      try {
        describe(session, t, k);
        tracks << t;
      } catch (const winrt::hresult_error&) { // on its way out, or not saying
      }
      now.insert(t.key, k);
    }
    for (Known& gone : known) forget(gone);
    known = now;
    return tracks;
  }

  void describe(const Session& session, Track& t, Known& k) {
    using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;
    if (const auto info = session.GetPlaybackInfo()) {
      t.state = info.PlaybackStatus() == Status::Playing ? 1 : info.PlaybackStatus() == Status::Paused ? 2 : 0;
      if (const auto rate = info.PlaybackRate()) t.rate = rate.Value();
      if (const auto can = info.Controls()) {
        t.play = can.IsPlayEnabled() || (can.IsPlayPauseToggleEnabled() && t.state != 1);
        t.pause = can.IsPauseEnabled() || (can.IsPlayPauseToggleEnabled() && t.state == 1);
        t.next = can.IsNextEnabled();
        t.previous = can.IsPreviousEnabled();
        t.seek = can.IsPlaybackPositionEnabled();
      }
    }
    if (const auto line = session.GetTimelineProperties()) {
      t.length = seconds(line.EndTime() - line.StartTime());
      t.at = seconds(line.Position() - line.StartTime());
      const auto when = std::chrono::duration_cast<std::chrono::milliseconds>(winrt::clock::to_sys(line.LastUpdatedTime()).time_since_epoch()).count();
      t.asOf = when > 0 ? when : QDateTime::currentMSecsSinceEpoch();
    }
    const auto media = answer(session.TryGetMediaPropertiesAsync());
    if (!media) return;
    t.title = str(media.Title());
    t.artist = str(media.Artist());
    t.album = str(media.AlbumTitle());
    t.albumArtist = str(media.AlbumArtist());
    // The cover is read once for a track, and again while there is none: it can come later.
    if (t.title != k.title || t.album != k.album || k.art.isEmpty()) k.art = cover(media.Thumbnail());
    k.title = t.title;
    k.album = t.album;
    t.art = k.art;
  }

  // The picture as a file, which is what the shell shows.
  QString cover(const winrt::Windows::Storage::Streams::IRandomAccessStreamReference& from) {
    if (!from) return {};
    try {
      const auto stream = answer(from.OpenReadAsync());
      const auto size = uint32_t((std::min<uint64_t>)(stream.Size(), 16 * 1024 * 1024));
      if (!size) return {};
      winrt::Windows::Storage::Streams::Buffer buffer(size);
      const auto read = answer(stream.ReadAsync(buffer, size, winrt::Windows::Storage::Streams::InputStreamOptions::None));
      const QByteArray bytes(reinterpret_cast<const char*>(read.data()), qsizetype(read.Length()));
      const QString path = artDir + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex());
      if (!QFileInfo::exists(path)) {
        QDir().mkpath(artDir);
        const auto old = QDir(artDir).entryInfoList(QDir::Files, QDir::Time);
        for (qsizetype i = 20; i < old.size(); i++) QFile::remove(old[i].filePath());
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) return {};
      }
      return QUrl::fromLocalFile(path).toString();
    } catch (const winrt::hresult_error&) {
      return {};
    }
  }
};

namespace {
Mpris::Worker* gWorker = nullptr;
}

Mpris::Mpris(const QString& artDir, QObject* parent) : QObject(parent), mArtDir(artDir) {}

Mpris::~Mpris() {
  if (!mWorker) return;
  {
    std::lock_guard hold(mWorker->lock);
    mWorker->quit = true;
  }
  mWorker->wake.notify_one();
  mWorker->thread.join();
  gWorker = nullptr;
}

void Mpris::start() {
  mWorker = std::make_unique<Worker>();
  mWorker->owner = this;
  mWorker->artDir = mArtDir;
  gWorker = mWorker.get();
  mWorker->thread = std::thread([worker = mWorker.get()] { worker->run(); });
}

void Mpris::show(const QList<Track>& tracks) {
  QList<MprisPlayer*> now;
  for (const Track& t : tracks) {
    MprisPlayer* p = nullptr;
    for (MprisPlayer* item : std::as_const(mItems))
      if (item->key == t.key) p = item;
    if (!p) {
      p = new MprisPlayer(this);
      p->key = t.key;
      auto* apps = DesktopEntries::instance();
      const auto* entry = apps ? qobject_cast<DesktopEntry*>(apps->heuristicLookup(t.app)) : nullptr;
      QString program = t.app;
      if (program.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)) program.chop(4);
      p->identity = entry ? entry->name : program;
      // Omarchy matches a player to its sound by this name, and the sound has the app's.
      p->desktopEntry = p->identity;
    }
    const auto put = [p](auto& field, const auto& value, void (MprisPlayer::*changed)()) {
      if (field == value) return false;
      field = value;
      emit(p->*changed)();
      return true;
    };
    put(p->art, t.art, &MprisPlayer::trackArtUrlChanged);
    put(p->album, t.album, &MprisPlayer::trackAlbumChanged);
    put(p->albumArtist, t.albumArtist, &MprisPlayer::trackAlbumChanged);
    const bool artist = put(p->artist, t.artist, &MprisPlayer::trackArtistChanged);
    const bool title = put(p->title, t.title, &MprisPlayer::trackTitleChanged);
    if (put(p->state, t.state, &MprisPlayer::playbackStateChanged)) emit p->isPlayingChanged();
    if (p->canPlay != t.play || p->canPause != t.pause || p->canNext != t.next || p->canPrevious != t.previous || p->canSeek != t.seek) {
      p->canPlay = t.play;
      p->canPause = t.pause;
      p->canNext = t.next;
      p->canPrevious = t.previous;
      p->canSeek = t.seek;
      emit p->canChanged();
    }
    if (p->length != t.length || p->at != t.at || p->asOf != t.asOf || p->rate != t.rate) {
      p->length = t.length;
      p->at = t.at;
      p->asOf = t.asOf;
      p->rate = t.rate;
      emit p->positionChanged();
    }
    if (title || artist) {
      emit p->trackChanged();
      emit p->postTrackChanged();
    }
    now << p;
  }
  if (now == mItems) return;
  const QList<MprisPlayer*> before = mItems;
  mItems = now;
  mPlayers.setValues(QList<QObject*>(now.cbegin(), now.cend()));
  for (MprisPlayer* p : before)
    if (!now.contains(p)) p->deleteLater();
}

qreal MprisPlayer::position() const {
  const qreal gone = isPlaying() ? qMax<qint64>(0, QDateTime::currentMSecsSinceEpoch() - asOf) / 1000.0 * rate : 0;
  return length > 0 ? qBound(0.0, at + gone, length) : at + gone;
}

void MprisPlayer::setPosition(qreal seconds) {
  const int64_t ticks = int64_t(qBound(0.0, seconds, length) * 10'000'000);
  if (gWorker && canSeek) gWorker->with(key, [ticks](const Session& s) { s.TryChangePlaybackPositionAsync(ticks); });
}

void MprisPlayer::setPlaybackState(int wanted) {
  if (wanted == 1) play();
  else if (wanted == 2) pause();
  else stop();
}

void MprisPlayer::play() { if (gWorker) gWorker->with(key, [](const Session& s) { s.TryPlayAsync(); }); }
void MprisPlayer::pause() { if (gWorker) gWorker->with(key, [](const Session& s) { s.TryPauseAsync(); }); }
void MprisPlayer::stop() { if (gWorker) gWorker->with(key, [](const Session& s) { s.TryStopAsync(); }); }
void MprisPlayer::togglePlaying() { if (gWorker) gWorker->with(key, [](const Session& s) { s.TryTogglePlayPauseAsync(); }); }
void MprisPlayer::next() { if (gWorker) gWorker->with(key, [](const Session& s) { s.TrySkipNextAsync(); }); }
void MprisPlayer::previous() { if (gWorker) gWorker->with(key, [](const Session& s) { s.TrySkipPreviousAsync(); }); }

} // namespace winakase::qs
