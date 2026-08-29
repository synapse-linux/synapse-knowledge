// SPDX-License-Identifier: GPL-3.0-or-later
#include "localization.h"
#include "session.h"
#include "source_projection.h"
#include "window.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QPlainTextEdit>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

class GuiSessionTest final : public QObject {
    Q_OBJECT

private:
    static bool writeFile(const QString &path, const QByteArray &content) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
        const bool complete = file.write(content) == content.size();
        file.close();
        return complete && QFile::setPermissions(path, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner);
    }

    static QByteArray readFile(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return {};
        return file.readAll();
    }

    static bool lastSuccess(const QSignalSpy &spy) {
        return !spy.isEmpty() && spy.last().size() == 1 && spy.last().first().toBool();
    }

private slots:
    void randomizedSourceProjectionPreservesUneditedBytes() {
        QRandomGenerator random(0x51a9e7U);
        const QList<QByteArray> rawTokens = {QByteArray("a"), QByteArray(" "),
            QByteArray("\n"), QByteArray("\r\n"), QByteArray("\xc3\xa9"),
            QByteArray("\xf0\x9f\x98\x80"), QByteArray("[[x]]"), QByteArray("---")};
        const QStringList insertions = {QStringLiteral("x"), QStringLiteral("new\nline"),
            QStringLiteral("🚀"), QStringLiteral("é"), QStringLiteral("[[future]]")};
        for (int sequence = 0; sequence < 500; ++sequence) {
            QByteArray raw = sequence % 3 == 0 ? QByteArray("\xef\xbb\xbf", 3)
                                                : QByteArray();
            const int tokenCount = 4 + static_cast<int>(random.bounded(24U));
            for (int token = 0; token < tokenCount; ++token)
                raw.append(rawTokens.at(static_cast<int>(random.bounded(
                    static_cast<quint32>(rawTokens.size())))));
            const SourceProjection projection = projectEditorSource(raw);
            QVERIFY(projection.valid);
            QVector<int> boundaries;
            for (int index = 0; index < projection.rawBoundaries.size(); ++index)
                if (projection.rawBoundaries.at(index) >= 0) boundaries.append(index);
            QVERIFY(!boundaries.isEmpty());
            int first = static_cast<int>(random.bounded(static_cast<quint32>(boundaries.size())));
            int second = static_cast<int>(random.bounded(static_cast<quint32>(boundaries.size())));
            if (first > second) std::swap(first, second);
            const int startDisplay = boundaries.at(first);
            const int endDisplay = boundaries.at(second);
            const QString inserted = insertions.at(static_cast<int>(random.bounded(
                static_cast<quint32>(insertions.size()))));
            const QString requested = projection.text.left(startDisplay) + inserted
                + projection.text.mid(endDisplay);
            if (requested == projection.text) continue;
            QJsonObject operation;
            QString normalized;
            QVERIFY(buildEditorReplacement(raw, projection.text, requested,
                                            16 * 1024 * 1024,
                                            &operation, &normalized));
            QCOMPARE(normalized, requested);
            const qint64 startRaw = operation.value(QStringLiteral("startByte")).toInteger(-1);
            const qint64 endRaw = operation.value(QStringLiteral("endByte")).toInteger(-1);
            QVERIFY(startRaw >= 0 && endRaw >= startRaw && endRaw <= raw.size());
            const QByteArray replacement = operation.value(QStringLiteral("text"))
                .toString().toUtf8();
            const QByteArray edited = raw.left(startRaw) + replacement + raw.mid(endRaw);
            QCOMPARE(edited.left(startRaw), raw.left(startRaw));
            QCOMPARE(edited.mid(startRaw + replacement.size()), raw.mid(endRaw));
            const SourceProjection result = projectEditorSource(edited);
            QVERIFY(result.valid);
            QCOMPARE(result.text, requested);
        }
        QVERIFY(!projectEditorSource(QByteArray("a\0b", 3)).valid);
        QVERIFY(!projectEditorSource(QByteArray("\xc0\xaf", 2)).valid);
        QString unpaired;
        unpaired.append(QChar(0xd800));
        QVERIFY(!validEditorText(unpaired, 1024));
    }

    void allPinnedLocalesLoadWithEnglishFallback() {
        LocalizationManager localization;
        QVERIFY(localization.initialize(QStringLiteral("en_US")));
        QCOMPARE(localization.availableLocales().size(), 64);
        QCOMPARE(localization.currentLocale(), QStringLiteral("en_US"));
        QCOMPARE(localization.text("synapse.knowledge.action.save"), QStringLiteral("Save"));
        for (const QString &locale : localization.availableLocales()) {
            QVERIFY2(localization.setLocale(locale), qPrintable(locale));
            QCOMPARE(localization.currentLocale(), locale);
            QCOMPARE(localization.text("synapse.knowledge.action.save"), QStringLiteral("Save"));
        }
        QVERIFY(localization.setLocale(QStringLiteral("unknown_LOCALE")));
        QCOMPARE(localization.currentLocale(), QStringLiteral("en_US"));
        QCOMPARE(localization.text("synapse.knowledge.window.title"),
                 QStringLiteral("Synapse Knowledge"));
    }

    void immediateWidgetSaveFlushesPendingText() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editorProvider = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        qputenv("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        qputenv("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        const QString source = vault + QStringLiteral("/Home.md");
        QVERIFY(writeFile(source, QByteArray("# Home\n")));

        LocalizationManager localization;
        QVERIFY(localization.initialize(QStringLiteral("en_US")));
        KnowledgeSession session(knowledge, editorProvider);
        KnowledgeWindow window(&session, &localization);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        QSignalSpy refreshed(&session, &KnowledgeSession::indexRefreshed);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        auto *editor = window.findChild<QPlainTextEdit *>(QStringLiteral("sourceEditor"));
        auto *save = window.findChild<QAction *>(QStringLiteral("saveAction"));
        QVERIFY(editor);
        QVERIFY(save);
        editor->setPlainText(QStringLiteral("# Saved immediately\n"));
        QVERIFY(save->isEnabled());
        save->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(readFile(source), QByteArray("# Saved immediately\n"), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!refreshed.isEmpty(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!session.busy(), 15000);
        QVERIFY(!session.dirty());
        QVERIFY(!session.conflicted());
    }

    void losslessEditUndoRedoSaveAndConflict() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        QVERIFY2(QFileInfo(knowledge).isExecutable(), "Knowledge test provider unavailable");
        QVERIFY2(QFileInfo(editor).isExecutable(), "Editor test provider unavailable");
        QVERIFY2(QFileInfo(doc).isExecutable(), "Doc test provider unavailable");

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        qputenv("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        qputenv("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        qputenv("HOME", temporary.path().toUtf8());

        const QString home = vault + QStringLiteral("/Home.md");
        const QString other = vault + QStringLiteral("/Other.md");
        const QString crlf = vault + QStringLiteral("/CRLF.md");
        const QString hostile = vault + QStringLiteral("/semi;touch OWNED.md");
        QVERIFY(writeFile(home, QByteArray("# Knowledge Home\n\n[[Other]]\n")));
        QVERIFY(writeFile(other, QByteArray("# Other\n\n[[Home]]\n")));
        QVERIFY(writeFile(crlf, QByteArray(
            "\xef\xbb\xbf# CRLF\r\nLine \xf0\x9f\x98\x80\r\n")));
        QVERIFY(writeFile(hostile, QByteArray("# Hostile name\n")));

        KnowledgeSession session(knowledge, editor);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 15000);
        QVERIFY(initial.first().first().toBool());
        QCOMPARE(session.notes()->rowCount(), 4);
        QCOMPARE(session.currentNoteId(), QStringLiteral("Home.md"));
        QCOMPARE(session.displayText(), QStringLiteral("# Knowledge Home\n\n[[Other]]\n"));
        QVERIFY(!session.dirty());

        QSignalSpy operation(&session, &KnowledgeSession::operationFinished);
        QString edited = session.displayText();
        edited.replace(QStringLiteral("Knowledge Home"), QStringLiteral("Knowledge Hub"));
        session.stageDisplayText(edited);
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(session.dirty());
        QVERIFY(session.canUndo());
        QCOMPARE(readFile(home), QByteArray("# Knowledge Home\n\n[[Other]]\n"));

        operation.clear();
        session.undo();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(!session.dirty());
        QVERIFY(session.canRedo());
        QCOMPARE(session.displayText(), QStringLiteral("# Knowledge Home\n\n[[Other]]\n"));

        operation.clear();
        session.redo();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(session.dirty());
        QCOMPARE(session.displayText(), edited);

        QSignalSpy refreshed(&session, &KnowledgeSession::indexRefreshed);
        operation.clear();
        session.save();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 15000);
        QVERIFY(lastSuccess(operation));
        QCOMPARE(readFile(home), edited.toUtf8());
        QTRY_VERIFY_WITH_TIMEOUT(!refreshed.isEmpty(), 15000);
        QCOMPARE(refreshed.last().at(0).toInt(), 1);
        QCOMPARE(refreshed.last().at(1).toInt(), 3);
        QTRY_VERIFY_WITH_TIMEOUT(!session.busy(), 15000);
        QVERIFY(!session.dirty());

        operation.clear();
        QVERIFY(session.openNote(QStringLiteral("CRLF.md")));
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QCOMPARE(session.displayText(), QStringLiteral("# CRLF\nLine 😀\n"));
        QString crlfEdited = session.displayText();
        crlfEdited.replace(QStringLiteral("Line 😀"), QStringLiteral("Changed 🚀"));
        operation.clear();
        session.stageDisplayText(crlfEdited);
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        operation.clear();
        session.save();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 15000);
        QVERIFY(lastSuccess(operation));
        QCOMPARE(readFile(crlf), QByteArray(
            "\xef\xbb\xbf# CRLF\r\nChanged \xf0\x9f\x9a\x80\r\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!session.busy(), 15000);

        operation.clear();
        QString pending = session.displayText();
        pending.replace(QStringLiteral("Changed"), QStringLiteral("Pending"));
        session.stageDisplayText(pending);
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(session.dirty());
        const QByteArray external("# External\r\nAuthority\r\n");
        QVERIFY(writeFile(crlf, external));
        QTRY_VERIFY_WITH_TIMEOUT(session.conflicted(), 6000);
        session.save();
        QTest::qWait(150);
        QCOMPARE(readFile(crlf), external);

        operation.clear();
        session.reload();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 15000);
        QVERIFY(lastSuccess(operation));
        QCOMPARE(session.displayText(), QStringLiteral("# External\nAuthority\n"));
        QVERIFY(!session.conflicted());
        QVERIFY(!session.dirty());

        operation.clear();
        QVERIFY(session.openNote(QStringLiteral("semi;touch OWNED.md")));
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 8000);
        QVERIFY(lastSuccess(operation));
        QVERIFY(!QFileInfo::exists(temporary.path() + QStringLiteral("/OWNED")));
        QVERIFY(!QFileInfo::exists(vault + QStringLiteral("/OWNED")));
    }

    void incompatibleKnowledgeSchemaFailsClosed() {
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(writeFile(vault + QStringLiteral("/Home.md"), QByteArray("# Home\n")));
        const QString fake = temporary.path() + QStringLiteral("/fake-knowledge");
        QVERIFY(writeFile(fake, QByteArray(
            "#!/bin/sh\nprintf '%s\\n' '{\"schema\":\"synapse.knowledge.notes/v2\"}'\n")));
        QVERIFY(QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner
            | QFileDevice::ExeOwner));
        KnowledgeSession session(fake, editor);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault);
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 5000);
        QVERIFY(!initial.first().first().toBool());
        QCOMPARE(session.notes()->rowCount(), 0);
        QCOMPARE(readFile(vault + QStringLiteral("/Home.md")), QByteArray("# Home\n"));
    }

    void malformedPostWriteReceiptForcesConflict() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        qputenv("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        qputenv("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        qputenv("SYNAPSE_TEST_REAL_EDITOR", editor.toUtf8());
        const QString source = vault + QStringLiteral("/Home.md");
        QVERIFY(writeFile(source, QByteArray("# Home\n")));

        const QString fake = temporary.path() + QStringLiteral("/post-write-editor");
        const QByteArray script =
            "#!/bin/sh\n"
            "write=0\n"
            "for argument in \"$@\"; do [ \"$argument\" = --write ] && write=1; done\n"
            "if [ \"$1\" = apply ] && [ $write = 1 ]; then\n"
            "  \"$SYNAPSE_TEST_REAL_EDITOR\" \"$@\" >/dev/null || exit $?\n"
            "  printf '%s\\n' '{\"schema\":\"synapse.editor.result/v2\"}'\n"
            "else\n"
            "  exec \"$SYNAPSE_TEST_REAL_EDITOR\" \"$@\"\n"
            "fi\n";
        QVERIFY(writeFile(fake, script));
        QVERIFY(QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner
            | QFileDevice::ExeOwner));

        KnowledgeSession session(knowledge, fake);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QSignalSpy operation(&session, &KnowledgeSession::operationFinished);
        session.stageDisplayText(QStringLiteral("# Changed\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 5000);
        QVERIFY(lastSuccess(operation));
        operation.clear();
        session.save();
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 10000);
        QVERIFY(!lastSuccess(operation));
        QVERIFY(session.conflicted());
        QCOMPARE(readFile(source), QByteArray("# Changed\n"));
        QVERIFY(!session.canSave());
    }

    void incompatibleEditorResultCannotWrite() {
        const QString knowledge = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_BACKEND");
        const QString editor = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_EDITOR");
        const QString doc = qEnvironmentVariable("SYNAPSE_KNOWLEDGE_TEST_DOC");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString vault = temporary.path() + QStringLiteral("/vault");
        const QString cache = temporary.path() + QStringLiteral("/cache");
        QVERIFY(QDir().mkpath(vault));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QFile::setPermissions(vault, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(cache, QFileDevice::ReadOwner
            | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        qputenv("SYNAPSE_KNOWLEDGE_DOC", doc.toUtf8());
        qputenv("SYNAPSE_KNOWLEDGE_CACHE_HOME", cache.toUtf8());
        const QString source = vault + QStringLiteral("/Home.md");
        const QByteArray original("# Home\n");
        QVERIFY(writeFile(source, original));

        const QString fake = temporary.path() + QStringLiteral("/fake-editor");
        QByteArray script = "#!/bin/sh\nif [ \"$1\" = apply ]; then\n"
            " printf '%s\\n' '{\"schema\":\"synapse.editor.result/v2\"}'\n"
            "else\n exec \"$SYNAPSE_TEST_REAL_EDITOR\" \"$@\"\nfi\n";
        QVERIFY(writeFile(fake, script));
        QVERIFY(QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner
            | QFileDevice::ExeOwner));
        qputenv("SYNAPSE_TEST_REAL_EDITOR", editor.toUtf8());

        KnowledgeSession session(knowledge, fake);
        QSignalSpy initial(&session, &KnowledgeSession::initialLoadFinished);
        session.openVault(vault, QStringLiteral("Home.md"));
        QTRY_COMPARE_WITH_TIMEOUT(initial.size(), 1, 10000);
        QVERIFY(initial.first().first().toBool());
        QSignalSpy operation(&session, &KnowledgeSession::operationFinished);
        session.stageDisplayText(QStringLiteral("# Changed\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!operation.isEmpty(), 5000);
        QVERIFY(!lastSuccess(operation));
        QCOMPARE(readFile(source), original);
        QVERIFY(!session.dirty());
    }
};

QTEST_MAIN(GuiSessionTest)
#include "test_gui_session.moc"
