// SPDX-License-Identifier: GPL-3.0-or-later
#include "session.h"

#include "json_command.h"
#include "source_projection.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr int kMaximumNotes = 32768;
constexpr int kMaximumReferences = 65536;
constexpr int kMaximumPathBytes = 4096;
constexpr int kMaximumTitleBytes = 512;
constexpr int kMaximumValueBytes = 4096;
constexpr int kMaximumSourceBytes = 16 * 1024 * 1024;
constexpr int kMaximumPlanBytes = 8 * 1024 * 1024;
constexpr int kMaximumOperations = 4096;
constexpr int kMaximumJsonOutput = 70 * 1024 * 1024;

bool boundedString(const QJsonObject &object, const QString &key, int maximumBytes,
                   QString *value) {
    const QJsonValue candidate = object.value(key);
    if (!candidate.isString()) return false;
    const QString text = candidate.toString();
    if (text.size() > maximumBytes || text.contains(QChar::Null)
        || text.toUtf8().size() > maximumBytes) return false;
    *value = text;
    return true;
}

bool boundedInteger(const QJsonObject &object, const QString &key,
                    qint64 minimum, qint64 maximum, qint64 *value) {
    const QJsonValue candidate = object.value(key);
    if (!candidate.isDouble()) return false;
    const double number = candidate.toDouble();
    if (!std::isfinite(number) || std::floor(number) != number
        || number < static_cast<double>(minimum)
        || number > static_cast<double>(maximum)) return false;
    *value = static_cast<qint64>(number);
    return true;
}

bool stringArray(const QJsonValue &value, int maximumCount, int maximumBytes,
                 QStringList *output) {
    if (!value.isArray()) return false;
    const QJsonArray array = value.toArray();
    if (array.size() > maximumCount) return false;
    QStringList result;
    result.reserve(array.size());
    for (const QJsonValue &item : array) {
        if (!item.isString()) return false;
        const QString text = item.toString();
        if (text.size() > maximumBytes || text.contains(QChar::Null)
            || text.toUtf8().size() > maximumBytes) return false;
        result.append(text);
    }
    *output = std::move(result);
    return true;
}

} // namespace

