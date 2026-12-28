#include "RingbackPlayer.h"

#include "AudioDeviceUtils.h"
#include "settings/AppSettings.h"

#include <QtMath>

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioOutput>
#include <QAudioSink>
#include <QLoggingCategory>
#include <QMediaPlayer>
#include <QTimer>
#include <QUrl>

Q_LOGGING_CATEGORY(lcRingback, "itl.ringback")

namespace itl {

namespace {
constexpr int kFrameSamples = 960;
constexpr int kToneTicks = 50;
constexpr int kPauseTicks = 200;
constexpr double kAmplitude = 6000.0;
} // namespace

RingbackPlayer::RingbackPlayer(QObject *parent)
    : QObject(parent)
{
}

RingbackPlayer::~RingbackPlayer()
{
  stop();
}

void RingbackPlayer::applySettings(const AppSettings *settings)
{
  m_settings = settings;
}

void RingbackPlayer::start()
{
  stop();

  const auto kind = m_settings ? m_settings->ringbackKind() : AppSettings::RingtoneKind::BuiltinRussian;
  if (kind == AppSettings::RingtoneKind::CustomFile
      && m_settings && !m_settings->ringbackCustomPath().isEmpty()) {
    startCustomFile();
    return;
  }

  startBuiltin();
}

void RingbackPlayer::stop()
{
  stopCustomFile();
  stopBuiltin();
  m_running = false;
}

void RingbackPlayer::startBuiltin()
{
  QAudioFormat format;
  format.setSampleRate(sampleRate);
  format.setChannelCount(2);
  format.setSampleFormat(QAudioFormat::Int16);

  const QString outputId = m_settings ? m_settings->outputDeviceId() : QString();
  const QAudioDevice outputDevice = AudioDeviceUtils::findOutputDevice(outputId);
  if (outputDevice.isNull()) {
    qCWarning(lcRingback) << "No audio output device for ringback";
    return;
  }

  m_sink = new QAudioSink(outputDevice, format, this);
  m_sink->setBufferSize(sampleRate * 2 * static_cast<int>(sizeof(qint16)) / 10);
  // QAudioSink may free its internal QIODevice on backend restart/cork;
  // drop the cached pointer before the next timer tick touches freed memory.
  connect(m_sink, &QAudioSink::stateChanged, this, [this](QAudio::State state) {
    if (state == QAudio::StoppedState) {
      m_output = nullptr;
    }
  });
  m_output = m_sink->start();
  if (!m_output) {
    stopBuiltin();
    return;
  }

  m_phase = 0.0;
  m_ticksInPhase = 0;
  m_tonePhase = true;
  m_running = true;

  m_timer = new QTimer(this);
  connect(m_timer, &QTimer::timeout, this, &RingbackPlayer::tick);
  m_timer->start(20);

  qCInfo(lcRingback) << "Ringback started";
}

void RingbackPlayer::tick()
{
  if (!m_output || !m_sink || m_sink->state() == QAudio::StoppedState) {
    return;
  }

  const auto kind = m_settings ? m_settings->ringbackKind() : AppSettings::RingtoneKind::BuiltinRussian;
  const bool shortTone = kind == AppSettings::RingtoneKind::BuiltinShort;
  const double hz = kind == AppSettings::RingtoneKind::BuiltinClassic ? 440.0 : toneHz;
  const int toneTicks = shortTone ? 20 : kToneTicks;
  const int pauseTicks = shortTone ? 20 : kPauseTicks;

  qint16 buffer[kFrameSamples * 2];
  for (int i = 0; i < kFrameSamples; ++i) {
    const qint16 sample = m_tonePhase ? static_cast<qint16>(kAmplitude * qSin(m_phase)) : qint16(0);
    if (m_tonePhase) {
      m_phase += 2.0 * M_PI * hz / sampleRate;
    }
    buffer[i * 2] = sample;
    buffer[i * 2 + 1] = sample;
  }

  m_output->write(reinterpret_cast<const char *>(buffer), sizeof(buffer));

  ++m_ticksInPhase;
  if (m_tonePhase && m_ticksInPhase >= toneTicks) {
    m_tonePhase = false;
    m_ticksInPhase = 0;
  } else if (!m_tonePhase && m_ticksInPhase >= pauseTicks) {
    m_tonePhase = true;
    m_ticksInPhase = 0;
  }
}

void RingbackPlayer::stopBuiltin()
{
  if (m_timer) {
    m_timer->stop();
    m_timer->deleteLater();
    m_timer = nullptr;
  }
  if (m_sink) {
    m_sink->stop();
    m_sink->deleteLater();
    m_sink = nullptr;
  }
  m_output = nullptr;
}

void RingbackPlayer::startCustomFile()
{
  const QString path = m_settings->ringbackCustomPath();
  m_player = new QMediaPlayer(this);
  m_audioOutput = new QAudioOutput(this);
  const QString outputId = m_settings->outputDeviceId();
  if (!outputId.isEmpty()) {
    m_audioOutput->setDevice(AudioDeviceUtils::findOutputDevice(outputId));
  }
  m_player->setAudioOutput(m_audioOutput);
  m_player->setSource(QUrl::fromLocalFile(path));
  m_player->setLoops(QMediaPlayer::Infinite);
  connect(m_player, &QMediaPlayer::playbackStateChanged, this, [this](QMediaPlayer::PlaybackState state) {
    m_running = state == QMediaPlayer::PlayingState;
  });
  m_player->play();
  m_running = true;
}

void RingbackPlayer::stopCustomFile()
{
  if (m_player) {
    m_player->stop();
    m_player->deleteLater();
    m_player = nullptr;
  }
  if (m_audioOutput) {
    m_audioOutput->deleteLater();
    m_audioOutput = nullptr;
  }
}

} // namespace itl
