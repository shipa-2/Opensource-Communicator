#include "TranscriptionDialog.h"

#include "asr/TinyAsrModels.h"
#include "protocol/CommunicatorClient.h"
#include "settings/AppSettings.h"
#include "ui/StyleHelper.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace {
bool recordingHasTranscript(const itl::RecordingEntry &entry)
{
    // An existing .txt means the recording was already processed. Empty files
    // are valid results for recordings without recognizable speech.
    return !entry.transcriptPath.isEmpty() && QFileInfo::exists(entry.transcriptPath);
}

void populateLanguageCombo(QComboBox *combo, const QString &packId)
{
    const QSignalBlocker blocker(combo);
    combo->clear();
    for (const itl::TinyAsrPack &pack : itl::tinyAsrPacks()) {
        if (pack.id == packId) {
            for (const QString &lang : pack.languages) {
                combo->addItem(itl::tinyAsrLanguageLabel(lang), lang);
            }
            break;
        }
    }
}
} // namespace

// ---------------------------------------------------------------------------
// Transcription settings: model / language / download
// ---------------------------------------------------------------------------

TranscriptionSettingsDialog::TranscriptionSettingsDialog(QWidget *parent)
    : QDialog(parent)
    , m_models(new itl::TinyAsrModelManager(this))
{
    setWindowTitle(tr("Настройки расшифровки"));
    setObjectName(QStringLiteral("transcriptionSettingsDialog"));
    setModal(false);
    setWindowModality(Qt::NonModal);
    resize(520, 290);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(10);

    auto *form = new QFormLayout;
    form->setSpacing(8);

    m_packCombo = new QComboBox;
    for (const itl::TinyAsrPack &pack : itl::tinyAsrPacks()) {
        m_packCombo->addItem(pack.title, pack.id);
    }
    form->addRow(tr("Модель:"), m_packCombo);

    m_langCombo = new QComboBox;
    m_langCombo->setMinimumWidth(120);
    form->addRow(tr("Язык:"), m_langCombo);
    layout->addLayout(form);

    m_autoAfterCallCheck = new QCheckBox(tr("Расшифровывать после звонка"));
    m_autoAfterCallCheck->setToolTip(tr("Автоматически запускать расшифровку новой записи после завершения звонка, если модель загружена и выбрана"));
    m_autoAfterCallCheck->setChecked(
        QSettings().value(QStringLiteral("asrAutoTranscribeAfterCall"), false).toBool());
    layout->addWidget(m_autoAfterCallCheck);

    QSettings settings;
    const QString savedPack = settings.value(QStringLiteral("asrModelId")).toString();
    if (!savedPack.isEmpty()) {
        const int index = m_packCombo->findData(savedPack);
        if (index >= 0) {
            m_packCombo->setCurrentIndex(index);
        }
    }
    populateLanguageCombo(m_langCombo, m_packCombo->currentData().toString());
    const QString savedLang = settings.value(QStringLiteral("asrLanguage")).toString();
    const int langIndex = m_langCombo->findData(savedLang);
    if (langIndex >= 0) {
        m_langCombo->setCurrentIndex(langIndex);
    }

    m_modelStatusLabel = new QLabel;
    m_modelStatusLabel->setWordWrap(true);
    layout->addWidget(m_modelStatusLabel);

    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->hide();
    layout->addWidget(m_progress);

    m_statusLabel = new QLabel;
    m_statusLabel->setWordWrap(true);
    layout->addWidget(m_statusLabel);

    auto *buttonsRow = new QHBoxLayout;
    buttonsRow->addStretch(1);
    m_downloadBtn = new QPushButton(tr("Скачать модель"));
    m_closeBtn = new QPushButton(tr("Закрыть"));
    buttonsRow->addWidget(m_downloadBtn);
    buttonsRow->addWidget(m_closeBtn);
    layout->addLayout(buttonsRow);

    connect(m_packCombo, &QComboBox::currentIndexChanged, this, &TranscriptionSettingsDialog::onPackChanged);
    connect(m_langCombo, &QComboBox::currentIndexChanged, this, [this]() {
        QSettings s;
        s.setValue(QStringLiteral("asrLanguage"), m_langCombo->currentData().toString());
    });
    connect(m_autoAfterCallCheck, &QCheckBox::toggled, this, [](bool checked) {
        QSettings s;
        s.setValue(QStringLiteral("asrAutoTranscribeAfterCall"), checked);
    });
    connect(m_downloadBtn, &QPushButton::clicked, this, &TranscriptionSettingsDialog::onDownloadClicked);
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::close);

    connect(m_models, &itl::TinyAsrModelManager::statusChanged, this, [this](const QString &text) {
        m_statusLabel->setText(text);
    });
    connect(m_models, &itl::TinyAsrModelManager::progressChanged, this, [this](qint64 received, qint64 total) {
        m_progress->show();
        if (total > 0) {
            m_progress->setRange(0, 1000);
            m_progress->setValue(static_cast<int>((received * 1000) / total));
        } else {
            m_progress->setRange(0, 0);
        }
    });
    connect(m_models, &itl::TinyAsrModelManager::downloadFinished, this, [this](bool ok, const QString &error) {
        m_progress->hide();
        if (ok) {
            m_statusLabel->setText(tr("Модель сохранена в %1")
                                       .arg(QDir::toNativeSeparators(itl::TinyAsrModelManager::modelsDirectory())));
        } else {
            m_statusLabel->setText(error);
        }
        updateModelStatus();
        updateControls();
    });

    updateModelStatus();
    updateControls();
    itl::applyFormDialogStyle(this);
}