KnowledgeSession::KnowledgeSession(QString knowledgeProvider, QString editorProvider,
                                   QObject *parent)
    : QObject(parent), knowledgeProvider_(std::move(knowledgeProvider)),
      editorProvider_(std::move(editorProvider)), notes_(this), backlinks_(this) {
    if (planDirectory_.isValid())
        QFile::setPermissions(planDirectory_.path(), QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
}

NoteModel *KnowledgeSession::notes() { return &notes_; }
BacklinkModel *KnowledgeSession::backlinks() { return &backlinks_; }
QString KnowledgeSession::vaultPath() const { return vaultPath_; }
QString KnowledgeSession::currentNoteId() const { return currentNoteId_; }
QString KnowledgeSession::currentTitle() const { return currentTitle_; }
QString KnowledgeSession::currentStatus() const { return currentStatus_; }
QString KnowledgeSession::displayText() const { return displayText_; }
QString KnowledgeSession::statusMessageId() const { return statusMessageId_; }
QString KnowledgeSession::statusArgument() const { return statusArgument_; }
bool KnowledgeSession::busy() const { return busy_; }
bool KnowledgeSession::dirty() const { return dirty_; }
bool KnowledgeSession::conflicted() const { return conflicted_; }
bool KnowledgeSession::canUndo() const { return !busy_ && !conflicted_ && undoDepth_ > 0; }
bool KnowledgeSession::canRedo() const { return !busy_ && !conflicted_ && redoDepth_ > 0; }
bool KnowledgeSession::canSave() const { return !busy_ && !conflicted_ && dirty_; }

void KnowledgeSession::runJson(const QString &program, const QStringList &arguments,
                               int outputLimit, int timeoutMs, JsonCallback callback,
                               bool affectsBusy) {
    if (affectsBusy) setBusy(true);
    runBoundedJsonCommand(this, program, arguments, outputLimit, timeoutMs,
        [this, affectsBusy, callback = std::move(callback)](
            int exitCode, const QJsonObject &object, const QString &reason) mutable {
            if (affectsBusy) setBusy(false);
            callback(exitCode, object, reason);
        });
}

void KnowledgeSession::openVault(const QString &path, const QString &initialNote) {
    if (busy_ || dirty_) return;
    const QFileInfo information(path);
    if (path.contains(QChar::Null) || path.toUtf8().size() >= kMaximumPathBytes
        || !information.isAbsolute() || information.isSymLink() || !information.isDir()) {
        setStatus(QStringLiteral("synapse.knowledge.status.invalid-vault"));
        if (!initialSignalled_) {
            initialSignalled_ = true;
            emit initialLoadFinished(false);
        }
        return;
    }
    vaultPath_ = QDir::cleanPath(information.absoluteFilePath());
    currentNoteId_.clear();
    displayText_.clear();
    baseRaw_.clear();
    currentRaw_.clear();
    operations_ = QJsonArray();
    dirty_ = false;
    conflicted_ = false;
    ++loadRevision_;
    ++watchRevision_;
    setStatus(QStringLiteral("synapse.knowledge.status.loading"));
    emit stateChanged();
    loadNotes(initialNote, true);
}

void KnowledgeSession::refreshNotes() {
    if (vaultPath_.isEmpty() || busy_ || dirty_) return;
    loadNotes(currentNoteId_, false);
}

void KnowledgeSession::loadNotes(const QString &preferredNote, bool initial) {
    const quint64 revision = ++loadRevision_;
    runJson(knowledgeProvider_, {QStringLiteral("notes"), vaultPath_,
            QStringLiteral("--allow-invalid"), QStringLiteral("--format"),
            QStringLiteral("json")}, kMaximumJsonOutput, 120000,
            [this, revision, preferredNote, initial](int exitCode,
                                                     const QJsonObject &object,
                                                     const QString &reason) {
        if (revision != loadRevision_) return;
        QVector<NoteModel::Record> records;
        QString vaultSha;
        if (!reason.isEmpty() || exitCode != 0
            || !parseNotes(object, &records, &vaultSha) || records.isEmpty()) {
            setStatus(QStringLiteral("synapse.knowledge.status.contract-error"));
            if (initial && !initialSignalled_) {
                initialSignalled_ = true;
                emit initialLoadFinished(false);
            }
            emit operationFinished(false);
            return;
        }
        notes_.replace(std::move(records));
        vaultSha256_ = vaultSha;
        setStatus(QStringLiteral("synapse.knowledge.status.notes"),
                  QString::number(notes_.rowCount()));
        emit notesChanged();
        QString selected = preferredNote;
        if (notes_.rowForId(selected) < 0) selected = notes_.recordAt(0)->id;
        loadDocument(selected, initial);
    });
}

bool KnowledgeSession::parseNotes(const QJsonObject &object,
                                  QVector<NoteModel::Record> *records,
                                  QString *vaultSha256) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("vaultSha256"),
                            QStringLiteral("summary"), QStringLiteral("notes")})) return false;
    QString schema;
    QString sha;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.knowledge.notes/v1")
        || !boundedString(object, QStringLiteral("vaultSha256"), 64, &sha)
        || !validSha256(sha) || !object.value(QStringLiteral("summary")).isObject()
        || !object.value(QStringLiteral("notes")).isArray()) return false;
    const QJsonObject summary = object.value(QStringLiteral("summary")).toObject();
    if (!exactKeys(summary, {QStringLiteral("notes"), QStringLiteral("sourceBytes"),
                             QStringLiteral("invalidNotes")})) return false;
    qint64 noteCount = 0;
    qint64 sourceBytes = 0;
    qint64 invalidNotes = 0;
    if (!boundedInteger(summary, QStringLiteral("notes"), 0, kMaximumNotes, &noteCount)
        || !boundedInteger(summary, QStringLiteral("sourceBytes"), 0,
                           512LL * 1024LL * 1024LL, &sourceBytes)
        || !boundedInteger(summary, QStringLiteral("invalidNotes"), 0,
                           kMaximumNotes, &invalidNotes)) return false;
    const QJsonArray values = object.value(QStringLiteral("notes")).toArray();
    if (values.size() != noteCount || invalidNotes > noteCount) return false;

    QVector<NoteModel::Record> parsed;
    parsed.reserve(values.size());
    QSet<QString> identities;
    qint64 observedBytes = 0;
    qint64 observedInvalid = 0;
    for (const QJsonValue &value : values) {
        if (!value.isObject()) return false;
        const QJsonObject item = value.toObject();
        if (!exactKeys(item, {QStringLiteral("id"), QStringLiteral("title"),
                QStringLiteral("sourceSha256"), QStringLiteral("sourceBytes"),
                QStringLiteral("status"), QStringLiteral("aliases"),
                QStringLiteral("tags")})) return false;
        NoteModel::Record record;
        if (!boundedString(item, QStringLiteral("id"), kMaximumPathBytes - 1, &record.id)
            || !validRelativeId(record.id) || identities.contains(record.id)
            || !boundedString(item, QStringLiteral("title"), kMaximumTitleBytes,
                              &record.title)
            || !boundedString(item, QStringLiteral("sourceSha256"), 64,
                              &record.sourceSha256)
            || !validSha256(record.sourceSha256)
            || !boundedString(item, QStringLiteral("status"), 16, &record.status)
            || (record.status != QStringLiteral("parsed")
                && record.status != QStringLiteral("invalid"))
            || !boundedInteger(item, QStringLiteral("sourceBytes"), 0,
                               512LL * 1024LL * 1024LL, &record.sourceBytes)
            || !stringArray(item.value(QStringLiteral("aliases")), 32768,
                            kMaximumValueBytes, &record.aliases)
            || !stringArray(item.value(QStringLiteral("tags")), 32768,
                            kMaximumValueBytes, &record.tags)) return false;
        identities.insert(record.id);
        observedBytes += record.sourceBytes;
        if (record.status == QStringLiteral("invalid")) observedInvalid++;
        parsed.append(std::move(record));
    }
    if (observedBytes != sourceBytes || observedInvalid != invalidNotes) return false;
    *records = std::move(parsed);
    *vaultSha256 = sha;
    return true;
}

