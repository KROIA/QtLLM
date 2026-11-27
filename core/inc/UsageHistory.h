#pragma once
#include "QtLLM_base.h"
#include "UsageSample.h"
#include <QObject>
#include <QVector>
#include <QString>
#include <QStringList>

namespace QtLLM {

struct UsageHistoryStore;

// Persistent per-turn usage history stored as JSONL.
// Owned by Client; provides data for UsageStatsWidget.
// All instances using the same file path share one in-memory sample store:
// the file is read once per process, and append() through any instance
// updates every instance and emits sampleAppended() on each of them.
// GUI-thread only.
class QT_LLM_API UsageHistory : public QObject
{
    Q_OBJECT
public:
    explicit UsageHistory(QObject* parent = nullptr);
    ~UsageHistory() override;

    // Override the default storage path; switches this instance to the store
    // shared by all instances using that path.
    void setFilePath(const QString& path);

    // Append a sample to memory and persist to JSONL file.
    void append(const UsageSample& sample);

    // All recorded samples.
    const QVector<UsageSample>& samples() const;

    // Samples within [fromMs, toMs] inclusive.
    QVector<UsageSample> samplesInRange(qint64 fromMs, qint64 toMs) const;

    // Distinct model identifiers across all samples.
    QStringList distinctModels() const;

    // Distinct application names across all samples.
    QStringList distinctApps() const;

    // Distinct agent names (UsageSample::agent, non-empty) recorded within the
    // given application, or within any application when app is empty.
    QStringList distinctAgents(const QString& app = QString()) const;

    // Epoch of the earliest sample, or 0.
    qint64 earliestTimestamp() const;

    // Session start epoch (set at construction time).
    qint64 sessionStartMs() const;

    // Discard in-memory samples and re-read them from the JSONL file (for all
    // instances sharing it). Lets a viewer pick up samples appended by
    // another process.
    void reload();

    // Removes all samples (for all instances sharing the file) and the file.
    // Samples older than two years are dropped automatically on load.
    void clear();

signals:
    void sampleAppended(const QtLLM::UsageSample& sample);

private:
    void attachStore();
    void detachStore();
    UsageHistoryStore& store() const;
    void loadFromFile() const;
    static QJsonObject sampleToJson(const UsageSample& s);
    static UsageSample sampleFromJson(const QJsonObject& obj);
    static void migrateLegacyAgentSamples(QVector<UsageSample>& samples);
    QString defaultFilePath() const;

    UsageHistoryStore*   m_store = nullptr;
    QString              m_filePath;
    qint64               m_sessionStartMs = 0;
};

} // namespace QtLLM