void TranscriptionSettingsDialog::onPackChanged()
{
    const QString packId = m_packCombo->currentData().toString();
    populateLanguageCombo(m_langCombo, packId);
    QSettings settings;
    settings.setValue(QStringLiteral("asrModelId"), packId);
    if (!m_langCombo->currentData().toString().isEmpty()) {
        settings.setValue(QStringLiteral("asrLanguage"), m_langCombo->currentData().toString());
    }
    updateModelStatus();
    updateControls();
}

void TranscriptionSettingsDialog::updateModelStatus()
{
    const QString packId = m_packCombo->currentData().toString();
    if (m_models->isPackReady(packId)) {
        m_modelStatusLabel->setText(tr("Модель загружена (%1)")
                                        .arg(QDir::toNativeSeparators(itl::TinyAsrModelManager::modelPath(packId))));
    } else {
        m_modelStatusLabel->setText(tr("Модель не загружена (около 35 МБ, скачивается с HuggingFace)"));
    }
    if (!itl::tinyAsrAvailable()) {
        m_modelStatusLabel->setText(tr("Эта сборка собрана без TinyASR (нужен Rust/cargo)"));
    }
}

void TranscriptionSettingsDialog::updateControls()
{
    const bool available = itl::tinyAsrAvailable();
    const bool ready = m_models->isPackReady(m_packCombo->currentData().toString());
    m_downloadBtn->setEnabled(available && !m_models->isBusy());
    m_downloadBtn->setText(ready ? tr("Проверить") : tr("Скачать модель"));
    m_packCombo->setEnabled(!m_models->isBusy());
    m_langCombo->setEnabled(!m_models->isBusy());
}

void TranscriptionSettingsDialog::onDownloadClicked()
{
    const QString packId = m_packCombo->currentData().toString();
    if (!itl::tinyAsrAvailable()) {
        return;
    }
    if (m_models->isPackReady(packId)) {
        m_statusLabel->setText(tr("Модель уже загружена"));
        return;
    }
    m_statusLabel->setText(tr("Подготовка загрузки..."));
    m_progress->show();
    m_progress->setRange(0, 0);
    updateControls();
    m_models->downloadPack(packId);
}

// ---------------------------------------------------------------------------
// Transcription list: start/stop/cancel and per-recording progress
// ---------------------------------------------------------------------------