bool KnowledgeSession::openNoteRow(int row, bool discardChanges) {
    const NoteModel::Record *record = notes_.recordAt(row);
    return record ? openNote(record->id, discardChanges) : false;
}

bool KnowledgeSession::openNote(const QString &id, bool discardChanges) {
    if (busy_ || notes_.rowForId(id) < 0 || (dirty_ && !discardChanges)) return false;
    loadDocument(id);
    return true;
}

void KnowledgeSession::loadDocument(const QString &id, bool initial) {
    const QString path = sourcePath(id);
    if (path.isEmpty()) {
        setStatus(QStringLiteral("synapse.knowledge.status.contract-error"));
        if (initial && !initialSignalled_) {
            initialSignalled_ = true;
            emit initialLoadFinished(false);
        }
        return;
    }
    const quint64 revision = ++loadRevision_;
    ++watchRevision_;
    runJson(editorProvider_, {QStringLiteral("inspect"), path,
            QStringLiteral("--format"), QStringLiteral("json")},
            kMaximumJsonOutput, 15000,
            [this, revision, id, initial](int exitCode, const QJsonObject &object,
                                         const QString &reason) {
        if (revision != loadRevision_) return;
        QByteArray raw;
        QString sha;
        if (!reason.isEmpty() || exitCode != 0 || !parseDocument(object, &raw, &sha)) {
            setStatus(QStringLiteral("synapse.knowledge.status.editor-contract-error"));
            if (initial && !initialSignalled_) {
                initialSignalled_ = true;
                emit initialLoadFinished(false);
            }
            emit operationFinished(false);
            return;
        }
        const int row = notes_.rowForId(id);
        const NoteModel::Record *record = notes_.recordAt(row);
        if (!record || record->sourceSha256 != sha
            || record->sourceBytes != raw.size()) {
            setStatus(QStringLiteral("synapse.knowledge.status.source-stale"));
            if (initial && !initialSignalled_) {
                initialSignalled_ = true;
                emit initialLoadFinished(false);
            }
            emit operationFinished(false);
            return;
        }
        const SourceProjection projection = projectEditorSource(raw);
        if (!projection.valid) {
            setStatus(QStringLiteral("synapse.knowledge.status.editor-contract-error"));
            emit operationFinished(false);
            return;
        }
        currentNoteId_ = id;
        currentTitle_ = record->title;
        currentStatus_ = record->status;
        baseRaw_ = raw;
        currentRaw_ = raw;
        baseSha256_ = sha;
        currentSha256_ = sha;
        displayText_ = projection.text;
        operations_ = QJsonArray();
        undoDepth_ = 0;
        redoDepth_ = 0;
        dirty_ = false;
        conflicted_ = false;
        backlinks_.replace({});
        setStatus(QStringLiteral("synapse.knowledge.status.ready"));
        emit documentChanged(displayText_);
        emit stateChanged();
        loadBacklinks();
        startWatcher();
        if (initial && !initialSignalled_) {
            initialSignalled_ = true;
            emit initialLoadFinished(true);
        }
        emit operationFinished(true);
    });
}

