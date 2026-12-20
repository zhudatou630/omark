#include "sourcefile.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class FileTests : public QObject {
    Q_OBJECT
    QTemporaryDir dir;

    QString write(const QString &name, const QByteArray &data) {
        const QString path = dir.filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(data) != data.size())
            qFatal("cannot write fixture");
        return path;
    }
    static QByteArray read(const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    SourceFile load(const QString &name, const QByteArray &data) {
        const QString path = write(name, data);
        return {path, read(path)};
    }

private slots:
    void textStripsOneBomAndNormalizes() {
        const SourceFile file{"/x.md", "\xEF\xBB\xBF\xEF\xBB\xBF" "a\r\nb\rc\nd"};
        QCOMPARE(file.text(), QString(QChar::ByteOrderMark) + "a\nb\nc\nd");
    }

    void savePreservesBomAndCrlf() {
        SourceFile file = load("crlf.md", "\xEF\xBB\xBF" "a\r\nb\r\n");
        QCOMPARE(file.save("a\nB\nc\n"), QString());
        QCOMPARE(read(file.path), QByteArray("\xEF\xBB\xBF" "a\r\nB\r\nc\r\n"));
        QCOMPARE(file.bytes, read(file.path));
    }

    void savePreservesCr() {
        SourceFile file = load("cr.md", "a\rb");
        QCOMPARE(file.save("a\nb\nc"), QString());
        QCOMPARE(read(file.path), QByteArray("a\rb\rc"));
    }

    void savePreservesMixedEndingsAroundEdit() {
        SourceFile file = load("mixed.md", "a\r\nb\nc\r\nd\re\r\n");
        QCOMPARE(file.save("a\nb\nX\nY\nd\ne\n"), QString());
        QCOMPARE(read(file.path), QByteArray("a\r\nb\nX\r\nY\r\nd\re\r\n"));
    }

    void mixedEndingsKeepBlankAndShiftedLines() {
        auto file = load("blank.md", "a\rb\nc\n");
        QCOMPARE(file.save("a\n\nc\n"), QString());
        QCOMPARE(file.text(), "a\n\nc\n");
        file = load("shift.md", "a\r\nb\nc\r\nd\r\n");
        QCOMPARE(file.save("a\nnew\nb\nC\nd\n"), QString());
        QCOMPARE(read(file.path), "a\r\nnew\r\nb\nC\r\nd\r\n");
    }

    void preserveUnrelatedCharactersAndPermissions() {
        auto file = load("space.md", "a\xc2\xa0" "b" "\xe2\x80\xa8" "c\r\nnext\nend");
        const auto link = dir.filePath("alias.md");
        QVERIFY(QFile::link(file.path, link));
        QVERIFY(QFile::setPermissions(file.path, QFile::ReadOwner | QFile::WriteOwner));
        const auto permissions = QFileInfo(file.path).permissions();
        const auto expected = QByteArray(file.bytes).replace("next", "第二行");
        file.path = link;
        QCOMPARE(file.save(file.text().replace("next", "第二行")), QString());
        QVERIFY(QFileInfo(link).isSymLink());
        QCOMPARE(QFileInfo(link).permissions(), permissions);
        QCOMPARE(read(link), expected);
    }

    void unchangedSaveIsByteIdentical() {
        const QByteArray data = "\xEF\xBB\xBF" "x\r\ny\nz\r";
        SourceFile file = load("same.md", data);
        QCOMPARE(file.save(file.text()), QString());
        QCOMPARE(read(file.path), data);
    }

    void externalChangeIsNotOverwritten() {
        SourceFile file = load("ext.md", "old\n");
        write("ext.md", "theirs\n");
        QVERIFY(!file.save("mine\n").isEmpty());
        QCOMPARE(read(file.path), QByteArray("theirs\n"));
        QFile::remove(file.path);
        QVERIFY(!file.save("mine\n").isEmpty());
        QVERIFY(!QFile::exists(file.path));
    }

    void deletedEmptyFileIsAConflict() {
        auto file = load("empty.md", {});
        QVERIFY(QFile::remove(file.path));
        QVERIFY(!file.save("draft").isEmpty());
        QVERIFY(!QFile::exists(file.path));
        QCOMPARE(file.save("draft", file.path), QString());
        QCOMPARE(read(file.path), "draft");
    }

    void invalidUtf8IsRefused() {
        SourceFile file = load("latin1.md", "caf\xE9\n");
        QVERIFY(!file.save("cafe\n").isEmpty());
        QCOMPARE(read(file.path), QByteArray("caf\xE9\n"));
    }

    void largeFileLimits() {
        const auto line = QByteArray(1022, 'x') + "\r\n";
        const auto original = line.repeated(SourceFile::maxBytes / line.size());
        auto file = load("large.txt", original);
        auto text = file.text();
        text[0] = 'y';
        QCOMPARE(file.save(text), QString());
        QCOMPARE(read(file.path), "y" + original.mid(1));
        QVERIFY(!file.save(text + "z").isEmpty());
        QCOMPARE(read(file.path), file.bytes);
        const auto lines = QString("12345678901234\r\n").repeated(149999);
        QVERIFY(SourceFile::sizeError(lines.size(), lines).isEmpty());
        QVERIFY(!SourceFile::sizeError(lines.size() + 1, lines + "\n").isEmpty());
        const auto longLine = QString(65536, 'x');
        QVERIFY(SourceFile::sizeError(lines.size() + longLine.size(), lines + longLine).isEmpty());
        QVERIFY(!SourceFile::sizeError(lines.size() + longLine.size() + 1, lines + longLine + "x").isEmpty());
    }

    void saveAsCreatesNewFile() {
        SourceFile file = load("src.md", "a\r\n");
        const QString original = file.path, target = dir.filePath("new.md");
        QCOMPARE(file.save("a\nb\n", target), QString());
        QCOMPARE(file.path, target);
        QCOMPARE(read(target), QByteArray("a\r\nb\r\n"));
        QCOMPARE(read(original), QByteArray("a\r\n"));
        QCOMPARE(QFileInfo(target).permissions(), QFileInfo(original).permissions());
        QCOMPARE(QDir(dir.path()).entryList({".omark-*"}, QDir::Hidden | QDir::Files), QStringList());
    }

    void saveAsRefusesExistingFile() {
        SourceFile file = load("a.md", "a\n");
        const QString target = write("taken.md", "keep\n");
        QVERIFY(!file.save("a\n", target).isEmpty());
        QCOMPARE(read(target), QByteArray("keep\n"));
        QCOMPARE(file.path, dir.filePath("a.md"));
    }

    void saveAsMissingDirectoryFails() {
        SourceFile file = load("b.md", "b\n");
        QVERIFY(!file.save("b\n", dir.filePath("nope/b.md")).isEmpty());
        QCOMPARE(file.path, dir.filePath("b.md"));
    }

    void saveAsOwnPathIsPlainSave() {
        SourceFile file = load("own.md", "a\n");
        QCOMPARE(file.save("b\n", file.path), QString());
        QCOMPARE(read(file.path), QByteArray("b\n"));
    }
};

QTEST_GUILESS_MAIN(FileTests)
#include "file_tests.moc"
