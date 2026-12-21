#include "backend.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QtTest>
#include <cstdio>

class FakePicker : public FilePicker {
public:
    void openFile(const QString & = {}) override {}
};

class WatchTests : public QObject {
    Q_OBJECT
    QTemporaryDir dir;
    QQmlEngine engine;

    static void put(const QString &path, const QByteArray &data) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(data) != data.size())
            qFatal("cannot write fixture");
    }
    // What editors do for an atomic save: write a sibling, rename it over the file.
    static void replace(const QString &path, const QByteArray &data) {
        put(path + ".tmp", data);
        if (std::rename(QFile::encodeName(path + ".tmp"), QFile::encodeName(path)))
            qFatal("cannot rename fixture");
    }
    static QByteArray read(const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    QString open(Backend &backend, const QString &name, const QByteArray &data) {
        const auto path = dir.filePath(name);
        put(path, data);
        QSignalSpy loaded(&backend, &Backend::loaded);
        backend.openPath(path);
        if (!loaded.wait()) qFatal("not loaded");
        return path;
    }
    // A source editor attached to the backend, as Main.qml does.
    QTextDocument *edit(Backend &backend) {
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit {}", {});
        auto *item = component.create();
        item->setParent(&backend);
        auto *target = item->property("textDocument").value<QQuickTextDocument *>();
        if (!backend.attachEditor(target, {})) qFatal("not attached");
        return target->textDocument();
    }

private slots:
    void changeBeforeWatchIsCaught() {
        FakePicker picker;
        Backend backend(picker);
        const auto path = dir.filePath("opening.md");
        connect(&backend, &Backend::aboutToReplace, this, [&] { replace(path, "newer"); });
        open(backend, "opening.md", "old");
        QTRY_COMPARE(backend.source(), "newer");
    }

    void unchangedCrlfSkipsPreview() {
        FakePicker picker;
        Backend backend(picker);
        open(backend, "crlf.md", "\xEF\xBB\xBF" "one\r\ntwo\r\n");
        edit(backend);
        QVERIFY(!backend.modified());
        QSignalSpy ready(&backend, &Backend::previewReady);
        backend.preparePreview();
        QCOMPARE(ready.count(), 1);
        QCOMPARE(ready.first().first().toBool(), false);
    }

    void attachEditorRejectsParagraphSeparator() {
        FakePicker picker;
        Backend backend(picker);
        const QByteArray bytes = "before\xE2\x80\xA9" "after\n"; // UTF-8 U+2029
        const auto path = open(backend, "ps.md", bytes);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit {}", {});
        QScopedPointer<QObject> item(component.create());
        auto *target = item->property("textDocument").value<QQuickTextDocument *>();
        QSignalSpy failed(&backend, &Backend::failed);
        QVERIFY(!backend.attachEditor(target, {}));
        QCOMPARE(failed.count(), 1);
        QCOMPARE(read(path), bytes);
    }

    void undoRestoresLargeMarkdownMode() {
        FakePicker picker;
        Backend backend(picker);
        const auto line = QByteArray(1023, 'a') + "\n";
        const auto bytes = line.repeated(2049);
        const auto path = open(backend, "large.md", bytes);
        auto *doc = edit(backend);
        QTextCursor cursor(doc);
        cursor.select(QTextCursor::Document);
        cursor.insertText("# small");
        backend.preparePreview();
        QTRY_VERIFY(!backend.busy());
        QVERIFY(backend.markdown());
        doc->undo();
        QVERIFY(!backend.modified());
        backend.preparePreview();
        QVERIFY(backend.largeMarkdown());
        QCOMPARE(backend.source().toUtf8(), bytes);
        replace(path, QByteArray(SourceFile::normalBytes + 1, 'a'));
        QTRY_VERIFY(!backend.diskNotice().isEmpty());
        QCOMPARE(backend.source().toUtf8(), bytes);
        replace(path, "# small again");
        QTRY_VERIFY(backend.markdown());
        QVERIFY(backend.diskNotice().isEmpty());
    }

    void cleanFileReloads() {
        FakePicker picker;
        Backend backend(picker);
        QSignalSpy replaced(&backend, &Backend::aboutToReplace);
        const auto path = open(backend, "clean.md", "one\n");
        QCOMPARE(backend.property("path").toString(), path);
        QCOMPARE(replaced.count(), 1);
        QSignalSpy loaded(&backend, &Backend::loaded);
        QSignalSpy before(&backend, &Backend::aboutToReload);
        QSignalSpy reloaded(&backend, &Backend::reloaded);
        connect(&backend, &Backend::reloaded, this, [&] { QCOMPARE(before.count(), reloaded.count()); });
        edit(backend);
        put(path, "two\n");
        QTRY_COMPARE(reloaded.count(), 1);
        QCOMPARE(backend.source(), QString("two\n"));
        QCOMPARE(backend.editorText(), QString("two\n"));
        // Twice: the watch must follow the new inode after a rename.
        replace(path, "three\n");
        QTRY_COMPARE(backend.source(), QString("three\n"));
        replace(path, "four\n");
        QTRY_COMPARE(backend.source(), QString("four\n"));
        QCOMPARE(reloaded.count(), 3);
        QCOMPARE(loaded.count(), 0);
        QCOMPARE(replaced.count(), 1);
        QVERIFY(backend.diskNotice().isEmpty());
    }

    void draftIsKeptAndSaveRefused() {
        FakePicker picker;
        Backend backend(picker);
        const auto path = open(backend, "dirty.md", "one\n");
        auto *doc = edit(backend);
        QTextCursor(doc).insertText("mine ");
        QVERIFY(backend.modified());
        QSignalSpy reloaded(&backend, &Backend::reloaded);
        QSignalSpy failed(&backend, &Backend::failed);
        put(path, "theirs\n");
        QTRY_VERIFY(!backend.diskNotice().isEmpty());
        QCOMPARE(backend.editorText(), QString("mine one\n"));
        backend.save(false);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(read(path), QByteArray("theirs\n"));
        QCOMPARE(reloaded.count(), 0);
        // Undo back to the opened text: nothing is lost by loading the disk version now.
        doc->undo();
        QVERIFY(!backend.modified());
        QTRY_COMPARE(reloaded.count(), 1);
        QCOMPARE(backend.source(), QString("theirs\n"));
        QVERIFY(backend.diskNotice().isEmpty());
    }

    void ownSaveIsNoChange() {
        FakePicker picker;
        Backend backend(picker);
        const auto path = open(backend, "own.md", "one\n");
        QTextCursor(edit(backend)).insertText("mine ");
        QSignalSpy reloaded(&backend, &Backend::reloaded);
        QSignalSpy saved(&backend, &Backend::saved);
        backend.save(false);
        QCOMPARE(saved.count(), 1);
        QTest::qWait(700);
        QCOMPARE(reloaded.count(), 0);
        QVERIFY(backend.diskNotice().isEmpty());
        QCOMPARE(read(path), QByteArray("mine one\n"));
        // Still watched after our own rename.
        put(path, "theirs\n");
        QTRY_COMPARE(reloaded.count(), 1);
    }

    void deletionKeepsText() {
        FakePicker picker;
        Backend backend(picker);
        const auto path = open(backend, "gone.md", "one\n");
        QSignalSpy reloaded(&backend, &Backend::reloaded);
        QVERIFY(QFile::remove(path));
        QTRY_VERIFY(!backend.diskNotice().isEmpty());
        QCOMPARE(backend.editorText(), QString("one\n"));
        put(path, "one\n");
        QTRY_VERIFY(backend.diskNotice().isEmpty());
        QCOMPARE(reloaded.count(), 0);
        QVERIFY(QFile::remove(path));
        QTRY_VERIFY(!backend.diskNotice().isEmpty());
        put(path, "back\n");
        QTRY_COMPARE(reloaded.count(), 1);
        QCOMPARE(backend.source(), QString("back\n"));
        QVERIFY(backend.diskNotice().isEmpty());
    }

    void composingDefersReload() {
        FakePicker picker;
        Backend backend(picker);
        const auto path = open(backend, "ime.md", "one\n");
        QSignalSpy reloaded(&backend, &Backend::reloaded);
        backend.setComposing(true);
        put(path, "two\n");
        QTest::qWait(700);
        QCOMPARE(reloaded.count(), 0);
        backend.setComposing(false);
        QTRY_COMPARE(reloaded.count(), 1);
    }

    void openOrNewStopsOldFile() {
        FakePicker picker;
        Backend backend(picker);
        const auto first = open(backend, "first.md", "one\n");
        const auto second = dir.filePath("second.md");
        put(second, "second\n");
        QSignalSpy reloaded(&backend, &Backend::reloaded);
        QSignalSpy loaded(&backend, &Backend::loaded);
        put(first, "changed\n");
        backend.openPath(second);
        QTRY_COMPARE(loaded.count(), 1);
        put(first, "again\n");
        QTest::qWait(700);
        QCOMPARE(reloaded.count(), 0);
        QCOMPARE(backend.path(), second);
        QCOMPARE(backend.source(), QString("second\n"));
        backend.newFile();
        QVERIFY(backend.path().isEmpty());
        put(second, "changed\n");
        QTest::qWait(700);
        QCOMPARE(reloaded.count(), 0);
        QVERIFY(backend.diskNotice().isEmpty());
    }
};

QTEST_MAIN(WatchTests)
#include "watch_tests.moc"