bool KnowledgeSession::parseDocument(const QJsonObject &object, QByteArray *raw,
                                     QString *sha256) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("sourceSha256"),
                            QStringLiteral("sourceBytes"), QStringLiteral("text")})) return false;
    QString schema;
    QString sha;
    QString text;
    qint64 bytes = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.editor.document/v1")
        || !boundedString(object, QStringLiteral("sourceSha256"), 64, &sha)
        || !validSha256(sha)
        || !boundedInteger(object, QStringLiteral("sourceBytes"), 0,
                           kMaximumSourceBytes, &bytes)
        || !boundedString(object, QStringLiteral("text"), kMaximumSourceBytes, &text)
        || !validEditorText(text, kMaximumSourceBytes)) return false;
    const QByteArray encoded = text.toUtf8();
    if (encoded.size() != bytes
        || QString::fromLatin1(QCryptographicHash::hash(encoded,
                QCryptographicHash::Sha256).toHex()) != sha) return false;
    *raw = encoded;
    *sha256 = sha;
    return true;
}

void KnowledgeSession::loadBacklinks() {
    if (currentNoteId_.isEmpty()) return;
    const quint64 revision = loadRevision_;
    const QString id = currentNoteId_;
    runJson(knowledgeProvider_, {QStringLiteral("backlinks"), vaultPath_, id,
            QStringLiteral("--allow-invalid"), QStringLiteral("--format"),
            QStringLiteral("json")}, kMaximumJsonOutput, 120000,
            [this, revision, id](int exitCode, const QJsonObject &object,
                                const QString &reason) {
        if (revision != loadRevision_ || id != currentNoteId_) return;
        QVector<BacklinkModel::Record> records;
        if (!reason.isEmpty() || exitCode != 0
            || !parseBacklinks(object, &records)) {
            backlinks_.replace({});
            setStatus(QStringLiteral("synapse.knowledge.status.backlinks-error"));
            return;
        }
        backlinks_.replace(std::move(records));
        emit stateChanged();
    }, false);
}

bool KnowledgeSession::parseBacklinks(const QJsonObject &object,
                                      QVector<BacklinkModel::Record> *records) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("vaultSha256"),
            QStringLiteral("note"), QStringLiteral("title"), QStringLiteral("count"),
            QStringLiteral("backlinks")})) return false;
    QString schema;
    QString vaultSha;
    QString note;
    QString title;
    qint64 count = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.knowledge.backlinks/v1")
        || !boundedString(object, QStringLiteral("vaultSha256"), 64, &vaultSha)
        || vaultSha != vaultSha256_
        || !boundedString(object, QStringLiteral("note"), kMaximumPathBytes - 1, &note)
        || note != currentNoteId_
        || !boundedString(object, QStringLiteral("title"), kMaximumTitleBytes, &title)
        || !boundedInteger(object, QStringLiteral("count"), 0,
                           kMaximumReferences, &count)
        || !object.value(QStringLiteral("backlinks")).isArray()) return false;
    const QJsonArray values = object.value(QStringLiteral("backlinks")).toArray();
    if (values.size() != count) return false;
    QVector<BacklinkModel::Record> parsed;
    parsed.reserve(values.size());
    static const QSet<QString> kinds = {QStringLiteral("wikilink"),
        QStringLiteral("embed"), QStringLiteral("markdown"), QStringLiteral("image")};
    for (const QJsonValue &value : values) {
        if (!value.isObject()) return false;
        const QJsonObject item = value.toObject();
        if (!exactKeys(item, {QStringLiteral("source"), QStringLiteral("kind"),
                QStringLiteral("heading"), QStringLiteral("block"),
                QStringLiteral("label"), QStringLiteral("startByte"),
                QStringLiteral("endByte")})) return false;
        BacklinkModel::Record record;
        if (!boundedString(item, QStringLiteral("source"), kMaximumPathBytes - 1,
                           &record.source)
            || !validRelativeId(record.source)
            || !boundedString(item, QStringLiteral("kind"), 16, &record.kind)
            || !kinds.contains(record.kind)
            || !boundedString(item, QStringLiteral("heading"), kMaximumValueBytes,
                              &record.heading)
            || !boundedString(item, QStringLiteral("block"), kMaximumValueBytes,
                              &record.block)
            || !boundedString(item, QStringLiteral("label"), kMaximumValueBytes,
                              &record.label)
            || !boundedInteger(item, QStringLiteral("startByte"), 0,
                               512LL * 1024LL * 1024LL, &record.startByte)
            || !boundedInteger(item, QStringLiteral("endByte"), record.startByte,
                               512LL * 1024LL * 1024LL, &record.endByte)) return false;
        parsed.append(std::move(record));
    }
    *records = std::move(parsed);
    return true;
}

