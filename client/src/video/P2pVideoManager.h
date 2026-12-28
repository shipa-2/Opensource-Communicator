#pragma once

#include "video/H264Decoder.h"
#include "video/H264Encoder.h"
#include "video/ScreenCapture.h"
#include "video/VideoCapture.h"

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QString>

#include <memory>

namespace rtc {
class PeerConnection;
class Track;
class RtpPacketizationConfig;
}

namespace itl {

class AppSettings;
class ChatManager;

// Direct OSC-to-OSC video channel. Audio stays on the PBX call; SDP/ICE for
// this second PeerConnection is exchanged over hidden IM control messages.
class P2pVideoManager : public QObject {
    Q_OBJECT

public:
    explicit P2pVideoManager(ChatManager *chat, AppSettings *settings, QObject *parent = nullptr);
    ~P2pVideoManager() override;

    void setActiveCall(const QString &leg, const QString &peer);
    void clearActiveCall(const QString &leg);
    bool canUseForPeer(const QString &peer) const;
    bool hasSession(const QString &leg) const;
    bool isSending(const QString &leg) const;

    void startVideo(const QString &leg);
    void setSending(const QString &leg, bool enabled);
    void setScreenSharing(const QString &leg, bool enabled);
    void setVideoBlur(bool enabled) { m_videoBlur = enabled; }
    void setVideoSource(const QByteArray &cameraId, const QString &screenName = {},
                        bool screenSharing = false);

signals:
    void remoteVideoFrame(const QString &leg, const QImage &frame);
    void localVideoFrame(const QImage &frame);
    void videoSendingChanged(const QString &leg, bool sending);
    void screenSharingChanged(const QString &leg, bool sharing);
    void videoActiveChanged(const QString &leg, bool active);
    void videoError(const QString &leg, const QString &message);

private:
    struct Session;

    bool peersEqual(const QString &a, const QString &b) const;
    void handleSignalPayload(const QString &peer, const QByteArray &payload);
    void handleOffer(const QString &peer, const QString &sid, const QString &sdp);
    void acceptOffer(const QString &peer, const QString &sid, const QString &sdp);
    void handleAnswer(const QString &peer, const QString &sid, const QString &sdp);
    void handleBye(const QString &peer, const QString &sid);

    void configurePeerConnection(Session &session);
    void refreshLocalSdp(Session &session);
    void setupLocalTrack(Session &session, const QString &mid);
    void attachRemoteTrack(const QString &sid, const std::shared_ptr<rtc::Track> &track);
    void scheduleGatherFallback(const QString &sid);
    void maybeSendLocalSdp(const QString &sid);
    void sendSignal(const QString &peer, const QString &sid, const QString &type,
                    const QString &sdp = {});
    void closeSession(bool notifyPeer);

    bool startCapture(const QString &leg);
    void stopCapture();
    void sendCapturedFrame(const QImage &frame);
    void handleCaptureError(const QString &message, bool screen);

    QString bindIPv4() const;
    QString patchSdpLocalAddress(const QString &sdp) const;
    static QString extractVideoMid(const QString &sdp);

    ChatManager *m_chat = nullptr;
    AppSettings *m_settings = nullptr;
    VideoCapture m_videoCapture;
    ScreenCapture m_screenCapture;
    H264Encoder m_encoder;
    H264Decoder m_decoder;
    QElapsedTimer m_frameTimer;
    QByteArray m_cameraDeviceId;
    QString m_screenName;
    bool m_screenSharing = false;
    bool m_videoBlur = false;
    QString m_captureLeg;
    QString m_activeLeg;
    QString m_activePeer;
    QString m_pendingOfferPeer;
    QByteArray m_pendingOfferPayload;
    std::unique_ptr<Session> m_session;
};

} // namespace itl
