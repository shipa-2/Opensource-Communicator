#include "CallWindow.h"

#include "DialKeypadWidget.h"
#include "ui/StyleHelper.h"
#include "ui/VideoRenderer.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QDesktopServices>
#include <QUrl>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QSignalBlocker>

CallWindow::CallWindow(QWidget *parent)
    : QDialog(parent)
{
  setObjectName(QStringLiteral("callWindow"));
  setWindowFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
  setModal(false);
  resize(kNormalWidth, kNormalHeight);
  buildUi();

  m_durationTimer = new QTimer(this);
  connect(m_durationTimer, &QTimer::timeout, this, &CallWindow::onTimerTick);

  itl::applyDialogStyle(this);
  captureStandardCallHeight();
  m_minCollapsedHeight = m_standardCallHeight;
  m_collapsedHeight = m_standardCallHeight;
}

namespace {
QString avatarLetter(const QString &displayName)
{
  const QString trimmed = displayName.trimmed();
  if (trimmed.isEmpty()) {
    return QStringLiteral("?");
  }
  return trimmed.left(1).toUpper();
}

class CallAvatarWidget : public QWidget {
public:
  explicit CallAvatarWidget(QWidget *parent = nullptr)
      : QWidget(parent)
  {
    setObjectName(QStringLiteral("callAvatar"));
    setFixedSize(140, 140);
    setAttribute(Qt::WA_StyledBackground, false);
  }

  void setLetter(const QString &letter)
  {
    m_letter = letter.isEmpty() ? QStringLiteral("?") : letter;
    update();
  }

  void setBaseColor(const QString &color)
  {
    m_baseColor = color;
    update();
  }

  void setPhoto(const QPixmap &photo)
  {
    m_photo = photo;
    update();
  }