void KnowledgeSession::stageDisplayText(const QString &text) {
    if (busy_ || conflicted_ || currentNoteId_.isEmpty()) return;
    const QString normalized = normalizeEditorDisplay(text);
    if (normalized == displayText_) return;
    if (!appendReplaceForDisplay(normalized)) {
        setStatus(QStringLiteral("synapse.knowledge.status.edit-rejected"));
        emit documentChanged(displayText_);
        emit operationFinished(false);
        return;
    }
    runPlan(PlanAction::Replace);
}

bool KnowledgeSession::appendReplaceForDisplay(const QString &text) {
    if (operations_.size() >= kMaximumOperations) return false;
    QJsonObject operation;
    QString normalized;
    if (!buildEditorReplacement(currentRaw_, displayText_, text,
                                kMaximumSourceBytes, &operation, &normalized)
        || normalized != text) return false;
    operations_.append(operation);

    QJsonObject plan;
    plan.insert(QStringLiteral("schema"), QStringLiteral("synapse.editor.plan/v1"));
    plan.insert(QStringLiteral("baseSha256"), baseSha256_);
    plan.insert(QStringLiteral("operations"), operations_);
    if (QJsonDocument(plan).toJson(QJsonDocument::Compact).size() > kMaximumPlanBytes) {
        operations_.removeLast();
        return false;
    }
    return true;
}

void KnowledgeSession::undo() { appendHistoryOperation(PlanAction::Undo); }
void KnowledgeSession::redo() { appendHistoryOperation(PlanAction::Redo); }

void KnowledgeSession::appendHistoryOperation(PlanAction action) {
    if (busy_ || conflicted_ || operations_.size() >= kMaximumOperations) return;
    if ((action == PlanAction::Undo && undoDepth_ <= 0)
        || (action == PlanAction::Redo && redoDepth_ <= 0)) return;
    QJsonObject operation;
    operation.insert(QStringLiteral("op"), action == PlanAction::Undo
        ? QStringLiteral("undo") : QStringLiteral("redo"));
    operations_.append(operation);
    runPlan(action);
}

void KnowledgeSession::save() {
    if (!canSave()) return;
    ++watchRevision_;
    runPlan(PlanAction::Save);
}

void KnowledgeSession::reload() {
    if (currentNoteId_.isEmpty() || busy_) return;
    loadNotes(currentNoteId_, false);
}