TranscriptionDialog::TranscriptionDialog(itl::CommunicatorClient *client, QWidget *parent,
                                         const QStringList &preselectFiles,
                                         bool selectAll, bool autoStart)
    : QDialog(parent)
    , m_client(client)
    , m_models(new itl::TinyAsrModelManager(this))
{
    setWindowTitle(tr("Расшифровка звонков"));
    setObjectName(QStringLiteral("transcriptionDialog"));
    // Background tool window: never block the communicator (calls, chat, main window).
    setModal(false);
    setWindowModality(Qt::NonModal);
    resize(820, 580);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(8);

    m_directory = m_client->appSettings().recordingDirectory();
    if (m_directory.trimmed().isEmpty()) {
        m_directory = itl::AppSettings::defaultRecordingDirectory();
    }

    auto *dirRow = new QHBoxLayout;
    m_dirLabel = new QLabel(tr("Папка записей: %1").arg(QDir::toNativeSeparators(m_directory)));
    m_dirLabel->setWordWrap(true);
    dirRow->addWidget(m_dirLabel, 1);
    m_refreshBtn = new QPushButton(tr("Обновить"));
    dirRow->addWidget(m_refreshBtn);
    layout->addLayout(dirRow);

    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);
    m_progress->setTextVisible(false);
    m_progress->hide();
    layout->addWidget(m_progress);

    m_statusLabel = new QLabel;
    m_statusLabel->setWordWrap(true);
    layout->addWidget(m_statusLabel);

    auto *contentRow = new QHBoxLayout;
    m_recordingsTree = new QTreeWidget;
    m_recordingsTree->setColumnCount(2);
    m_recordingsTree->setHeaderLabels({tr("Звонок"), tr("Прогресс")});
    m_recordingsTree->setRootIsDecorated(false);
    m_recordingsTree->setUniformRowHeights(true);
    m_recordingsTree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_recordingsTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_recordingsTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    contentRow->addWidget(m_recordingsTree, 1);

    m_preview = new QPlainTextEdit;
    m_preview->setReadOnly(true);
    m_preview->setPlaceholderText(tr("Текст расшифровки появится здесь"));
    contentRow->addWidget(m_preview, 1);
    layout->addLayout(contentRow, 1);

    auto *buttonsRow = new QHBoxLayout;
    buttonsRow->addStretch(1);
    m_startBtn = new QPushButton(tr("Старт"));
    m_stopBtn = new QPushButton(tr("Остановить"));
    m_cancelBtn = new QPushButton(tr("Отмена"));
    buttonsRow->addWidget(m_startBtn);
    buttonsRow->addWidget(m_stopBtn);
    buttonsRow->addWidget(m_cancelBtn);
    layout->addLayout(buttonsRow);

    connect(m_refreshBtn, &QPushButton::clicked, this, &TranscriptionDialog::refreshFileList);
    connect(m_startBtn, &QPushButton::clicked, this, &TranscriptionDialog::onStartClicked);
    connect(m_stopBtn, &QPushButton::clicked, this, &TranscriptionDialog::onStopClicked);
    connect(m_cancelBtn, &QPushButton::clicked, this, &QDialog::close);
    connect(m_recordingsTree, &QTreeWidget::itemSelectionChanged, this, &TranscriptionDialog::onFileSelectionChanged);

    refreshFileList();
    if (selectAll || !preselectFiles.isEmpty()) {
        m_recordingsTree->clearSelection();
        for (int i = 0; i < m_recordings.size(); ++i) {
            const itl::RecordingEntry &entry = m_recordings.at(i);
            // "Transcribe all" must only queue recordings that still lack a .txt;
            // otherwise every restart redoes already finished calls from the top.
            bool match = selectAll && !recordingHasTranscript(entry);
            if (!match && !selectAll) {
                for (const QString &path : entry.audioPaths) {
                    if (preselectFiles.contains(path)) {
                        match = true;
                        break;
                    }
                }
                if (!match && preselectFiles.contains(entry.primaryAudioPath)) {
                    match = true;
                }
            }
            if (match) {
                if (QTreeWidgetItem *item = m_recordingsTree->topLevelItem(i)) {
                    item->setSelected(true);
                }
            }
        }
        onFileSelectionChanged();
        if (selectAll && selectedRecordingIndexes().isEmpty()) {
            m_statusLabel->setText(tr("Все записи уже расшифрованы"));
        }
    }
    updateControls();

    if (!currentModelReady() && itl::tinyAsrAvailable()) {
        m_statusLabel->setText(tr("Модель не загружена — откройте «Настройки → Запись → Настройки расшифровки»"));
    }

    if (autoStart && itl::tinyAsrAvailable() && currentModelReady()
        && !selectedRecordingIndexes().isEmpty()) {
        QTimer::singleShot(0, this, [this]() { onStartClicked(); });
    }

    itl::applyFormDialogStyle(this);
}

TranscriptionDialog::~TranscriptionDialog()
{
    stopWorkerThread();
}