  void setSpeaking(bool speaking)
  {
    if (m_speaking == speaking) {
      return;
    }
    m_speaking = speaking;
    update();
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    // 5px inset keeps the widest stroke (8px speaking glow = 4px outward) inside the widget.
    const QRectF outer = QRectF(5.0, 5.0, width() - 10.0, height() - 10.0);

    if (!m_photo.isNull()) {
      const QColor bg = m_baseColor.isEmpty() ? palette().color(QPalette::Midlight) : QColor(m_baseColor);
      painter.setPen(Qt::NoPen);
      painter.setBrush(bg);
      painter.drawEllipse(outer);

      QPainterPath clip;
      clip.addEllipse(outer);
      painter.setClipPath(clip);
      const QPixmap scaled =
          m_photo.scaled(outer.size().toSize(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
      const QPointF topLeft(outer.center().x() - scaled.width() / 2.0,
                            outer.center().y() - scaled.height() / 2.0);
      painter.drawPixmap(topLeft, scaled);
      painter.setClipping(false);
    } else {
      const QColor bg = m_baseColor.isEmpty() ? palette().color(QPalette::Midlight) : QColor(m_baseColor);
      painter.setPen(Qt::NoPen);
      painter.setBrush(bg);
      painter.drawEllipse(outer);
      painter.setPen(palette().color(QPalette::WindowText));
      QFont font = painter.font();
      font.setPixelSize(64);
      font.setBold(true);
      painter.setFont(font);
      painter.drawText(outer, Qt::AlignCenter, m_letter);
    }

    if (!m_speaking) {
      painter.setPen(QPen(palette().color(QPalette::Mid), 2.0));
      painter.setBrush(Qt::NoBrush);
      painter.drawEllipse(outer);
      return;
    }

    const QColor accent = palette().color(QPalette::Highlight);
    QPen glowPen(accent, 4.0);
    glowPen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(glowPen);
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(outer);

    QColor soft = accent;
    soft.setAlpha(70);
    QPen softPen(soft, 8.0);
    softPen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(softPen);
    painter.drawEllipse(outer);
  }

private:
  QString m_letter = QStringLiteral("?");
  QString m_baseColor;
  QPixmap m_photo;
  bool m_speaking = false;
};

CallAvatarWidget *callAvatarWidget(QWidget *widget)
{
  return static_cast<CallAvatarWidget *>(widget);
}

// Extracts a phone number suitable for tg://resolve. Peers like
// "701@pbx.example.com" (internal SIP addresses) yield nothing because
// the local part is too short; "79991234567@pbx.example.com" yields the digits.
QString telegramPhoneForPeer(const QString &peer)
{
  QString digits;
  const QString localPart = peer.section(QLatin1Char('@'), 0, 0);
  digits.reserve(localPart.size());
  for (const QChar ch : localPart) {
    if (ch.isDigit()) {
      digits.append(ch);
    }
  }
  if (digits.size() < 7 || digits.size() > 15) {
    return {};
  }
  return digits;
}
} // namespace

void CallWindow::refreshAppearance()
{
  itl::refreshDialogStyle(this);
  if (m_dtmfKeypad) {
    m_dtmfKeypad->refreshAppearance();
  }
  if (m_mode != Mode::Hidden && !m_videoCall) {
    captureStandardCallHeight();
    if (m_dtmfExpanded) {
      updateDtmfExpandedBounds();
    } else {
      applyCollapsedCallBounds();
    }
  }
}

void CallWindow::buildUi()
{
  auto *root = new QVBoxLayout(this);
  m_rootLayout = root;
  root->setContentsMargins(16, 16, 16, 16);
  root->setSpacing(12);

  m_nameLabel = new QLabel;
  m_nameLabel->setObjectName(QStringLiteral("callNameLabel"));
  m_nameLabel->setAlignment(Qt::AlignCenter);
  QFont nameFont = m_nameLabel->font();
  nameFont.setPixelSize(18);
  nameFont.setBold(true);
  m_nameLabel->setFont(nameFont);
  root->addWidget(m_nameLabel);

  m_detailLabel = new QLabel;
  m_detailLabel->setObjectName(QStringLiteral("callDetailLabel"));
  m_detailLabel->setAlignment(Qt::AlignCenter);
  m_detailLabel->setWordWrap(true);
  root->addWidget(m_detailLabel);

  m_telegramBtn = new QPushButton(tr("Написать в Telegram"));
  m_telegramBtn->setObjectName(QStringLiteral("callTelegramBtn"));
  m_telegramBtn->setVisible(false);
  m_telegramBtn->setToolTip(tr("Открыть чат Telegram с этим номером"));
  root->addWidget(m_telegramBtn, 0, Qt::AlignHCenter);

  m_avatarPanel = new QWidget(this);
  auto *avatarRow = new QHBoxLayout(m_avatarPanel);
  avatarRow->setContentsMargins(0, 0, 0, 0);
  avatarRow->addStretch();
  m_avatar = new CallAvatarWidget(m_avatarPanel);
  avatarRow->addWidget(m_avatar);
  avatarRow->addStretch();
  root->addWidget(m_avatarPanel);

  m_videoPanel = new QWidget(this);
  auto *videoLayout = new QHBoxLayout(m_videoPanel);
  videoLayout->setContentsMargins(0, 0, 0, 0);
  videoLayout->setSpacing(12);
  m_remoteVideo = new itl::VideoRenderer(m_videoPanel);
  m_remoteVideo->setFixedSize(520, 293);
  m_remoteVideo->setPlaceholderText(tr("Ожидание видео собеседника..."));
  videoLayout->addWidget(m_remoteVideo, 1, Qt::AlignTop);

  auto *videoSide = new QWidget(m_videoPanel);
  videoSide->setFixedWidth(190);
  m_videoSideLayout = new QVBoxLayout(videoSide);
  m_videoSideLayout->setContentsMargins(0, 0, 0, 0);
  m_videoSideLayout->setSpacing(8);
  m_localVideo = new itl::VideoRenderer(videoSide);
  m_localVideo->setFixedSize(190, 107);
  m_localVideo->setPlaceholderText(tr("Камера"));
  m_videoSideLayout->addWidget(m_localVideo);
  m_videoSideLayout->addStretch();
  videoLayout->addWidget(videoSide, 0, Qt::AlignTop);
  m_videoPanel->setVisible(false);
  m_videoPanel->setFixedHeight(293);
  root->addWidget(m_videoPanel);

  m_statusLabel = new QLabel;
  m_statusLabel->setObjectName(QStringLiteral("callStatusLabel"));
  m_statusLabel->setAlignment(Qt::AlignCenter);
  QFont statusFont = m_statusLabel->font();
  statusFont.setPixelSize(14);
  m_statusLabel->setFont(statusFont);
  root->addWidget(m_statusLabel);

  m_timerLabel = new QLabel;
  m_timerLabel->setObjectName(QStringLiteral("callTimerLabel"));
  m_timerLabel->setAlignment(Qt::AlignCenter);
  QFont timerFont = m_timerLabel->font();
  timerFont.setPixelSize(14);
  m_timerLabel->setFont(timerFont);
  m_timerLabel->setFixedHeight(m_timerLabel->fontMetrics().height() + 4);
  root->addWidget(m_timerLabel);

  m_videoInfoRow = new QWidget(this);
  m_videoInfoLayout = new QHBoxLayout(m_videoInfoRow);
  m_videoInfoLayout->setContentsMargins(0, 0, 0, 0);
  m_videoInfoLayout->setSpacing(14);
  m_videoInfoRow->setFixedHeight(32);
  m_videoInfoRow->setVisible(false);
  root->insertWidget(0, m_videoInfoRow);

  m_notesEdit = new QTextEdit;
  m_notesEdit->setPlaceholderText(tr("Заметка по этому абоненту..."));
  m_notesEdit->setFixedHeight(120);
  root->addWidget(m_notesEdit);

  auto *buttonRow = new QHBoxLayout;
  buttonRow->setSpacing(8);

  m_transferBtn = new QPushButton(tr("Перевод"));
  m_transferBtn->setObjectName(QStringLiteral("callActionBtn"));
  buttonRow->addWidget(m_transferBtn);

  m_hangupBtn = new QPushButton(tr("Сброс"));
  m_hangupBtn->setObjectName(QStringLiteral("callHangupBtn"));
  buttonRow->addWidget(m_hangupBtn);

  m_holdBtn = new QPushButton(tr("Удержание"));
  m_holdBtn->setObjectName(QStringLiteral("callActionBtn"));
  buttonRow->addWidget(m_holdBtn);

  root->addLayout(buttonRow);

  m_dtmfToggleBtn = new QPushButton(tr("Тон"));
  m_dtmfToggleBtn->setObjectName(QStringLiteral("callActionBtn"));
  m_dtmfToggleBtn->setCheckable(true);
  m_dtmfToggleBtn->setVisible(false);
  root->addWidget(m_dtmfToggleBtn);

  m_startVideoBtn = new QPushButton(tr("Видео"));
  m_startVideoBtn->setObjectName(QStringLiteral("callActionBtn"));
  m_startVideoBtn->setVisible(false);
  root->addWidget(m_startVideoBtn);

  m_videoToggleBtn = new QPushButton(tr("Выключить камеру"));
  m_videoToggleBtn->setObjectName(QStringLiteral("callActionBtn"));
  m_videoToggleBtn->setCheckable(true);
  m_videoToggleBtn->setChecked(true);
  m_videoToggleBtn->setVisible(false);
  m_videoSideLayout->insertWidget(1, m_videoToggleBtn);

  m_screenShareBtn = new QPushButton(tr("Демонстрация экрана"));
  m_screenShareBtn->setObjectName(QStringLiteral("callActionBtn"));
  m_screenShareBtn->setCheckable(true);
  m_screenShareBtn->setVisible(false);
  m_videoSideLayout->insertWidget(2, m_screenShareBtn);

  m_videoBlurBtn = new QPushButton(tr("Блюр видео"));
  m_videoBlurBtn->setObjectName(QStringLiteral("callActionBtn"));
  m_videoBlurBtn->setCheckable(true);
  m_videoBlurBtn->setVisible(false);
  m_videoSideLayout->insertWidget(3, m_videoBlurBtn);

  m_answerBtn = new QPushButton(tr("Ответить"));
  m_answerBtn->setObjectName(QStringLiteral("callAnswerBtn"));
  m_answerBtn->setVisible(false);
  root->addWidget(m_answerBtn);

  m_dtmfPanel = new QWidget;
  auto *dtmfLayout = new QVBoxLayout(m_dtmfPanel);
  dtmfLayout->setContentsMargins(0, 0, 0, 0);
  dtmfLayout->setSpacing(6);
  m_dtmfEdit = new QLineEdit;
  m_dtmfEdit->setObjectName(QStringLiteral("callDtmfEdit"));
  m_dtmfEdit->setAlignment(Qt::AlignCenter);
  m_dtmfEdit->setPlaceholderText(tr("Введите тон..."));
  m_dtmfEdit->setMaxLength(128);
  m_dtmfEdit->setValidator(
      new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9*#]*")), m_dtmfEdit));
  dtmfLayout->addWidget(m_dtmfEdit);
  m_dtmfKeypad = new DialKeypadWidget(m_dtmfPanel);
  m_dtmfKeypad->setDtmfMode(true);
  dtmfLayout->addWidget(m_dtmfKeypad);
  m_dtmfPanel->setVisible(false);
  m_dtmfPanel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
  m_dtmfPanel->setMaximumHeight(0);
  root->addWidget(m_dtmfPanel);

  connect(m_hangupBtn, &QPushButton::clicked, this, &CallWindow::hangupRequested);
  connect(m_answerBtn, &QPushButton::clicked, this, &CallWindow::answerRequested);
  connect(m_holdBtn, &QPushButton::clicked, this, &CallWindow::holdRequested);
  connect(m_notesEdit, &QTextEdit::textChanged, this, [this]() {
    if (!m_peer.isEmpty()) {
      emit notesChanged(m_peer, m_notesEdit->toPlainText());
    }
  });
  connect(m_transferBtn, &QPushButton::clicked, this, &CallWindow::transferRequested);
  connect(m_dtmfToggleBtn, &QPushButton::toggled, this, &CallWindow::setDtmfPanelVisible);
  connect(m_telegramBtn, &QPushButton::clicked, this, [this]() {
    const QString phone = telegramPhoneForPeer(m_peer);
    if (!phone.isEmpty()) {
      QDesktopServices::openUrl(QUrl(QStringLiteral("tg://resolve?phone=%1").arg(phone)));
    }
  });
  connect(m_startVideoBtn, &QPushButton::clicked, this, [this]() {
    emit videoSendingRequested(true);
  });
  connect(m_videoToggleBtn, &QPushButton::toggled, this, [this](bool enabled) {
    m_videoToggleBtn->setText(enabled ? tr("Стоп видео") : tr("Включить видео"));
    emit videoSendingRequested(enabled);
  });
  connect(m_screenShareBtn, &QPushButton::toggled, this, [this](bool enabled) {
    m_screenShareBtn->setText(enabled ? tr("Стоп трансляцию")
                                      : tr("Демонстрация экрана"));
    emit screenSharingRequested(enabled);
  });
  connect(m_videoBlurBtn, &QPushButton::toggled, this, [this](bool enabled) {
    m_videoBlurBtn->setText(enabled ? tr("Убрать блюр") : tr("Блюр видео"));
    emit videoBlurRequested(enabled);
  });
  connect(m_dtmfKeypad, &DialKeypadWidget::digitPressed, this, &CallWindow::sendDtmfDigit);
  connect(m_dtmfEdit, &QLineEdit::textEdited, this, [this](const QString &text) {
    int commonPrefix = 0;
    while (commonPrefix < m_dtmfSent.size() && commonPrefix < text.size()
           && m_dtmfSent.at(commonPrefix) == text.at(commonPrefix)) {
      ++commonPrefix;
    }
    for (int i = commonPrefix; i < text.size(); ++i) {
      emit dtmfRequested(QString(text.at(i)));
    }
    m_dtmfSent = text;
  });
}

void CallWindow::applyFixedCallWidth()
{
  const int width = m_videoCall ? 760 : kNormalWidth;
  setMinimumWidth(width);
  setMaximumWidth(width);
}

void CallWindow::captureStandardCallHeight()
{
  if (!layout() || m_videoCall) {
    m_standardCallHeight = kNormalHeight;
    return;
  }

  const bool answerVisible = m_answerBtn && m_answerBtn->isVisible();
  const bool holdVisible = m_holdBtn && m_holdBtn->isVisible();
  const bool transferVisible = m_transferBtn && m_transferBtn->isVisible();
  const bool dtmfVisible = m_dtmfToggleBtn && m_dtmfToggleBtn->isVisible();
  const bool timerVisible = m_timerLabel && m_timerLabel->isVisible();

  if (m_answerBtn) {
    m_answerBtn->setVisible(false);
  }
  if (m_holdBtn) {
    m_holdBtn->setVisible(true);
  }
  if (m_transferBtn) {
    m_transferBtn->setVisible(true);
  }
  if (m_dtmfToggleBtn) {
    m_dtmfToggleBtn->setVisible(!m_videoCall);
  }
  if (m_timerLabel) {
    m_timerLabel->setVisible(true);
  }

  applyFixedCallWidth();
  layout()->activate();
  const int layoutMin = layout()->minimumSize().height();
  const int layoutHint = layout()->sizeHint().height();
  m_standardCallHeight = qMax(kNormalHeight, qMax(layoutMin, layoutHint));

  if (m_answerBtn) {
    m_answerBtn->setVisible(answerVisible);
  }
  if (m_holdBtn) {
    m_holdBtn->setVisible(holdVisible);
  }
  if (m_transferBtn) {
    m_transferBtn->setVisible(transferVisible);
  }
  if (m_dtmfToggleBtn) {
    m_dtmfToggleBtn->setVisible(dtmfVisible);
  }
  if (m_timerLabel) {
    m_timerLabel->setVisible(timerVisible);
  }
}

void CallWindow::applyCollapsedCallBounds()
{
  if (m_videoCall || m_dtmfExpanded) {
    return;
  }

  applyFixedCallWidth();
  if (layout()) {
    layout()->activate();
  }

  const int layoutMin = layout() ? layout()->minimumSize().height() : kNormalHeight;
  m_minCollapsedHeight = qMax(m_standardCallHeight, qMax(kNormalHeight, layoutMin));
  m_collapsedHeight = qMax(m_collapsedHeight, m_minCollapsedHeight);
  setMinimumHeight(m_minCollapsedHeight);
  setMaximumHeight(QWIDGETSIZE_MAX);
  if (height() < m_minCollapsedHeight) {
    resize(kNormalWidth, m_minCollapsedHeight);
  }
}

void CallWindow::updateDtmfExpandedBounds()
{
  applyFixedCallWidth();
  if (!layout()) {
    return;
  }

  layout()->activate();
  const int minH = qMax(m_minCollapsedHeight, layout()->minimumSize().height());
  setMinimumHeight(minH);
  setMaximumHeight(QWIDGETSIZE_MAX);
  if (height() < minH) {
    resize(kNormalWidth, minH);
  }
}

void CallWindow::updateCollapsedMinimumHeight()
{
  applyCollapsedCallBounds();
}

void CallWindow::resetDtmfPanel()
{
  m_dtmfExpanded = false;
  if (m_dtmfPanel) {
    m_dtmfPanel->hide();
    m_dtmfPanel->setFixedHeight(0);
    m_dtmfPanel->setMaximumHeight(0);
    m_dtmfPanel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
  }
  if (m_dtmfToggleBtn) {
    const QSignalBlocker blocker(m_dtmfToggleBtn);
    m_dtmfToggleBtn->setChecked(false);
  }
  if (m_dtmfEdit) {
    m_dtmfEdit->clear();
  }
}

void CallWindow::resetCallWindowLayout()
{
  resetDtmfPanel();
  m_collapsedHeight = m_standardCallHeight;
  applyCollapsedCallBounds();
}

void CallWindow::setMode(Mode mode)
{
  m_mode = mode;
  const bool activeCall = mode == Mode::Active || mode == Mode::IncomingAccepted;
  const bool outgoingCall = mode == Mode::Outgoing;
  const bool showCallControls = activeCall || outgoingCall;

  m_answerBtn->setVisible(mode == Mode::Incoming);
  m_answerBtn->setEnabled(mode == Mode::Incoming);
  m_hangupBtn->setEnabled(mode != Mode::Hidden);
  m_holdBtn->setVisible(showCallControls);
  m_transferBtn->setVisible(showCallControls);
  m_dtmfToggleBtn->setVisible(showCallControls && !m_videoCall);
  m_timerLabel->setVisible(mode == Mode::Active || mode == Mode::IncomingAccepted);
  if (mode == Mode::Incoming || mode == Mode::Outgoing) {
    m_timerLabel->clear();
  }
  updateHoldButtonEnabled();
  m_transferBtn->setEnabled(activeCall);
  m_dtmfToggleBtn->setEnabled(activeCall);
  m_dtmfEnabled = activeCall;
  updateTelegramButton();
  updateStartVideoButton();

  if (mode == Mode::Hidden) {
    setMinimumSize(0, 0);
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
  } else if (m_videoCall) {
    applyFixedCallWidth();
    setMinimumHeight(kNormalHeight);
  } else {
    if (!activeCall) {
      m_dtmfSent.clear();
      resetDtmfPanel();
    }
    applyCollapsedCallBounds();
  }
}

void CallWindow::reject()
{
  if (m_mode != Mode::Hidden) {
    emit hangupRequested();
    return;
  }

  QDialog::reject();
}

void CallWindow::keyPressEvent(QKeyEvent *event)
{
  if (event->key() == Qt::Key_Escape) {
    event->accept();
    return;
  }

  if (m_dtmfEnabled) {
    QString digit;
    switch (event->key()) {
    case Qt::Key_0:
    case Qt::Key_1:
    case Qt::Key_2:
    case Qt::Key_3:
    case Qt::Key_4:
    case Qt::Key_5:
    case Qt::Key_6:
    case Qt::Key_7:
    case Qt::Key_8:
    case Qt::Key_9:
      digit = QString::number(event->key() - Qt::Key_0);
      break;
    case Qt::Key_Asterisk:
    case Qt::Key_multiply:
      digit = QStringLiteral("*");
      break;
    case Qt::Key_NumberSign:
      digit = QStringLiteral("#");
      break;
    default:
      break;
    }
    if (!digit.isEmpty()) {
      sendDtmfDigit(digit);
      event->accept();
      return;
    }
  }

  QDialog::keyPressEvent(event);
}

void CallWindow::setDtmfPanelVisible(bool visible)
{
  const bool showPanel = visible && m_dtmfEnabled;
  if (showPanel && !m_dtmfExpanded) {
    updateCollapsedMinimumHeight();
    m_collapsedHeight = qMax(height(), m_minCollapsedHeight);
  }

  if (m_dtmfPanel) {
    if (showPanel) {
      m_dtmfPanel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
      m_dtmfPanel->setMinimumHeight(0);
      m_dtmfPanel->setMaximumHeight(QWIDGETSIZE_MAX);
      m_dtmfPanel->show();
    } else {
      m_dtmfPanel->hide();
      m_dtmfPanel->setFixedHeight(0);
      m_dtmfPanel->setMaximumHeight(0);
      m_dtmfPanel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    }
  }
  if (m_dtmfToggleBtn && m_dtmfToggleBtn->isChecked() != visible) {
    const QSignalBlocker blocker(m_dtmfToggleBtn);
    m_dtmfToggleBtn->setChecked(visible);
  }
  if (showPanel && m_dtmfKeypad) {
    m_dtmfKeypad->refreshAppearance();
  }
  updateWindowHeightForDtmf(showPanel);
  if (showPanel && m_dtmfEdit) {
    m_dtmfEdit->setFocus(Qt::OtherFocusReason);
  }
}

void CallWindow::updateWindowHeightForDtmf(bool expanded)
{
  applyFixedCallWidth();

  if (expanded) {
    m_dtmfExpanded = true;
    if (layout()) {
      layout()->activate();
    }
    QTimer::singleShot(0, this, [this]() {
      if (!m_dtmfExpanded || !m_dtmfPanel) {
        return;
      }
      m_dtmfPanel->adjustSize();
      updateDtmfExpandedBounds();
      const int minH = minimumHeight();
      resize(kNormalWidth, qMax(height(), minH));
    });
    return;
  }

  m_dtmfExpanded = false;
  if (layout()) {
    layout()->activate();
  }
  QTimer::singleShot(0, this, [this]() {
    applyCollapsedCallBounds();
    resize(kNormalWidth, m_minCollapsedHeight);
  });
}

void CallWindow::sendDtmfDigit(const QString &digit)
{
  if (!m_dtmfEnabled || digit.isEmpty()) {
    return;
  }
  appendDtmfDigit(digit);
  emit dtmfRequested(digit);
}

void CallWindow::appendDtmfDigit(const QString &digit)
{
  m_dtmfSent.append(digit);
  if (m_dtmfEdit) {
    const QSignalBlocker blocker(m_dtmfEdit);
    m_dtmfEdit->setText(m_dtmfSent);
    m_dtmfEdit->setCursorPosition(m_dtmfEdit->text().size());
  }
}

void CallWindow::setVideoCall(bool enabled)
{
  if (m_videoCall == enabled) {
    return;
  }
  m_videoCall = enabled;
  if (enabled) {
    m_rootLayout->removeWidget(m_nameLabel);
    m_rootLayout->removeWidget(m_detailLabel);
    m_rootLayout->removeWidget(m_statusLabel);
    m_rootLayout->removeWidget(m_timerLabel);
    m_detailLabel->setWordWrap(false);
    m_nameLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_detailLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_timerLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_videoInfoLayout->addWidget(m_nameLabel, 3);
    m_videoInfoLayout->addWidget(m_detailLabel, 2);
    m_videoInfoLayout->addWidget(m_statusLabel, 2);
    m_videoInfoLayout->addWidget(m_timerLabel, 1);
    m_videoInfoRow->setVisible(true);
  } else {
    m_videoInfoLayout->removeWidget(m_nameLabel);
    m_videoInfoLayout->removeWidget(m_detailLabel);
    m_videoInfoLayout->removeWidget(m_statusLabel);
    m_videoInfoLayout->removeWidget(m_timerLabel);
    m_videoInfoRow->setVisible(false);
    m_detailLabel->setWordWrap(true);
    m_nameLabel->setAlignment(Qt::AlignCenter);
    m_detailLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_timerLabel->setAlignment(Qt::AlignCenter);
    m_rootLayout->insertWidget(1, m_nameLabel);
    m_rootLayout->insertWidget(2, m_detailLabel);
    const int videoIndex = m_rootLayout->indexOf(m_videoPanel);
    m_rootLayout->insertWidget(videoIndex + 1, m_statusLabel);
    m_rootLayout->insertWidget(videoIndex + 2, m_timerLabel);
  }
  if (m_avatarPanel) {
    m_avatarPanel->setVisible(!enabled);
  }
  if (m_videoPanel) {
    m_videoPanel->setVisible(enabled);
  }
  if (m_videoToggleBtn) {
    m_videoToggleBtn->setVisible(enabled);
  }
  if (m_screenShareBtn) {
    m_screenShareBtn->setVisible(enabled);
  }
  if (m_videoBlurBtn) {
    m_videoBlurBtn->setVisible(enabled);
  }
  if (m_notesEdit) {
    m_notesEdit->setVisible(!enabled);
  }
  if (m_dtmfToggleBtn) {
    m_dtmfToggleBtn->setVisible(!enabled && m_mode != Mode::Hidden);
  }
  if (m_telegramBtn) {
    m_telegramBtn->setVisible(!enabled && m_mode != Mode::Hidden);
  }
  updateStartVideoButton();
  if (!enabled) {
    m_remoteVideo->clear();
    m_localVideo->clear();
  }
  setMinimumWidth(0);
  setMaximumWidth(QWIDGETSIZE_MAX);
  applyFixedCallWidth();
  if (enabled) {
    setMinimumHeight(kNormalHeight);
    resize(760, kNormalHeight);
  } else {
    setMinimumHeight(0);
    resize(kNormalWidth, qMax(kNormalHeight, m_collapsedHeight));
  }
  updateCollapsedMinimumHeight();
}

void CallWindow::setVideoAvailable(bool available)
{
  if (m_videoAvailable == available) {
    return;
  }
  m_videoAvailable = available;
  updateStartVideoButton();
  if (m_mode != Mode::Hidden && !m_videoCall) {
    captureStandardCallHeight();
    applyCollapsedCallBounds();
    resize(kNormalWidth, qMax(height(), m_minCollapsedHeight));
  }
}

void CallWindow::setVideoSending(bool enabled)
{
  if (!m_videoToggleBtn) {
    return;
  }
  const QSignalBlocker blocker(m_videoToggleBtn);
  m_videoToggleBtn->setChecked(enabled);
  m_videoToggleBtn->setText(enabled ? tr("Стоп видео") : tr("Включить видео"));
  m_localVideo->setPlaceholderText(enabled ? tr("Запуск...") : tr("Выключено"));
  if (!enabled) {
    m_localVideo->clear();
  }
}

void CallWindow::setScreenSharing(bool enabled)
{
  if (!m_screenShareBtn) {
    return;
  }
  const QSignalBlocker blocker(m_screenShareBtn);
  m_screenShareBtn->setChecked(enabled);
  m_screenShareBtn->setText(enabled ? tr("Стоп трансляцию")
                                    : tr("Демонстрация экрана"));
  if (enabled) {
    m_localVideo->setPlaceholderText(tr("Выбор экрана..."));
  }
}

void CallWindow::setVideoBlur(bool enabled)
{
  m_videoBlur = enabled;
  if (!m_videoBlurBtn) {
    return;
  }
  const QSignalBlocker blocker(m_videoBlurBtn);
  m_videoBlurBtn->setChecked(enabled);
  m_videoBlurBtn->setText(enabled ? tr("Убрать блюр") : tr("Блюр видео"));
}

void CallWindow::setRemoteVideoFrame(const QImage &frame)
{
  if (m_videoCall && m_remoteVideo) {
    m_remoteVideo->onFrameReceived(frame);
  }
}

void CallWindow::setLocalVideoFrame(const QImage &frame)
{
  if (m_videoCall && m_localVideo) {
    m_localVideo->onFrameReceived(frame);
  }
}

void CallWindow::setNotesText(const QString &text)
{
  const QSignalBlocker blocker(m_notesEdit);
  m_notesEdit->setPlainText(text);
}

QString CallWindow::notesText() const
{
  return m_notesEdit->toPlainText();
}

void CallWindow::setNotesVisible(bool visible)
{
  m_notesEdit->setVisible(visible && !m_videoCall);
}

void CallWindow::setAvatarColor(const QString &color)
{
  m_avatarBaseColor = color;
  resetAudioLevel();
  refreshAvatarBorder();
}

void CallWindow::setAvatarLetter(const QString &displayName)
{
  m_avatarLetter = avatarLetter(displayName);
  refreshAvatarContent();
}

void CallWindow::setAvatarPixmap(const QPixmap &pixmap)
{
  m_avatarPhoto = pixmap;
  refreshAvatarContent();
}

void CallWindow::setRemoteSpeakingIndicator(bool speaking)
{
  m_calibrated = true;
  m_speaking = speaking;
  if (CallAvatarWidget *avatar = callAvatarWidget(m_avatar)) {
    avatar->setSpeaking(speaking);
  }
}

void CallWindow::resetAudioLevel()
{
  m_calibrationSamples = 0;
  m_calibrationSum = 0;
  m_calibrated = false;
  m_speaking = false;
  m_noiseFloor = 0.005f;
  m_speechThreshold = 0.02f;
  if (CallAvatarWidget *avatar = callAvatarWidget(m_avatar)) {
    avatar->setSpeaking(false);
  }
}

void CallWindow::refreshAvatarContent()
{
  CallAvatarWidget *avatar = callAvatarWidget(m_avatar);
  if (!avatar) {
    return;
  }

  avatar->setLetter(m_avatarLetter);
  avatar->setBaseColor(m_avatarBaseColor);
  avatar->setPhoto(m_avatarPhoto);
  avatar->setSpeaking(m_speaking);
}

void CallWindow::refreshAvatarBorder()
{
  if (CallAvatarWidget *avatar = callAvatarWidget(m_avatar)) {
    avatar->setSpeaking(m_speaking);
  }
}

void CallWindow::updateRemoteAudioLevel(float level)
{
  if (m_mode != Mode::Active && m_mode != Mode::IncomingAccepted) {
    return;
  }

  if (!m_calibrated) {
    m_calibrationSamples++;
    m_calibrationSum += level;
    if (m_calibrationSamples >= 50) {
      m_noiseFloor = m_calibrationSum / m_calibrationSamples;
      m_speechThreshold = m_noiseFloor * 4.0f;
      if (m_speechThreshold < 0.01f) {
        m_speechThreshold = 0.01f;
      }
      m_calibrated = true;
    }
    return;
  }

  const bool nowSpeaking = level > m_speechThreshold;
  if (nowSpeaking != m_speaking) {
    m_speaking = nowSpeaking;
    refreshAvatarBorder();
  }
}

void CallWindow::showOutgoing(const QString &peer, const QString &displayName, const QString &detail)
{
  setAttribute(Qt::WA_ShowWithoutActivating, false);
  resetCallWindowLayout();
  m_peer = peer;
  m_displayName = displayName;
  setWindowTitle(tr("%1 — дозвон").arg(displayName));
  m_nameLabel->setText(displayName);
  m_detailLabel->setText(detail);
  m_statusLabel->setText(tr("Дозвон"));
  m_timerLabel->clear();
  setAvatarLetter(displayName);
  setMode(Mode::Outgoing);
  stopTimer();
  applyCollapsedCallBounds();
  show();
  raise();
  activateWindow();
}

void CallWindow::showIncoming(const QString &peer, const QString &displayName, const QString &detail)
{
  setAttribute(Qt::WA_ShowWithoutActivating, true);
  resetCallWindowLayout();
  m_peer = peer;
  m_displayName = displayName;
  setWindowTitle(tr("Входящий: %1").arg(displayName));
  m_nameLabel->setText(displayName);
  m_detailLabel->setText(detail);
  m_statusLabel->setText(tr("Входящий"));
  m_timerLabel->clear();
  setAvatarLetter(displayName);
  setMode(Mode::Incoming);
  stopTimer();
  applyCollapsedCallBounds();
  show();
  raise();
}

void CallWindow::showActive(const QString &peer, const QString &displayName)
{
  setAttribute(Qt::WA_ShowWithoutActivating, false);
  const bool sameOngoingCall = m_peer == peer && m_durationTimer->isActive();
  m_peer = peer;
  m_displayName = displayName;
  setWindowTitle(tr("%1 — разговор").arg(displayName));
  m_nameLabel->setText(displayName);
  m_statusLabel->setText(tr("Разговор"));
  setAvatarLetter(displayName);
  setMode(Mode::Active);
  if (!sameOngoingCall) {
    stopTimer();
  }
  if (m_dtmfExpanded) {
    applyFixedCallWidth();
  } else {
    applyCollapsedCallBounds();
  }
  show();
}

void CallWindow::updateState(const QString &state, const QString &detail)
{
  if (state == QStringLiteral("connecting") || state == QStringLiteral("dialing")) {
    if (!isVisible() || m_peer.isEmpty()) {
      showOutgoing(m_peer.isEmpty() ? detail : m_peer, detail, m_peer);
    }
    m_statusLabel->setText(tr("Дозвон"));
    m_timerLabel->clear();
    return;
  }
  if (state == QStringLiteral("ringing")) {
    m_statusLabel->setText(tr("Вызов на удалённой стороне..."));
    return;
  }
  if (state == QStringLiteral("incoming")) {
    showIncoming(m_peer.isEmpty() ? detail : m_peer, detail, {});
    return;
  }
  if (state == QStringLiteral("connected") || state == QStringLiteral("accepting")
      || state == QStringLiteral("media")) {
    if (state == QStringLiteral("connected")) {
      if (!detail.isEmpty()) {
        m_displayName = detail;
        m_nameLabel->setText(detail);
        setAvatarLetter(detail);
      }
      m_statusLabel->setText(tr("Разговор"));
      setMode(Mode::Active);
      if (m_timerLabel && !m_durationTimer->isActive()) {
        m_timerLabel->setText(tr("Соединение..."));
      }
      if (!m_videoCall && !m_dtmfExpanded) {
        applyCollapsedCallBounds();
      }
      if (!isVisible()) {
        show();
      }
    }
    return;
  }
  if (state == QStringLiteral("hold")) {
    const bool remoteHold = detail == QStringLiteral("remote");
    m_remoteOnHold = remoteHold;
    m_statusLabel->setText(remoteHold ? tr("На удержании") : tr("Удержание"));
    updateHoldButtonEnabled();
    return;
  }
  if (state == QStringLiteral("resumed")) {
    m_remoteOnHold = false;
    m_statusLabel->setText(tr("Разговор"));
    updateHoldButtonEnabled();
    return;
  }
  if (state == QStringLiteral("ended") || state == QStringLiteral("rejected")
      || state == QStringLiteral("error")) {
    closeCall();
  }
}

void CallWindow::beginConversationTimer()
{
  if (m_durationTimer->isActive()) {
    return;
  }
  startTimer();
}

void CallWindow::closeCall()
{
  stopTimer();
  m_remoteOnHold = false;
  setRemoteSpeakingIndicator(false);
  m_avatarPhoto = {};
  m_avatarLetter = QStringLiteral("?");
  refreshAvatarContent();
  m_dtmfSent.clear();
  setVideoCall(false);
  setVideoAvailable(false);
  setVideoSending(false);
  setScreenSharing(false);
  setVideoBlur(false);
  hide();
  setMode(Mode::Hidden);
  resetCallWindowLayout();
}

void CallWindow::startTimer()
{
  m_elapsedSeconds = 0;
  m_timerLabel->setText(formatDuration(0));
  m_durationTimer->start(1000);
}

void CallWindow::stopTimer()
{
  m_durationTimer->stop();
  m_elapsedSeconds = 0;
}

void CallWindow::onTimerTick()
{
  ++m_elapsedSeconds;
  m_timerLabel->setText(formatDuration(m_elapsedSeconds));
}

void CallWindow::updateHoldButtonEnabled()
{
  if (!m_holdBtn) {
    return;
  }
  const bool activeCall = m_mode == Mode::Active || m_mode == Mode::IncomingAccepted;
  m_holdBtn->setEnabled(activeCall && !m_remoteOnHold);
}

void CallWindow::updateStartVideoButton()
{
  if (!m_startVideoBtn) {
    return;
  }
  const bool activeCall = m_mode == Mode::Active || m_mode == Mode::IncomingAccepted;
  m_startVideoBtn->setVisible(m_videoAvailable && !m_videoCall && activeCall);
  m_startVideoBtn->setEnabled(activeCall);
}

void CallWindow::updateTelegramButton()
{
  if (!m_telegramBtn) {
    return;
  }
  const bool activeCall = m_mode == Mode::Active || m_mode == Mode::IncomingAccepted;
  const bool outgoingCall = m_mode == Mode::Outgoing;
  m_telegramBtn->setVisible((activeCall || outgoingCall) && !m_videoCall);
  m_telegramBtn->setEnabled(activeCall && !telegramPhoneForPeer(m_peer).isEmpty());
}

QString CallWindow::formatDuration(int seconds)
{
  return QStringLiteral("%1:%2")
      .arg(seconds / 60, 2, 10, QLatin1Char('0'))
      .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}