bool KnowledgeSession::writePlanFile(QString *pathOut) {
    if (!planDirectory_.isValid() || operations_.isEmpty()
        || operations_.size() > kMaximumOperations) return false;
    QJsonObject plan;
    plan.insert(QStringLiteral("schema"), QStringLiteral("synapse.editor.plan/v1"));
    plan.insert(QStringLiteral("baseSha256"), baseSha256_);
    plan.insert(QStringLiteral("operations"), operations_);
    const QByteArray data = QJsonDocument(plan).toJson(QJsonDocument::Compact);
    if (data.size() > kMaximumPlanBytes) return false;
    const QString path = planDirectory_.filePath(QStringLiteral("plan.json"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        || file.write(data) != data.size()) {
        file.close();
        file.remove();
        return false;
    }
    file.close();
    *pathOut = path;
    return true;
}

void KnowledgeSession::runPlan(PlanAction action) {
    QString planPath;
    if (!writePlanFile(&planPath)) {
        if (action != PlanAction::Save && !operations_.isEmpty()) operations_.removeLast();
        setStatus(QStringLiteral("synapse.knowledge.status.edit-rejected"));
        emit documentChanged(displayText_);
        emit operationFinished(false);
        return;
    }
    const bool write = action == PlanAction::Save;
    const QString path = sourcePath(currentNoteId_);
    QStringList arguments = {QStringLiteral("apply"), path, QStringLiteral("--plan"),
                             planPath};
    if (write) arguments.append(QStringLiteral("--write"));
    arguments.append({QStringLiteral("--format"), QStringLiteral("json")});
    runJson(editorProvider_, arguments, kMaximumJsonOutput, write ? 30000 : 15000,
            [this, action, write](int exitCode, const QJsonObject &object,
                                 const QString &reason) {
        QByteArray raw;
        QString sha;
        bool changed = false;
        bool wrote = false;
        int undoDepth = 0;
        int redoDepth = 0;
        if (exitCode == 3) {
            if (action != PlanAction::Save && !operations_.isEmpty())
                operations_.removeLast();
            setConflict();
            emit operationFinished(false);
            return;
        }
        if (!reason.isEmpty() || exitCode != 0
            || !parseResult(object, write, &raw, &sha, &changed, &wrote,
                            &undoDepth, &redoDepth)) {
            if (action == PlanAction::Save) setConflict();
            else if (!operations_.isEmpty()) operations_.removeLast();
            if (action != PlanAction::Save)
                setStatus(QStringLiteral("synapse.knowledge.status.editor-contract-error"));
            emit documentChanged(displayText_);
            emit operationFinished(false);
            return;
        }
        const SourceProjection projection = projectEditorSource(raw);
        if (!projection.valid) {
            if (action == PlanAction::Save) setConflict();
            else if (!operations_.isEmpty()) operations_.removeLast();
            if (action != PlanAction::Save)
                setStatus(QStringLiteral("synapse.knowledge.status.editor-contract-error"));
            emit documentChanged(displayText_);
            emit operationFinished(false);
            return;
        }
        currentRaw_ = raw;
        currentSha256_ = sha;
        displayText_ = projection.text;
        undoDepth_ = undoDepth;
        redoDepth_ = redoDepth;
        dirty_ = changed;
        if (write) {
            if (!wrote) {
                setStatus(QStringLiteral("synapse.knowledge.status.save-failed"));
                emit operationFinished(false);
                return;
            }
            baseRaw_ = currentRaw_;
            baseSha256_ = currentSha256_;
            operations_ = QJsonArray();
            undoDepth_ = 0;
            redoDepth_ = 0;
            dirty_ = false;
            conflicted_ = false;
            setStatus(QStringLiteral("synapse.knowledge.status.saved"));
            startWatcher();
            refreshIndexAfterSave();
        } else if (conflicted_) {
            setStatus(QStringLiteral("synapse.knowledge.status.external-conflict"));
        } else {
            setStatus(changed ? QStringLiteral("synapse.knowledge.status.modified")
                              : QStringLiteral("synapse.knowledge.status.ready"));
        }
        emit documentChanged(displayText_);
        emit stateChanged();
        emit operationFinished(true);
    });
}

bool KnowledgeSession::parseResult(const QJsonObject &object, bool expectWrite,
                                   QByteArray *rawOut, QString *shaOut,
                                   bool *changedOut, bool *wroteOut,
                                   int *undoDepthOut, int *redoDepthOut) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("baseSha256"),
            QStringLiteral("resultSha256"), QStringLiteral("baseBytes"),
            QStringLiteral("resultBytes"), QStringLiteral("changed"),
            QStringLiteral("wrote"), QStringLiteral("summary"),
            QStringLiteral("text")})) return false;
    QString schema;
    QString baseSha;
    QString resultSha;
    QString text;
    qint64 baseBytes = 0;
    qint64 resultBytes = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.editor.result/v1")
        || !boundedString(object, QStringLiteral("baseSha256"), 64, &baseSha)
        || baseSha != baseSha256_
        || !boundedString(object, QStringLiteral("resultSha256"), 64, &resultSha)
        || !validSha256(resultSha)
        || !boundedInteger(object, QStringLiteral("baseBytes"), 0,
                           kMaximumSourceBytes, &baseBytes)
        || baseBytes != baseRaw_.size()
        || !boundedInteger(object, QStringLiteral("resultBytes"), 0,
                           kMaximumSourceBytes, &resultBytes)
        || !object.value(QStringLiteral("changed")).isBool()
        || !object.value(QStringLiteral("wrote")).isBool()
        || !object.value(QStringLiteral("summary")).isObject()
        || !boundedString(object, QStringLiteral("text"), kMaximumSourceBytes, &text)
        || !validEditorText(text, kMaximumSourceBytes)) return false;
    const QByteArray raw = text.toUtf8();
    if (raw.size() != resultBytes
        || QString::fromLatin1(QCryptographicHash::hash(raw,
                QCryptographicHash::Sha256).toHex()) != resultSha) return false;
    const bool changed = object.value(QStringLiteral("changed")).toBool();
    const bool wrote = object.value(QStringLiteral("wrote")).toBool();
    if (changed != (resultSha != baseSha256_) || (!expectWrite && wrote)
        || (expectWrite && changed && !wrote)) return false;

    const QJsonObject summary = object.value(QStringLiteral("summary")).toObject();
    if (!exactKeys(summary, {QStringLiteral("operations"),
            QStringLiteral("replacements"), QStringLiteral("undos"),
            QStringLiteral("redos"), QStringLiteral("undoDepth"),
            QStringLiteral("redoDepth")})) return false;
    qint64 operationCount = 0;
    qint64 replacementCount = 0;
    qint64 undoCount = 0;
    qint64 redoCount = 0;
    qint64 undoDepth = 0;
    qint64 redoDepth = 0;
    if (!boundedInteger(summary, QStringLiteral("operations"), 0,
                         kMaximumOperations, &operationCount)
        || operationCount != operations_.size()
        || !boundedInteger(summary, QStringLiteral("replacements"), 0,
                           kMaximumOperations, &replacementCount)
        || !boundedInteger(summary, QStringLiteral("undos"), 0,
                           kMaximumOperations, &undoCount)
        || !boundedInteger(summary, QStringLiteral("redos"), 0,
                           kMaximumOperations, &redoCount)
        || !boundedInteger(summary, QStringLiteral("undoDepth"), 0,
                           kMaximumOperations, &undoDepth)
        || !boundedInteger(summary, QStringLiteral("redoDepth"), 0,
                           kMaximumOperations, &redoDepth)
        || replacementCount + undoCount + redoCount != operationCount) return false;
    qint64 expectedReplacements = 0;
    qint64 expectedUndos = 0;
    qint64 expectedRedos = 0;
    for (const QJsonValue &value : operations_) {
        if (!value.isObject()) return false;
        const QString op = value.toObject().value(QStringLiteral("op")).toString();
        if (op == QStringLiteral("replace")) expectedReplacements++;
        else if (op == QStringLiteral("undo")) expectedUndos++;
        else if (op == QStringLiteral("redo")) expectedRedos++;
        else return false;
    }
    if (replacementCount != expectedReplacements || undoCount != expectedUndos
        || redoCount != expectedRedos) return false;
    *rawOut = raw;
    *shaOut = resultSha;
    *changedOut = changed;
    *wroteOut = wrote;
    *undoDepthOut = static_cast<int>(undoDepth);
    *redoDepthOut = static_cast<int>(redoDepth);
    return true;
}