void TranscriptionDialog::closeEvent(QCloseEvent *event)
{
    if (m_running) {
        // Closing while a job is active cancels it cooperatively and closes once the
        // worker has stopped; the rest of the app stays fully interactive meanwhile.
        m_closeRequested = true;
        m_stopRequested = true;
        if (m_worker) {
            m_worker->requestCancel();
        }
        m_statusLabel->setText(tr("Остановка расшифровки..."));
        updateControls();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

QString TranscriptionDialog::currentPackId() const
{
    QSettings settings;
    QString packId = settings.value(QStringLiteral("asrModelId")).toString();
    if (packId.isEmpty()) {
        const QList<itl::TinyAsrPack> packs = itl::tinyAsrPacks();
        if (!packs.isEmpty()) {
            packId = packs.first().id;
        }
    }
    return packId;
}

QString TranscriptionDialog::currentLanguage(const QString &packId) const
{
    QSettings settings;
    const QString saved = settings.value(QStringLiteral("asrLanguage")).toString();
    for (const itl::TinyAsrPack &pack : itl::tinyAsrPacks()) {
        if (pack.id == packId) {
            if (!saved.isEmpty() && pack.languages.contains(saved)) {
                return saved;
            }
            if (!pack.languages.isEmpty()) {
                return pack.languages.first();
            }
            break;
        }
    }
    return saved;
}

bool TranscriptionDialog::currentModelReady() const
{
    return itl::tinyAsrAvailable() && m_models->isPackReady(currentPackId());
}

void TranscriptionDialog::refreshFileList()
{
    if (m_running) {
        return;
    }
    m_recordingsTree->clear();
    m_recordings.clear();
    const QDir dir(m_directory);
    if (!dir.exists()) {
        m_statusLabel->setText(tr("Папка записей не найдена: %1").arg(QDir::toNativeSeparators(m_directory)));
        updateControls();
        return;
    }

    m_recordings = itl::listRecordings(m_directory);
    for (int i = 0; i < m_recordings.size(); ++i) {
        const itl::RecordingEntry &entry = m_recordings.at(i);
        const bool transcribed = recordingHasTranscript(entry);
        auto *item = new QTreeWidgetItem(m_recordingsTree);
        QString label = entry.title;
        if (entry.dualTrack) {
            label += tr("  [диалог: Оператор + Абонент]");
        }
        item->setText(0, (transcribed ? QStringLiteral("✓ ") : QString()) + label);
        item->setText(1, transcribed ? tr("Готово") : QStringLiteral("—"));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setData(0, Qt::UserRole, i);
        QString tip = entry.audioPaths.join(QLatin1Char('\n'));
        if (transcribed) {
            tip += QStringLiteral("\n\n") + tr("Расшифровка: %1").arg(entry.transcriptPath);
        }
        item->setToolTip(0, tip);
    }
    if (m_recordingsTree->topLevelItemCount() == 0) {
        m_statusLabel->setText(tr("В папке записей пока нет аудиофайлов"));
    }
    updateControls();
}

QList<int> TranscriptionDialog::selectedRecordingIndexes() const
{
    QList<int> result;
    const QList<QTreeWidgetItem *> items = m_recordingsTree->selectedItems();
    for (QTreeWidgetItem *item : items) {
        const int index = item->data(0, Qt::UserRole).toInt();
        if (index >= 0 && index < m_recordings.size()) {
            result.append(index);
        }
    }
    return result;
}

QList<itl::RecordingEntry> TranscriptionDialog::selectedRecordings() const
{
    QList<itl::RecordingEntry> result;
    for (int index : selectedRecordingIndexes()) {
        result.append(m_recordings.at(index));
    }
    return result;
}

void TranscriptionDialog::onFileSelectionChanged()
{
    const QList<itl::RecordingEntry> entries = selectedRecordings();
    if (entries.size() == 1) {
        QFile file(entries.first().transcriptPath);
        if (file.open(QIODevice::ReadOnly)) {
            m_preview->setPlainText(QString::fromUtf8(file.readAll()));
        } else {
            m_preview->clear();
        }
    } else {
        m_preview->clear();
    }
    updateControls();
}

void TranscriptionDialog::updateControls()
{
    const bool hasModel = currentModelReady();
    bool hasUntranscribed = false;
    for (const itl::RecordingEntry &entry : m_recordings) {
        if (!recordingHasTranscript(entry)) {
            hasUntranscribed = true;
            break;
        }
    }
    if (m_running) {
        m_startBtn->setEnabled(false);
        m_stopBtn->setEnabled(!m_stopRequested);
        m_refreshBtn->setEnabled(false);
    } else {
        m_startBtn->setEnabled(hasModel && hasUntranscribed);
        m_stopBtn->setEnabled(false);
        m_refreshBtn->setEnabled(true);
    }
    m_cancelBtn->setEnabled(true);
}

void TranscriptionDialog::onStopClicked()
{
    if (!m_running || m_stopRequested) {
        return;
    }
    m_stopRequested = true;
    if (m_worker) {
        m_worker->requestCancel();
    }
    m_statusLabel->setText(tr("Остановка расшифровки..."));
    updateControls();
}

void TranscriptionDialog::updateProgressRows()
{
    float sum = 0.0f;
    for (float f : m_jobFractions) {
        sum += f;
    }
    const float overall = m_totalJobs > 0
        ? qBound(0.0f, sum / static_cast<float>(m_totalJobs), 0.999f)
        : 0.0f;
    m_progress->show();
    m_progress->setRange(0, 1000);
    m_progress->setValue(static_cast<int>(overall * 1000));
}

void TranscriptionDialog::onStartClicked()
{
    if (m_running) {
        return;
    }
    const QString packId = currentPackId();
    if (!itl::tinyAsrAvailable() || !m_models->isPackReady(packId)) {
        m_statusLabel->setText(tr("Модель не загружена — откройте «Настройки → Запись → Настройки расшифровки»"));
        updateControls();
        return;
    }
    const QString language = currentLanguage(packId);
    if (language.isEmpty()) {
        m_statusLabel->setText(tr("Не выбран язык расшифровки"));
        return;
    }

    QList<int> indexes = selectedRecordingIndexes();
    if (indexes.isEmpty()) {
        for (int i = 0; i < m_recordings.size(); ++i) {
            if (!recordingHasTranscript(m_recordings.at(i))) {
                indexes.append(i);
            }
        }
    }
    QList<int> targetIndexes;
    for (int index : indexes) {
        if (index >= 0 && index < m_recordings.size()
            && !recordingHasTranscript(m_recordings.at(index))) {
            targetIndexes.append(index);
        }
    }
    if (targetIndexes.isEmpty()) {
        m_statusLabel->setText(tr("Выбранные записи уже расшифрованы — существующие .txt не перезаписываются"));
        return;
    }

    QSettings settings;
    settings.setValue(QStringLiteral("asrModelId"), packId);
    settings.setValue(QStringLiteral("asrLanguage"), language);

    QList<itl::TranscriptionJob> jobs;
    m_jobRowIndexes.clear();
    for (int index : targetIndexes) {
        const itl::RecordingEntry &entry = m_recordings.at(index);
        itl::TranscriptionJob job;
        job.audioPaths = entry.audioPaths;
        job.outputPath = entry.transcriptPath;
        jobs.append(job);
        m_jobRowIndexes.append(index);
        if (QTreeWidgetItem *item = m_recordingsTree->topLevelItem(index)) {
            item->setText(1, tr("Ожидание"));
            item->setToolTip(1, QString());
        }
    }

    stopWorkerThread();
    m_closeRequested = false;
    m_stopRequested = false;
    m_completedJobs = 0;
    m_totalJobs = jobs.size();
    m_jobFractions = QVector<float>(m_totalJobs, 0.0f);
    m_jobStates = QVector<int>(m_totalJobs, 0);
    m_thread = new QThread(this);
    m_worker = new itl::TinyAsrBatchWorker(
        jobs,
        itl::TinyAsrModelManager::modelPath(packId),
        itl::TinyAsrModelManager::vadPath(),
        language);
    m_worker->moveToThread(m_thread);

    connect(m_thread, &QThread::started, m_worker, &itl::TinyAsrBatchWorker::run);
    connect(m_worker, &itl::TinyAsrBatchWorker::fileProgress, this,
            [this](int index, double positionSec, float fraction) {
                if (m_stopRequested) {
                    return;
                }
                if (index < 0 || index >= m_jobRowIndexes.size()) {
                    return;
                }
                m_jobFractions[index] = qMax(m_jobFractions[index], qBound(0.0f, fraction, 0.99f));
                m_jobStates[index] = 1;
                const int rowIndex = m_jobRowIndexes.at(index);
                if (QTreeWidgetItem *item = m_recordingsTree->topLevelItem(rowIndex)) {
                    item->setText(1, tr("%1% · %2 с")
                                         .arg(static_cast<int>(fraction * 100.0f))
                                         .arg(positionSec, 0, 'f', 1));
                }
                updateProgressRows();
                const QString title = rowIndex >= 0 && rowIndex < m_recordings.size()
                    ? m_recordings.at(rowIndex).title : QString();
                m_statusLabel->setText(tr("Расшифровано %1 из %2 · сейчас: %3")
                                           .arg(m_completedJobs)
                                           .arg(m_totalJobs)
                                           .arg(title));
            });
    connect(m_worker, &itl::TinyAsrBatchWorker::fileFinished, this,
            [this](int index, const QString &outputPath, const QString &text, const QString &error) {
                if (index < 0 || index >= m_jobRowIndexes.size()) {
                    return;
                }
                m_jobFractions[index] = 1.0f;
                m_jobStates[index] = error.isEmpty() ? 2 : 3;
                m_completedJobs = qMin(m_totalJobs, m_completedJobs + 1);
                const int rowIndex = m_jobRowIndexes.at(index);
                QTreeWidgetItem *item = m_recordingsTree->topLevelItem(rowIndex);
                if (!error.isEmpty()) {
                    if (item) {
                        item->setText(1, tr("Ошибка"));
                        item->setToolTip(1, error);
                    }
                    m_statusLabel->setText(tr("Ошибка (%1 из %2): %3")
                                               .arg(m_completedJobs)
                                               .arg(m_totalJobs)
                                               .arg(error));
                    return;
                }
                if (item) {
                    item->setText(1, tr("Готово"));
                    item->setToolTip(1, QDir::toNativeSeparators(outputPath));
                    const QString current = item->text(0);
                    if (!current.startsWith(QStringLiteral("✓ "))) {
                        item->setText(0, QStringLiteral("✓ ") + current);
                    }
                    if (item->isSelected()) {
                        m_preview->setPlainText(text);
                    }
                }
                updateProgressRows();
                m_statusLabel->setText(tr("Готово %1 из %2").arg(m_completedJobs).arg(m_totalJobs));
            });
    connect(m_worker, &itl::TinyAsrBatchWorker::batchFinished, this, [this]() {
        m_running = false;
        m_progress->hide();
        if (m_thread) {
            QThread *thread = m_thread;
            m_thread = nullptr;
            connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->quit();
        }
        if (m_worker) {
            m_worker->deleteLater();
            m_worker = nullptr;
        }
        const bool stopped = m_stopRequested;
        if (stopped) {
            for (int i = 0; i < m_jobRowIndexes.size(); ++i) {
                if (i < m_jobStates.size() && m_jobStates.at(i) < 2) {
                    if (QTreeWidgetItem *item = m_recordingsTree->topLevelItem(m_jobRowIndexes.at(i))) {
                        item->setText(1, tr("Остановлено"));
                    }
                }
            }
            m_statusLabel->setText(tr("Расшифровка остановлена. Готовые файлы сохранены."));
        } else {
            m_statusLabel->setText(tr("Расшифровка завершена: %1 из %2")
                                       .arg(m_completedJobs)
                                       .arg(m_totalJobs));
        }
        m_stopRequested = false;
        updateControls();
        if (m_closeRequested) {
            m_closeRequested = false;
            QTimer::singleShot(0, this, [this]() { close(); });
        }
    });

    m_running = true;
    m_progress->show();
    m_progress->setRange(0, 0);
    m_statusLabel->setText(tr("Запуск расшифровки..."));
    updateControls();
    // Low priority: audio/WebRTC and UI stay responsive while transcribing.
    m_thread->start(QThread::LowPriority);
}

void TranscriptionDialog::stopWorkerThread()
{
    if (m_worker) {
        m_worker->requestCancel();
    }
    if (m_thread) {
        if (m_thread->isRunning()) {
            m_thread->quit();
            if (!m_thread->wait(15000)) {
                // Last resort on app shutdown; normally cancellation stops ffmpeg/ASR quickly.
                m_thread->terminate();
                m_thread->wait(2000);
            }
        }
        delete m_thread;
        m_thread = nullptr;
    }
    if (m_worker) {
        delete m_worker;
        m_worker = nullptr;
    }
    m_running = false;
}
