#include "P2pVideoManager.h"

#include "chat/ChatManager.h"
#include "logging/SessionLog.h"
#include "network/NetworkUtils.h"
#include "settings/AppSettings.h"

#include <rtc/rtc.hpp>

#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>

Q_LOGGING_CATEGORY(lcP2pVideo, "itl.video.p2p")

namespace itl {

namespace {
constexpr uint8_t kH264Payload = 96;
constexpr int kVideoWidth = 640;
constexpr int kVideoHeight = 360;
constexpr int kVideoFps = 15;
constexpr uint32_t kVideoTimestampStep = 90000 / kVideoFps;
constexpr int kGatherFallbackMs = 1500;

uint32_t randomSsrc()
{
  return static_cast<uint32_t>(QUuid::createUuid().data1);
}
} // namespace

struct P2pVideoManager::Session {
  QString leg;
  QString peer;
  QString sid;
  bool offerer = false;
  bool sending = false;
  bool screenSharing = false;
  bool localTrackOpen = false;
  bool localSdpSent = false;
  bool gatherReady = false;
  QString localSdp;
  QStringList localCandidates;
  uint32_t ssrc = 0;
  uint32_t nextTimestamp = 0;
  std::shared_ptr<rtc::PeerConnection> pc;
  std::shared_ptr<rtc::Track> localTrack;
  std::shared_ptr<rtc::Track> remoteTrack;
  std::shared_ptr<rtc::RtpPacketizationConfig> rtpConfig;
};

P2pVideoManager::P2pVideoManager(ChatManager *chat, AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_chat(chat)
    , m_settings(settings)
{
  if (m_chat) {
    connect(m_chat, &ChatManager::p2pVideoSignalReceived,
            this, &P2pVideoManager::handleSignalPayload);
  }
  connect(&m_videoCapture, &VideoCapture::frameReady, this, &P2pVideoManager::sendCapturedFrame);
  connect(&m_videoCapture, &VideoCapture::error, this, [this](const QString &message) {
    handleCaptureError(message, false);
  });
  connect(&m_screenCapture, &ScreenCapture::frameReady, this, &P2pVideoManager::sendCapturedFrame);
  connect(&m_screenCapture, &ScreenCapture::error, this, [this](const QString &message) {
    handleCaptureError(message, true);
  });
}

P2pVideoManager::~P2pVideoManager()
{
  closeSession(false);
  m_decoder.close();
}

bool P2pVideoManager::peersEqual(const QString &a, const QString &b) const
{
  if (a.compare(b, Qt::CaseInsensitive) == 0) {
    return true;
  }
  const QString na = m_chat ? m_chat->normalizedPeer(a) : a;
  const QString nb = m_chat ? m_chat->normalizedPeer(b) : b;
  return !na.isEmpty() && na.compare(nb, Qt::CaseInsensitive) == 0;
}

bool P2pVideoManager::canUseForPeer(const QString &peer) const
{
  return m_chat && !peer.isEmpty() && m_chat->isOscPeer(peer);
}

bool P2pVideoManager::hasSession(const QString &leg) const
{
  return m_session && m_session->leg == leg;
}

bool P2pVideoManager::isSending(const QString &leg) const
{
  return m_session && m_session->leg == leg && m_session->sending;
}

void P2pVideoManager::setActiveCall(const QString &leg, const QString &peer)
{
  const QString normalized = m_chat ? m_chat->normalizedPeer(peer) : peer;
  if (!m_activeLeg.isEmpty()
      && (m_activeLeg != leg || !peersEqual(m_activePeer, normalized))) {
    closeSession(true);
  }
  m_activeLeg = leg;
  m_activePeer = normalized;
  if (!m_pendingOfferPayload.isEmpty()) {
    if (peersEqual(m_pendingOfferPeer, normalized)) {
      const QString pendingPeer = m_pendingOfferPeer;
      const QByteArray payload = m_pendingOfferPayload;
      m_pendingOfferPeer.clear();
      m_pendingOfferPayload.clear();
      QTimer::singleShot(0, this, [this, pendingPeer, payload]() {
        handleSignalPayload(pendingPeer, payload);
      });
    } else {
      m_pendingOfferPeer.clear();
      m_pendingOfferPayload.clear();
    }
  }
}

void P2pVideoManager::clearActiveCall(const QString &leg)
{
  if (m_session && m_session->leg == leg) {
    closeSession(true);
  }
  if (m_activeLeg == leg) {
    if (!m_pendingOfferPayload.isEmpty() && peersEqual(m_pendingOfferPeer, m_activePeer)) {
      m_pendingOfferPeer.clear();
      m_pendingOfferPayload.clear();
    }
    m_activeLeg.clear();
    m_activePeer.clear();
  }
}

void P2pVideoManager::setVideoSource(const QByteArray &cameraId, const QString &screenName,
                                     bool screenSharing)
{
  m_cameraDeviceId = cameraId;
  m_screenName = screenName;
  if (!m_videoCapture.isRunning() && !m_screenCapture.isRunning()) {
    m_screenSharing = screenSharing;
  }
}

bool P2pVideoManager::startCapture(const QString &leg)
{
  if (leg.isEmpty()) {
    return false;
  }
  if (m_videoCapture.isRunning() || m_screenCapture.isRunning()) {
    return m_captureLeg == leg;
  }
  if (!m_encoder.open(kVideoWidth, kVideoHeight, kVideoFps, 700000)) {
    return false;
  }
  const bool started = m_screenSharing
                           ? m_screenCapture.start(kVideoWidth, kVideoHeight, kVideoFps, m_screenName)
                           : m_videoCapture.start(kVideoWidth, kVideoHeight, kVideoFps, m_cameraDeviceId);
  if (!started) {
    m_encoder.close();
    return false;
  }
  m_captureLeg = leg;
  m_frameTimer.restart();
  return true;
}

void P2pVideoManager::stopCapture()
{
  m_videoCapture.stop();
  m_screenCapture.stop();
  m_encoder.close();
  m_captureLeg.clear();
  m_frameTimer.invalidate();
}

void P2pVideoManager::handleCaptureError(const QString &message, bool screen)
{
  qCWarning(lcP2pVideo) << (screen ? "Screen capture failed:" : "Video capture failed:") << message;
  const QString leg = m_session ? m_session->leg : m_captureLeg;
  stopCapture();
  if (screen) {
    m_screenSharing = false;
  }
  if (m_session && m_session->leg == leg) {
    m_session->sending = false;
    if (screen) {
      m_session->screenSharing = false;
    }
    emit videoSendingChanged(leg, false);
    if (screen) {
      emit screenSharingChanged(leg, false);
    }
  }
  if (!leg.isEmpty()) {
    emit videoError(leg, message);
  }
}

void P2pVideoManager::sendCapturedFrame(const QImage &frame)
{
  if (!m_session || !m_session->sending || m_captureLeg != m_session->leg) {
    return;
  }
  if (m_frameTimer.isValid() && m_frameTimer.elapsed() < 1000 / kVideoFps) {
    return;
  }
  m_frameTimer.restart();

  QImage outgoing = frame;
  if (m_videoBlur) {
    outgoing = frame.scaled(40, 23, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                   .scaled(frame.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  }
  const QByteArray encoded = m_encoder.encode(outgoing);
  if (!encoded.isEmpty() && m_session->localTrack && m_session->localTrackOpen
      && m_session->localTrack->isOpen()) {
    rtc::FrameInfo info(m_session->nextTimestamp);
    m_session->nextTimestamp += kVideoTimestampStep;
    try {
      m_session->localTrack->sendFrame(
          reinterpret_cast<const rtc::byte *>(encoded.constData()),
          static_cast<size_t>(encoded.size()), info);
    } catch (const std::exception &e) {
      qCWarning(lcP2pVideo) << "sendFrame failed:" << e.what();
    }
  }
  emit localVideoFrame(outgoing);
}

QString P2pVideoManager::bindIPv4() const
{
  if (!m_settings) {
    return NetworkUtils::ipv4ForBinding({});
  }
  return NetworkUtils::ipv4ForBinding(m_settings->networkInterfaceName());
}

QString P2pVideoManager::patchSdpLocalAddress(const QString &sdp) const
{
  const QString ip = bindIPv4();
  if (ip.isEmpty()) {
    return sdp;
  }
  QString result = sdp;
  static const QRegularExpression originRe(QStringLiteral("^o=(.* IN IP4 )\\S+"),
                                           QRegularExpression::MultilineOption);
  static const QRegularExpression connRe(QStringLiteral("^c=IN IP4 \\S+"),
                                         QRegularExpression::MultilineOption);
  result.replace(originRe, QStringLiteral("o=\\1%1").arg(ip));
  result.replace(connRe, QStringLiteral("c=IN IP4 %1").arg(ip));
  return result;
}

QString P2pVideoManager::extractVideoMid(const QString &sdp)
{
  const QStringList lines = sdp.split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
  bool inVideo = false;
  for (const QString &line : lines) {
    if (line.startsWith(QStringLiteral("m="))) {
      inVideo = line.startsWith(QStringLiteral("m=video"));
      continue;
    }
    if (inVideo && line.startsWith(QStringLiteral("a=mid:"))) {
      return line.mid(6).trimmed();
    }
  }
  return QStringLiteral("video");
}

void P2pVideoManager::sendSignal(const QString &peer, const QString &sid, const QString &type,
                                 const QString &sdp)
{
  if (!m_chat || peer.isEmpty()) {
    return;
  }
  QJsonObject obj{
      {QStringLiteral("v"), 1},
      {QStringLiteral("sid"), sid},
      {QStringLiteral("t"), type},
  };
  if (!sdp.isEmpty()) {
    obj.insert(QStringLiteral("sdp"), sdp);
  }
  const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact);
  if (!m_chat->sendP2pVideoSignal(peer, payload)) {
    qCWarning(lcP2pVideo) << "Failed to send" << type << "to" << peer;
  } else {
    qCInfo(lcP2pVideo) << "Sent" << type << "to" << peer << "sdpBytes:" << sdp.size();
  }
}

void P2pVideoManager::refreshLocalSdp(Session &session)
{
  if (!session.pc) {
    return;
  }
  const auto desc = session.pc->localDescription();
  if (!desc) {
    return;
  }
  QString sdp = patchSdpLocalAddress(QString::fromStdString(std::string(*desc)));
  if (!session.localCandidates.isEmpty() && !sdp.contains(QStringLiteral("a=candidate"))) {
    // libdatachannel emits gathered candidates through onLocalCandidate; embed
    // them in the non-trickle SDP and set the BUNDLE port from the first one.
    uint16_t candidatePort = 0;
    QStringList candidateLines;
    for (const QString &raw : session.localCandidates) {
      const QString candidate = raw.startsWith(QStringLiteral("a="))
                                    ? raw
                                    : QStringLiteral("a=") + raw;
      candidateLines.append(candidate);
      if (candidatePort == 0) {
        const QStringList parts = raw.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (parts.size() >= 6) {
          bool ok = false;
          const uint port = parts.at(5).toUInt(&ok);
          if (ok) {
            candidatePort = static_cast<uint16_t>(port);
          }
        }
      }
    }
    if (!candidateLines.isEmpty()) {
      static const QRegularExpression mediaRe(QStringLiteral("^m=(\\w+) 9 "),
                                              QRegularExpression::MultilineOption);
      if (candidatePort > 0 && mediaRe.match(sdp).hasMatch()) {
        sdp.replace(mediaRe, QStringLiteral("m=\\1 %1 ").arg(candidatePort));
      }
      const int lastMedia = sdp.lastIndexOf(QStringLiteral("m="));
      if (lastMedia >= 0) {
        int insertPos = sdp.size();
        const int nextLine = sdp.indexOf(QStringLiteral("\r\n"), lastMedia);
        if (nextLine < 0) {
          insertPos = sdp.size();
        } else {
          // Append at the end of the last media section.
          insertPos = sdp.size();
          if (sdp.endsWith(QStringLiteral("\r\n"))) {
            insertPos -= 2;
          }
        }
        const QString block = candidateLines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n");
        sdp.insert(insertPos, block);
      }
    }
  }
  session.localSdp = sdp;
}

void P2pVideoManager::scheduleGatherFallback(const QString &sid)
{
  QTimer::singleShot(kGatherFallbackMs, this, [this, sid]() {
    if (!m_session || m_session->sid != sid) {
      return;
    }
    refreshLocalSdp(*m_session);
    if (!m_session->gatherReady) {
      m_session->gatherReady = true;
    }
    maybeSendLocalSdp(sid);
  });
}

void P2pVideoManager::maybeSendLocalSdp(const QString &sid)
{
  if (!m_session || m_session->sid != sid) {
    return;
  }
  Session &s = *m_session;
  if (s.localSdp.isEmpty() || !s.gatherReady || s.localSdpSent) {
    return;
  }
  s.localSdpSent = true;
  sendSignal(s.peer, s.sid, s.offerer ? QStringLiteral("offer") : QStringLiteral("answer"),
             s.localSdp);
}

void P2pVideoManager::configurePeerConnection(Session &session)
{
  rtc::Configuration config;
  config.enableIceUdpMux = false;
  config.forceMediaTransport = true;
  config.disableAutoNegotiation = true;
  const QString localIp = bindIPv4();
  if (!localIp.isEmpty()) {
    config.bindAddress = localIp.toStdString();
  }
  // Public STUN lets the two clients discover their NAT-mapped addresses for
  // direct P2P video even when they are on different LANs.
  config.iceServers.emplace_back("stun:stun.sipnet.ru:3478");
  config.iceServers.emplace_back("stun:stun.l.google.com:19302");
  config.iceServers.emplace_back("stun:stun.cloudflare.com:3478");

  session.pc = std::make_shared<rtc::PeerConnection>(config);
  const QString sid = session.sid;

  session.pc->onLocalDescription([this, sid](rtc::Description) {
    QMetaObject::invokeMethod(this, [this, sid]() {
      if (!m_session || m_session->sid != sid) {
        return;
      }
      refreshLocalSdp(*m_session);
      if (m_session->pc
          && m_session->pc->gatheringState() == rtc::PeerConnection::GatheringState::Complete) {
        m_session->gatherReady = true;
      }
      maybeSendLocalSdp(sid);
    }, Qt::QueuedConnection);
  });

  session.pc->onLocalCandidate([this, sid](rtc::Candidate candidate) {
    const QString line = QString::fromStdString(candidate.candidate());
    QMetaObject::invokeMethod(this, [this, sid, line]() {
      if (!m_session || m_session->sid != sid || line.isEmpty()) {
        return;
      }
      if (!m_session->localCandidates.contains(line)) {
        m_session->localCandidates.append(line);
        if (m_session->gatherReady && !m_session->localSdpSent) {
          refreshLocalSdp(*m_session);
          maybeSendLocalSdp(sid);
        }
      }
    }, Qt::QueuedConnection);
  });

  session.pc->onGatheringStateChange([this, sid](rtc::PeerConnection::GatheringState state) {
    if (state != rtc::PeerConnection::GatheringState::Complete) {
      return;
    }
    QMetaObject::invokeMethod(this, [this, sid]() {
      if (!m_session || m_session->sid != sid) {
        return;
      }
      refreshLocalSdp(*m_session);
      m_session->gatherReady = true;
      maybeSendLocalSdp(sid);
    }, Qt::QueuedConnection);
  });

  session.pc->onTrack([this, sid](std::shared_ptr<rtc::Track> track) {
    if (!track) {
      return;
    }
    const QString type = QString::fromStdString(track->description().type());
    QMetaObject::invokeMethod(this, [this, sid, track, type]() {
      if (type == QStringLiteral("video")) {
        attachRemoteTrack(sid, track);
      }
    }, Qt::QueuedConnection);
  });

  session.pc->onStateChange([this, sid](rtc::PeerConnection::State state) {
    qCInfo(lcP2pVideo) << "P2P peer state for" << sid << ":" << static_cast<int>(state);
    if (state != rtc::PeerConnection::State::Failed && state != rtc::PeerConnection::State::Closed) {
      return;
    }
    QMetaObject::invokeMethod(this, [this, sid, state]() {
      if (!m_session || m_session->sid != sid) {
        return;
      }
      const QString leg = m_session->leg;
      const bool failed = state == rtc::PeerConnection::State::Failed;
      closeSession(true);
      if (failed) {
        emit videoError(leg, tr("Соединение видео потеряно"));
      }
    }, Qt::QueuedConnection);
  });
}

void P2pVideoManager::setupLocalTrack(Session &session, const QString &mid)
{
  session.ssrc = randomSsrc();
  rtc::Description::Video videoDesc(mid.toStdString(), rtc::Description::Direction::SendRecv);
  videoDesc.addH264Codec(kH264Payload);
  videoDesc.addSSRC(session.ssrc, "video", "stream", "video");
  session.localTrack = session.pc->addTrack(videoDesc);

  session.rtpConfig = std::make_shared<rtc::RtpPacketizationConfig>(
      session.ssrc, "video", kH264Payload, rtc::H264RtpPacketizer::ClockRate);
  session.nextTimestamp = 0;
  auto handler = std::make_shared<rtc::H264RtpPacketizer>(
      rtc::NalUnit::Separator::StartSequence, session.rtpConfig);
  handler->addToChain(std::make_shared<rtc::H264RtpDepacketizer>(
      rtc::NalUnit::Separator::StartSequence));
  handler->addToChain(std::make_shared<rtc::RtcpReceivingSession>());
  handler->addToChain(std::make_shared<rtc::RtcpSrReporter>(session.rtpConfig));
  handler->addToChain(std::make_shared<rtc::RtcpNackResponder>());
  session.localTrack->setMediaHandler(handler);

  const QString sid = session.sid;
  const QString leg = session.leg;
  session.localTrack->onOpen([this, sid]() {
    QMetaObject::invokeMethod(this, [this, sid]() {
      if (m_session && m_session->sid == sid) {
        m_session->localTrackOpen = true;
        qCInfo(lcP2pVideo) << "Local video track open for" << sid;
      }
    }, Qt::QueuedConnection);
  });
  session.localTrack->onFrame([this, sid, leg](rtc::binary data, rtc::FrameInfo) {
    if (data.empty()) {
      return;
    }
    const QByteArray payload(reinterpret_cast<const char *>(data.data()),
                             static_cast<int>(data.size()));
    QMetaObject::invokeMethod(this, [this, sid, leg, payload]() {
      if (!m_session || m_session->sid != sid || m_session->leg != leg) {
        return;
      }
      if (!m_decoder.isOpen() && !m_decoder.open()) {
        return;
      }
      const QImage frame = m_decoder.decode(payload);
      if (!frame.isNull()) {
        emit remoteVideoFrame(leg, frame);
      }
    }, Qt::QueuedConnection);
  });
}

void P2pVideoManager::attachRemoteTrack(const QString &sid, const std::shared_ptr<rtc::Track> &track)
{
  if (!m_session || m_session->sid != sid || !track) {
    return;
  }
  m_session->remoteTrack = track;

  auto depacketizer = std::make_shared<rtc::H264RtpDepacketizer>(
      rtc::NalUnit::Separator::StartSequence);
  depacketizer->addToChain(std::make_shared<rtc::RtcpReceivingSession>());
  track->setMediaHandler(depacketizer);

  const QString leg = m_session->leg;
  track->onOpen([]() {
    qCInfo(lcP2pVideo) << "Remote video track open";
  });
  track->onFrame([this, sid, leg](rtc::binary data, rtc::FrameInfo) {
    if (data.empty()) {
      return;
    }
    const QByteArray payload(reinterpret_cast<const char *>(data.data()),
                             static_cast<int>(data.size()));
    QMetaObject::invokeMethod(this, [this, sid, leg, payload]() {
      if (!m_session || m_session->sid != sid || m_session->leg != leg) {
        return;
      }
      if (!m_decoder.isOpen() && !m_decoder.open()) {
        return;
      }
      const QImage frame = m_decoder.decode(payload);
      if (!frame.isNull()) {
        emit remoteVideoFrame(leg, frame);
      }
    }, Qt::QueuedConnection);
  });
}

void P2pVideoManager::startVideo(const QString &leg)
{
  if (m_session && m_session->leg == leg) {
    setSending(leg, true);
    return;
  }
  if (m_activeLeg != leg || !m_chat || !canUseForPeer(m_activePeer)) {
    emit videoError(leg, tr("Видео недоступно: собеседник не использует OpenSource Communicator"));
    return;
  }

  closeSession(true);

  auto session = std::make_unique<Session>();
  session->leg = leg;
  session->peer = m_chat->normalizedPeer(m_activePeer);
  session->sid = QUuid::createUuid().toString(QUuid::WithoutBraces);
  session->offerer = true;
  const QString sid = session->sid;
  m_session = std::move(session);

  try {
    configurePeerConnection(*m_session);
    setupLocalTrack(*m_session, QStringLiteral("video"));
    m_session->sending = startCapture(leg);
    m_session->pc->setLocalDescription(rtc::Description::Type::Offer);
    m_session->pc->gatherLocalCandidates();
  } catch (const std::exception &e) {
    qCWarning(lcP2pVideo) << "Failed to create P2P offer:" << e.what();
    closeSession(false);
    emit videoError(leg, tr("Не удалось запустить видео: %1").arg(QString::fromUtf8(e.what())));
    return;
  }

  qCInfo(lcP2pVideo) << "P2P video offer started for" << m_session->peer << "sid" << sid
                     << "capture:" << m_session->sending;
  emit videoActiveChanged(leg, true);
  emit videoSendingChanged(leg, m_session->sending);
  if (!m_session->sending) {
    emit videoError(leg, tr("Не удалось запустить камеру"));
  }
  scheduleGatherFallback(sid);
}

void P2pVideoManager::setSending(const QString &leg, bool enabled)
{
  if (!m_session || m_session->leg != leg) {
    return;
  }
  if (enabled == m_session->sending) {
    return;
  }
  if (enabled) {
    const bool ok = startCapture(leg);
    m_session->sending = ok;
    if (!ok) {
      emit videoError(leg, tr("Не удалось запустить камеру"));
    }
  } else {
    stopCapture();
    m_session->sending = false;
  }
  emit videoSendingChanged(leg, m_session->sending);
}

void P2pVideoManager::setScreenSharing(const QString &leg, bool enabled)
{
  if (!m_session || m_session->leg != leg) {
    return;
  }
  const bool wasSending = m_session->sending;
  stopCapture();
  m_screenSharing = enabled;
  bool started = false;
  if (enabled || wasSending) {
    started = startCapture(leg);
  }
  m_session->sending = started;
  m_session->screenSharing = enabled && started;
  emit videoSendingChanged(leg, m_session->sending);
  emit screenSharingChanged(leg, m_session->screenSharing);
}

void P2pVideoManager::closeSession(bool notifyPeer)
{
  if (!m_session) {
    return;
  }
  const QString leg = m_session->leg;
  const QString peer = m_session->peer;
  const QString sid = m_session->sid;
  if (notifyPeer && !sid.isEmpty()) {
    sendSignal(peer, sid, QStringLiteral("bye"));
  }
  stopCapture();
  if (m_session->pc) {
    try {
      m_session->pc->close();
    } catch (const std::exception &e) {
      qCWarning(lcP2pVideo) << "PeerConnection close failed:" << e.what();
    }
  }
  m_session.reset();
  if (m_decoder.isOpen()) {
    m_decoder.close();
  }
  m_screenSharing = false;
  emit videoSendingChanged(leg, false);
  emit screenSharingChanged(leg, false);
  emit videoActiveChanged(leg, false);
}

void P2pVideoManager::handleSignalPayload(const QString &peer, const QByteArray &payload)
{
  const QJsonDocument doc = QJsonDocument::fromJson(payload);
  if (!doc.isObject()) {
    return;
  }
  const QJsonObject obj = doc.object();
  const QString type = obj.value(QStringLiteral("t")).toString();
  const QString sid = obj.value(QStringLiteral("sid")).toString();
  if (sid.isEmpty() || type.isEmpty()) {
    return;
  }
  if (type == QStringLiteral("offer")) {
    handleOffer(peer, sid, obj.value(QStringLiteral("sdp")).toString());
  } else if (type == QStringLiteral("answer")) {
    handleAnswer(peer, sid, obj.value(QStringLiteral("sdp")).toString());
  } else if (type == QStringLiteral("bye")) {
    handleBye(peer, sid);
  }
}

void P2pVideoManager::handleOffer(const QString &peer, const QString &sid, const QString &sdp)
{
  if (sdp.isEmpty() || !sdp.contains(QStringLiteral("m=video"))) {
    return;
  }
  if (m_activeLeg.isEmpty() || !peersEqual(peer, m_activePeer)) {
    // The remote side may send its offer right before our connected state arrives.
    m_pendingOfferPeer = peer;
    m_pendingOfferPayload = QJsonDocument(QJsonObject{
        {QStringLiteral("v"), 1},
        {QStringLiteral("sid"), sid},
        {QStringLiteral("t"), QStringLiteral("offer")},
        {QStringLiteral("sdp"), sdp},
    }).toJson(QJsonDocument::Compact);
    return;
  }
  if (m_session) {
    if (m_session->sid == sid) {
      return;
    }
    if (m_session->offerer) {
      // Both sides clicked «Видео» at once: lower login keeps its offer.
      const QString selfLogin = m_chat ? m_chat->selfLogin() : QString();
      const QString peerLogin = m_chat ? m_chat->normalizedPeer(peer).section(QLatin1Char('@'), 0, 0)
                                       : peer.section(QLatin1Char('@'), 0, 0);
      if (!selfLogin.isEmpty()
          && selfLogin.compare(peerLogin, Qt::CaseInsensitive) < 0) {
        qCInfo(lcP2pVideo) << "Glare: keeping outgoing offer, ignoring incoming from" << peer;
        return;
      }
    }
  }
  acceptOffer(peer, sid, sdp);
}

void P2pVideoManager::acceptOffer(const QString &peer, const QString &sid, const QString &sdp)
{
  if (m_activeLeg.isEmpty() || !peersEqual(peer, m_activePeer)) {
    return;
  }
  if (m_session && m_session->sid == sid) {
    return;
  }
  if (m_session) {
    closeSession(true);
  }

  auto session = std::make_unique<Session>();
  session->leg = m_activeLeg;
  session->peer = m_chat ? m_chat->normalizedPeer(peer) : peer;
  session->sid = sid;
  session->offerer = false;
  m_session = std::move(session);

  try {
    configurePeerConnection(*m_session);
    setupLocalTrack(*m_session, extractVideoMid(sdp));
    m_session->pc->setRemoteDescription(
        rtc::Description(sdp.toStdString(), rtc::Description::Type::Offer));
    m_session->pc->setLocalDescription(rtc::Description::Type::Answer);
    m_session->pc->gatherLocalCandidates();
    const QString leg = m_session->leg;
    m_session->sending = startCapture(leg);
    m_session->screenSharing = m_screenSharing && m_session->sending;
    qCInfo(lcP2pVideo) << "P2P video answer created for" << m_session->peer << "sid" << sid
                       << "capture:" << m_session->sending;
    emit videoActiveChanged(leg, true);
    emit videoSendingChanged(leg, m_session->sending);
    emit screenSharingChanged(leg, m_session->screenSharing);
  } catch (const std::exception &e) {
    qCWarning(lcP2pVideo) << "Failed to answer P2P offer:" << e.what();
    closeSession(true);
    emit videoError(m_activeLeg, tr("Не удалось принять видео: %1")
                                     .arg(QString::fromUtf8(e.what())));
    return;
  }
  scheduleGatherFallback(sid);
}

void P2pVideoManager::handleAnswer(const QString &peer, const QString &sid, const QString &sdp)
{
  if (!m_session || !m_session->offerer || m_session->sid != sid
      || !peersEqual(peer, m_session->peer) || sdp.isEmpty()) {
    return;
  }
  try {
    m_session->pc->setRemoteDescription(
        rtc::Description(sdp.toStdString(), rtc::Description::Type::Answer));
  } catch (const std::exception &e) {
    qCWarning(lcP2pVideo) << "Failed to apply P2P answer:" << e.what();
    const QString leg = m_session->leg;
    closeSession(true);
    emit videoError(leg, tr("Не удалось применить ответ видео"));
    return;
  }
  qCInfo(lcP2pVideo) << "P2P video answer applied for" << m_session->peer << "sid" << sid;
}

void P2pVideoManager::handleBye(const QString &peer, const QString &sid)
{
  if (!m_pendingOfferPayload.isEmpty() && peersEqual(peer, m_pendingOfferPeer)) {
    m_pendingOfferPeer.clear();
    m_pendingOfferPayload.clear();
  }
  if (m_session && m_session->sid == sid && peersEqual(peer, m_session->peer)) {
    const QString leg = m_session->leg;
    closeSession(false);
    qCInfo(lcP2pVideo) << "P2P video closed by remote for" << peer << "leg" << leg;
  }
}

} // namespace itl