void KnowledgeSession::refreshIndexAfterSave() {
    const QString retainedNote = currentNoteId_;
    runJson(knowledgeProvider_, {QStringLiteral("index"), vaultPath_,
            QStringLiteral("--allow-invalid"), QStringLiteral("--format"),
            QStringLiteral("json")}, 1024 * 1024, 120000,
            [this, retainedNote](int exitCode, const QJsonObject &object,
                                 const QString &reason) {
        QString schema;
        QString sha;
        if (!reason.isEmpty() || exitCode != 0
            || !exactKeys(object, {QStringLiteral("schema"),
                    QStringLiteral("vaultSha256"), QStringLiteral("summary")})
            || !boundedString(object, QStringLiteral("schema"), 96, &schema)
            || schema != QStringLiteral("synapse.knowledge.index/v1")
            || !boundedString(object, QStringLiteral("vaultSha256"), 64, &sha)
            || !validSha256(sha)
            || !object.value(QStringLiteral("summary")).isObject()) {
            setStatus(QStringLiteral("synapse.knowledge.status.index-error"));
            return;
        }
        const QJsonObject summary = object.value(QStringLiteral("summary")).toObject();
        if (!exactKeys(summary, {QStringLiteral("notes"), QStringLiteral("sourceBytes"),
                QStringLiteral("refreshedNotes"), QStringLiteral("reusedNotes"),
                QStringLiteral("removedNotes"), QStringLiteral("invalidNotes")})) {
            setStatus(QStringLiteral("synapse.knowledge.status.index-error"));
            return;
        }
        qint64 notes = 0;
        qint64 bytes = 0;
        qint64 refreshed = 0;
        qint64 reused = 0;
        qint64 removed = 0;
        qint64 invalid = 0;
        if (!boundedInteger(summary, QStringLiteral("notes"), 0, kMaximumNotes, &notes)
            || !boundedInteger(summary, QStringLiteral("sourceBytes"), 0,
                               512LL * 1024LL * 1024LL, &bytes)
            || !boundedInteger(summary, QStringLiteral("refreshedNotes"), 0,
                               kMaximumNotes, &refreshed)
            || !boundedInteger(summary, QStringLiteral("reusedNotes"), 0,
                               kMaximumNotes, &reused)
            || !boundedInteger(summary, QStringLiteral("removedNotes"), 0,
                               kMaximumNotes, &removed)
            || !boundedInteger(summary, QStringLiteral("invalidNotes"), 0,
                               kMaximumNotes, &invalid)
            || refreshed + reused != notes || invalid > notes) {
            setStatus(QStringLiteral("synapse.knowledge.status.index-error"));
            return;
        }
        emit indexRefreshed(static_cast<int>(refreshed), static_cast<int>(reused));
        loadNotes(retainedNote, false);
    });
}

void KnowledgeSession::startWatcher() {
    if (currentNoteId_.isEmpty() || conflicted_) return;
    const quint64 revision = ++watchRevision_;
    const QString id = currentNoteId_;
    const QString sha = baseSha256_;
    const QString path = sourcePath(id);
    runJson(editorProvider_, {QStringLiteral("watch"), path,
            QStringLiteral("--base-sha256"), sha, QStringLiteral("--timeout-ms"),
            QStringLiteral("1000"), QStringLiteral("--format"),
            QStringLiteral("json")}, 16 * 1024, 3000,
            [this, revision, id, sha](int exitCode, const QJsonObject &object,
                                     const QString &reason) {
        if (revision != watchRevision_ || id != currentNoteId_
            || sha != baseSha256_) return;
        bool changed = false;
        if (!reason.isEmpty() || exitCode != 0 || !parseWatch(object, &changed)) {
            setConflict();
            return;
        }
        if (changed) setConflict();
        else QTimer::singleShot(0, this, [this, revision]() {
            if (revision == watchRevision_) startWatcher();
        });
    }, false);
}

bool KnowledgeSession::parseWatch(const QJsonObject &object, bool *changed) const {
    if (!exactKeys(object, {QStringLiteral("schema"), QStringLiteral("baseSha256"),
            QStringLiteral("timeoutMs"), QStringLiteral("changed")})) return false;
    QString schema;
    QString sha;
    qint64 timeout = 0;
    if (!boundedString(object, QStringLiteral("schema"), 96, &schema)
        || schema != QStringLiteral("synapse.editor.watch/v1")
        || !boundedString(object, QStringLiteral("baseSha256"), 64, &sha)
        || sha != baseSha256_
        || !boundedInteger(object, QStringLiteral("timeoutMs"), 1000, 1000, &timeout)
        || !object.value(QStringLiteral("changed")).isBool()) return false;
    *changed = object.value(QStringLiteral("changed")).toBool();
    return true;
}

void KnowledgeSession::setConflict() {
    ++watchRevision_;
    if (conflicted_) return;
    conflicted_ = true;
    setStatus(QStringLiteral("synapse.knowledge.status.external-conflict"));
    emit stateChanged();
}

void KnowledgeSession::setBusy(bool value) {
    if (busy_ == value) return;
    busy_ = value;
    emit stateChanged();
}

void KnowledgeSession::setStatus(const QString &messageId, const QString &argument) {
    statusMessageId_ = messageId;
    statusArgument_ = argument;
    emit statusChanged();
}

QString KnowledgeSession::sourcePath(const QString &id) const {
    if (vaultPath_.isEmpty() || !validRelativeId(id)) return {};
    const QString candidate = QDir::cleanPath(QDir(vaultPath_).absoluteFilePath(id));
    const QString prefix = vaultPath_ == QStringLiteral("/")
        ? QStringLiteral("/") : vaultPath_ + QLatin1Char('/');
    if (!candidate.startsWith(prefix) || candidate.toUtf8().size() >= kMaximumPathBytes)
        return {};
    return candidate;
}

bool KnowledgeSession::validRelativeId(const QString &id) {
    if (id.isEmpty() || id.startsWith(QLatin1Char('/')) || id.contains(QChar::Null)
        || id.toUtf8().size() >= kMaximumPathBytes) return false;
    const QStringList parts = id.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    if (parts.isEmpty()) return false;
    for (const QString &part : parts)
        if (part.isEmpty() || part == QStringLiteral(".")
            || part == QStringLiteral("..")) return false;
    return id.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive);
}

bool KnowledgeSession::validSha256(const QString &value) {
    static const QRegularExpression expression(QStringLiteral("^[0-9a-f]{64}$"));
    return expression.match(value).hasMatch();
}

bool KnowledgeSession::exactKeys(const QJsonObject &object, const QStringList &keys) {
    QSet<QString> expected(keys.begin(), keys.end());
    QSet<QString> actual;
    for (auto iterator = object.begin(); iterator != object.end(); ++iterator)
        actual.insert(iterator.key());
    return actual == expected;
}
