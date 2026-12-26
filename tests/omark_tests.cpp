#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QStyleHints>
#include <QFile>
#include <QFuture>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextTable>
#include <QThread>
#include <QtConcurrentRun>
#include <QtTest>
#include <atomic>
#include <thread>
#include <unistd.h>

#include "documents.h"
#include "library.h"
#include "theme.h"
#include "translator.h"

namespace {

class TestPicker : public FilePicker {
public:
    QString folder;
    void openFile(const QString &dir) override { folder = dir; emit openSelected(url); }
    void chooseFolder() override { emit folderSelected(folder); }
    void saveFile(const QString &) override { emit saveSelected(url); }
    QUrl url;
};

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// The window shows one DocumentPage at a time; each has its own backend and items.
QQuickItem *current(QQuickWindow *window) { return window->property("current").value<QQuickItem *>(); }
Backend *backendOf(QQuickWindow *window) { return current(window)->property("backend").value<Backend *>(); }
int tabCount(QQuickWindow *window) { return window->property("count").toInt(); }
QQuickItem *find(QQuickWindow *window, const QString &name) { return item(current(window), name); }
// Every page is a child of the window, so look in the current one first.
QObject *popup(QQuickWindow *window, const QString &name) {
    auto *found = current(window)->findChild<QObject *>(name);
    return found ? found : window->findChild<QObject *>(name);
}

void clickItem(QQuickWindow *window, QQuickItem *target, Qt::MouseButton button = Qt::LeftButton) {
    QVERIFY(target);
    QTest::mouseClick(window, button, Qt::NoModifier, target->mapToScene(target->boundingRect().center()).toPoint());
}

// The main window over a temp language, theme and library, so a test never
// depends on the desktop's.
struct Session {
    QTemporaryDir dir;
    Translator translator{dir.path() + "/language"};
    Theme theme{dir.path()};
    TestPicker picker;
    Library library{dir.filePath("library.json")};
    QStringList warnings;
    QQmlApplicationEngine engine;
    Documents documents{engine, [this] { return &picker; }};
    QQuickWindow *window = nullptr;

    Session() {
        QCoreApplication::installTranslator(&translator);
        QObject::connect(&engine, &QQmlEngine::warnings, &engine, [this](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("documents", &documents);
        engine.rootContext()->setContextProperty("library", &library);
        engine.load(QUrl("qrc:/Main.qml"));
    }
    ~Session() { QCoreApplication::removeTranslator(&translator); }
    bool show() {
        if (engine.rootObjects().isEmpty())
            return false;
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        if (!window || !QTest::qWaitForWindowExposed(window))
            return false;
        window->requestActivate();
        return QTest::qWaitForWindowActive(window);
    }
};

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class OmarkTests : public QObject {
    Q_OBJECT

    static void checkScrolling(QQuickWindow *window, QQuickItem *page, bool editing = false) {
        auto y = [page] { return page->property("contentY").toReal(); };
        auto wheel = [window](int angle, int pixels, Qt::ScrollPhase phase = Qt::NoScrollPhase) {
            QPointF pos(300, 225);
            const auto source = phase == Qt::NoScrollPhase ? Qt::MouseEventNotSynthesized : Qt::MouseEventSynthesizedBySystem;
            QWheelEvent event(pos, window->mapToGlobal(pos), {0, pixels}, {0, angle}, Qt::NoButton,
                              Qt::NoModifier, phase, false, source);
            event.setTimestamp(QDateTime::currentMSecsSinceEpoch());
            QCoreApplication::sendEvent(window, &event);
        };
        const int step = QGuiApplication::styleHints()->wheelScrollLines() * 32;
        QElapsedTimer latency;
        latency.start();
        wheel(-120, -10);
        QVERIFY(y() > 0 && y() < step);
        qInfo() << "Wheel to first content offset (us)" << latency.nsecsElapsed() / 1000;
        wheel(-120, -10);
        wheel(-120, -10);
        QTRY_COMPARE_WITH_TIMEOUT(y(), 3 * step, 1000);
        wheel(-120, -10);
        const auto turn = y();
        wheel(120, 10);
        QVERIFY(y() < turn);
        auto padStep = [page](Qt::ScrollPhase phase, qreal dy, double now) {
            QMetaObject::invokeMethod(page, "padStep", Q_ARG(int, int(phase)), Q_ARG(qreal, dy), Q_ARG(double, now));
        };
        wheel(0, 0, Qt::ScrollBegin);
        const auto start = y();
        wheel(-180, -15, Qt::ScrollUpdate);
        QCOMPARE(y(), start + 15);
        wheel(60, 5, Qt::ScrollUpdate);
        QCOMPARE(y(), start + 10);
        wheel(0, 0, Qt::ScrollEnd);
        QMetaObject::invokeMethod(page, "stopGlide");

        // Subpixel Wayland deltas (including error-diffused pixelDelta jumps like (1, 3))
        // sum to the exact angleDelta / 12 displacement without double-counting.
        const auto subStart = y();
        wheel(0, 0, Qt::ScrollBegin);
        wheel(-3, 0, Qt::ScrollUpdate);
        wheel(-3, -1, Qt::ScrollUpdate);
        wheel(-3, 0, Qt::ScrollUpdate);
        wheel(-3, 0, Qt::ScrollUpdate);
        wheel(0, 0, Qt::ScrollEnd);
        QMetaObject::invokeMethod(page, "stopGlide");
        QVERIFY(qAbs(y() - (subStart + 1.0)) < 0.01);

        // Non-Wayland backends use native pixelDelta (e.g. Cocoa 1:2 ratio).
        const bool wasWayland = page->property("waylandScroll").toBool();
        page->setProperty("waylandScroll", false);
        qreal cocoaDelta = 0;
        QMetaObject::invokeMethod(page, "gestureDelta", Q_RETURN_ARG(qreal, cocoaDelta), Q_ARG(qreal, 1.0), Q_ARG(qreal, 2.0));
        page->setProperty("waylandScroll", wasWayland);
        QCOMPARE(cocoaDelta, 1.0);

        // Deterministic momentum coasting, click-to-stop (read mode), and gesture cancellation.
        padStep(Qt::ScrollBegin, 0, 1000);
        padStep(Qt::ScrollUpdate, -24, 1000);
        padStep(Qt::ScrollUpdate, -24, 1016);
        padStep(Qt::ScrollUpdate, -24, 1032);
        const auto atRelease = y();
        padStep(Qt::ScrollEnd, 0, 1040);
        QTRY_VERIFY_WITH_TIMEOUT(y() > atRelease + 40.0, 500);
        if (!editing) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(300, 225));
        } else {
            wheel(-12, -1, Qt::ScrollUpdate);
        }
        const auto stopped = y();
        QTest::qWait(60);
        QCOMPARE(y(), stopped);
        if (editing)
            wheel(0, 0, Qt::ScrollEnd);

        // Pause (>80 ms) followed by a tiny nudge must NOT revive old high velocity.
        padStep(Qt::ScrollBegin, 0, 2000);
        padStep(Qt::ScrollUpdate, -24, 2000);
        padStep(Qt::ScrollUpdate, -24, 2016);
        padStep(Qt::ScrollUpdate, -1, 2316);
        const auto afterNudge = y();
        padStep(Qt::ScrollEnd, 0, 2326);
        QTest::qWait(60);
        QCOMPARE(y(), afterNudge);

        // Backward clock jump does not trigger spurious coasting.
        padStep(Qt::ScrollBegin, 0, 3000);
        padStep(Qt::ScrollUpdate, -24, 3000);
        padStep(Qt::ScrollUpdate, -24, 3016);
        padStep(Qt::ScrollUpdate, -2, 2990);
        const auto afterClockJump = y();
        padStep(Qt::ScrollEnd, 0, 2995);
        QTest::qWait(60);
        QCOMPARE(y(), afterClockJump);

        // Reversed delta on ScrollEnd cancels forward momentum.
        padStep(Qt::ScrollBegin, 0, 4000);
        padStep(Qt::ScrollUpdate, -24, 4000);
        padStep(Qt::ScrollUpdate, -24, 4016);
        const auto beforeRevEnd = y();
        padStep(Qt::ScrollEnd, 5, 4024);
        QTest::qWait(60);
        QCOMPARE(y(), beforeRevEnd - 5.0);

        // Native ScrollMomentum suppresses custom coasting on ScrollEnd.
        padStep(Qt::ScrollBegin, 0, 5000);
        padStep(Qt::ScrollUpdate, -24, 5000);
        padStep(Qt::ScrollUpdate, -24, 5016);
        padStep(Qt::ScrollMomentum, -10, 5032);
        const auto afterMomentum = y();
        padStep(Qt::ScrollEnd, 0, 5048);
        QTest::qWait(60);
        QCOMPARE(y(), afterMomentum);

        // External navigation (scrollTo / scrollBy) cancels pending gesture velocity,
        // and a late zero-delta ScrollEnd does not interrupt a newly started scrollBy glide.
        padStep(Qt::ScrollBegin, 0, 6000);
        padStep(Qt::ScrollUpdate, -24, 6000);
        padStep(Qt::ScrollUpdate, -24, 6016);
        QMetaObject::invokeMethod(page, "scrollTo", Q_ARG(qreal, 0.0));
        padStep(Qt::ScrollEnd, 0, 6024);
        QTest::qWait(60);
        QCOMPARE(y(), 0.0);

        padStep(Qt::ScrollBegin, 0, 6500);
        padStep(Qt::ScrollUpdate, -24, 6500);
        padStep(Qt::ScrollUpdate, -24, 6516);
        const auto beforeKeyGlide = y();
        QMetaObject::invokeMethod(page, "scrollBy", Q_ARG(qreal, 60.0));
        padStep(Qt::ScrollEnd, 0, 6524);
        QTRY_COMPARE_WITH_TIMEOUT(y(), beforeKeyGlide + 60.0, 1000);

        // Coasting near the top and bottom bounds stops cleanly at the bound.
        page->setProperty("contentY", 80.0);
        padStep(Qt::ScrollBegin, 0, 7000);
        padStep(Qt::ScrollUpdate, 24, 7000);
        padStep(Qt::ScrollUpdate, 24, 7016);
        padStep(Qt::ScrollEnd, 0, 7024);
        QTRY_VERIFY_WITH_TIMEOUT(y() == 0.0 && !page->property("scrolling").toBool(), 500);
        // Releasing while already at the top bound does not start an empty coast animation.
        padStep(Qt::ScrollBegin, 0, 7500);
        padStep(Qt::ScrollUpdate, 24, 7500);
        padStep(Qt::ScrollUpdate, 24, 7516);
        padStep(Qt::ScrollEnd, 0, 7524);
        QVERIFY(y() == 0.0 && !page->property("scrolling").toBool());
        const qreal maxY = page->property("contentHeight").toReal() - page->height();
        page->setProperty("contentY", maxY - 80.0);
        padStep(Qt::ScrollBegin, 0, 8000);
        padStep(Qt::ScrollUpdate, -24, 8000);
        padStep(Qt::ScrollUpdate, -24, 8016);
        padStep(Qt::ScrollEnd, 0, 8024);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(y() - maxY) < 0.5 && !page->property("scrolling").toBool(), 500);
        if (editing) {
            wheel(-120, -10);
            QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
            QTest::keyClick(window, Qt::Key_Home, Qt::ControlModifier);
            QTest::qWait(80);
            QCOMPARE(y(), 0);
        } else {
            QTest::keyClick(window, Qt::Key_Home);
        }
        wheel(120, 10);
        QCOMPARE(y(), 0);
    }

    QUrl opened;
    Q_INVOKABLE void captureUrl(const QUrl &url) { opened = url; }

    void checkLinks(QQuickWindow *window, QQuickItem *body, Backend &backend) {
        auto *target = body->property("textDocument").value<QQuickTextDocument *>();
        auto *doc = target->textDocument();
        const auto href = [doc](const QString &text) { return doc->find(text).charFormat().anchorHref(); };
        QCOMPARE(href("中文路径"), "https://example.org/中文路径");
        QCOMPARE(href("，然后"), "");
        QCOMPARE(href("localhost"), "http://localhost:4321/x?a=1&b=2#ok");
        QCOMPARE(href("a_(b)"), "https://example.org/a_(b)");
        QCOMPARE(href("指定链接"), "https://example.org/a，b");
        QCOMPARE(href("www.test.org"), "http://www.test.org");
        QVERIFY(href("https://code.test").isEmpty());
        QVERIFY(href("https://block.test").isEmpty());
        QVERIFY(href("禁止").isEmpty());
        const auto second = doc->find("章节", doc->find("章节"));
        QCOMPARE(backend.headingPosition("#%E7%AB%A0%E8%8A%82-1"), second.block().position());

        QRectF rect;
        const int at = doc->find("中文路径").selectionStart();
        QVERIFY(QMetaObject::invokeMethod(body, "positionToRectangle", Q_RETURN_ARG(QRectF, rect), Q_ARG(int, at)));
        const auto point = body->mapToScene(rect.center()).toPoint();
        QTest::mouseMove(window, point);
        QTRY_COMPARE(body->property("hoveredLink").toString(), "https://example.org/中文路径");
        QDesktopServices::setUrlHandler("https", this, "captureUrl");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
        QDesktopServices::unsetUrlHandler("https");
        QCOMPARE(opened, QUrl("https://example.org/中文路径"));

        const int jump = doc->find("下一节").selectionStart() + 1;
        QVERIFY(QMetaObject::invokeMethod(body, "positionToRectangle", Q_RETURN_ARG(QRectF, rect), Q_ARG(int, jump)));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, body->mapToScene(rect.center()).toPoint());
        QVERIFY(QMetaObject::invokeMethod(body, "positionToRectangle", Q_RETURN_ARG(QRectF, rect),
                                        Q_ARG(int, second.block().position())));
        const auto top = body->mapToScene(rect.center()).y();
        QVERIFY(top > 0 && top < 100);
        QTest::keyClick(window, Qt::Key_Home);
    }

    static void checkReadingTools(QQuickWindow *window, Backend &backend, const QTemporaryDir &dir) {
        auto *body = find(window, "body");
        auto *page = find(window, "page");
        auto *doc = body->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        QImage photo(640, 180, QImage::Format_RGB32);
        photo.fill(Qt::cyan);
        QVERIFY(photo.save(dir.filePath("a b.png")));
        const auto path = dir.filePath("tools.md");
        const QByteArray text = "---\ntitle: First\n---\n# First\n\n```python\nif True:\n    print('one')\n```\n\n"
                                "![山](a%20b.png)\n\n![](a%20b.png)\n\nJupiter\n\n";
        QVERIFY(write(path, text + QByteArray("正文\n\n").repeated(50) + "## Second\n\njupiter\n"));
        backend.open(QUrl::fromLocalFile(path));
        QTRY_COMPARE(backend.name(), "tools.md");
        QTRY_COMPARE(backend.outline().size(), 2);
        auto *toggle = find(window, "frontmatter");
        auto *metadata = find(window, "metadataText");
        QVERIFY(toggle && metadata && !metadata->isVisible());
        const auto infoPoint = toggle->mapToScene(toggle->boundingRect().center()).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, infoPoint);
        QTRY_VERIFY(metadata->isVisible());
        QCOMPARE(metadata->property("text").toString(), "title: First");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, infoPoint);
        QTRY_VERIFY(!metadata->isVisible());
        QCOMPARE(backend.codeBlocks().size(), 1);
        QCOMPARE(backend.codeBlocks().first().toMap().value("language").toString(), "python");
        QTRY_VERIFY(item(body, "copyCode"));
        auto *copy = item(body, "copyCode");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, copy->mapToScene(copy->boundingRect().center()).toPoint());
        QCOMPARE(QGuiApplication::clipboard()->text(), "if True:\n    print('one')");

        QCOMPARE(doc->toPlainText().count(QChar::ObjectReplacementCharacter), 2);
        QVERIFY(!backend.preview(0).isNull());
        const int at = doc->toPlainText().indexOf(QChar::ObjectReplacementCharacter);
        QRectF rect;
        QVERIFY(QMetaObject::invokeMethod(body, "positionToRectangle", Q_RETURN_ARG(QRectF, rect), Q_ARG(int, at)));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          body->mapToScene(rect.topLeft() + QPointF(20, 25)).toPoint());
        auto *lightbox = popup(window, "lightbox");
        QTRY_VERIFY(lightbox->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!lightbox->property("visible").toBool());

        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        auto *query = find(window, "query");
        QTRY_VERIFY(query->hasActiveFocus());
        for (auto key : {Qt::Key_J, Qt::Key_U, Qt::Key_P})
            QTest::keyClick(window, key);
        QCOMPARE(body->property("selectedText").toString(), "Jup");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(body->property("selectedText").toString(), "jup");
        QTest::keyClick(window, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(body->property("selectedText").toString(), "Jup");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!query->isVisible());
        QTest::keyClick(window, Qt::Key_Home);
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        auto *outline = popup(window, "outline");
        QTRY_VERIFY(outline->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!outline->property("visible").toBool());
        QVERIFY(page->property("contentY").toReal() > 0);
    }

    static void checkLibrary(QQuickWindow *window, Library &library, TestPicker &picker, const QTemporaryDir &dir) {
        const auto first = dir.filePath("a #中文.md"), second = dir.filePath("second.md");
        QByteArray content;
        for (int i = 0; i < 1000; ++i) content += "段落 " + QByteArray::number(i) + " 读到这里。\n\n";
        QVERIFY(write(first, content));
        QVERIFY(write(second, "# Second\n"));
        library.visit(first);
        QCOMPARE(tabCount(window), 1);
        QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier);
        QTRY_VERIFY(window->activeFocusItem() && window->activeFocusItem()->objectName() == "fileFilter");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backendOf(window)->path(), first);
        QCOMPARE(tabCount(window), 1); // in the home page
        auto *root = current(window);
        Backend &backend = *backendOf(window);
        auto *page = item(root, "page");
        auto *body = item(root, "body");
        auto *doc = body->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        auto *toolbar = item(root, "toolbar");
        auto *quick = popup(window, "quickOpen");
        QVERIFY(quick && toolbar);
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QVERIFY(root->property("starred").toBool());
        QTest::mouseMove(window, QPoint(240, 240));
        QTest::keyClick(window, Qt::Key_F11);
        QTRY_VERIFY(!toolbar->isVisible());
        const auto height = page->height();
        QTest::mouseMove(window, QPoint(210, 2));
        QTRY_VERIFY(toolbar->isVisible());
        QCOMPARE(page->height(), height);
        QTest::mouseMove(window, QPoint(210, 150));
        QTRY_VERIFY(!toolbar->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(toolbar->isVisible());
        QVERIFY(page->height() < height);

        picker.folder = dir.path();
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(library.entries().first().toMap()["path"].toString(), dir.path());
        picker.folder.clear();
        picker.url = QUrl::fromLocalFile(second);
        auto show = [&] {
            QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier);
            QTRY_VERIFY(popup(window, "quickOpen")->property("opened").toBool());
            QTRY_VERIFY(window->activeFocusItem() && window->activeFocusItem()->objectName() == "fileFilter");
        };
        QVERIFY(body->flags().testFlag(QQuickItem::ItemObservesViewport));
        page->setProperty("contentY", 810);
        QTest::qWait(50);
        auto visibleText = [&] { return window->grabWindow().copy(100, 48, 480, 600); };
        const auto beforeJump = visibleText();
        page->setProperty("contentY", 25000);
        QTest::qWait(50);
        QVERIFY(visibleText() != beforeJump);
        page->setProperty("contentY", 810);
        QTRY_COMPARE(visibleText(), beforeJump);
        show();
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backendOf(window)->path(), second);
        QCOMPARE(tabCount(window), 2);
        QVERIFY(!find(window, "body")->flags().testFlag(QQuickItem::ItemObservesViewport));
        QCOMPARE(picker.folder, dir.path());
        QTRY_VERIFY(!quick->property("visible").toBool());
        // Picking a file already open switches to its tab, where it was left.
        show();
        auto *secondQuick = popup(window, "quickOpen");
        QInputMethodEvent query;
        query.setCommitString("#中文");
        QCoreApplication::sendEvent(window, &query);
        QCOMPARE(window->activeFocusItem()->property("text").toString(), "#中文");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(current(window), root);
        QCOMPARE(tabCount(window), 2);
        QTRY_VERIFY(!secondQuick->property("visible").toBool());
        QCOMPARE(page->property("contentY").toReal(), 810.0);
        const auto prefix = QByteArray("前面插入一段。\n\n").repeated(9);
        QVERIFY(write(first, prefix + content));
        QTRY_VERIFY(doc->firstBlock().text().startsWith("前面"));
        QVERIFY(page->property("contentY").toReal() > 990);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(item(root, "editor"));
        const int cursor = item(root, "editor")->property("cursorPosition").toInt();
        QVERIFY(cursor > 0);
        QVERIFY(write(first, content));
        QTRY_COMPARE(backend.source(), QString::fromUtf8(content));
        QTRY_VERIFY(item(root, "editor") && item(root, "editor")->hasActiveFocus());
        QCOMPARE(item(root, "editor")->property("cursorPosition").toInt(), cursor - QString::fromUtf8(prefix).size());
        QVERIFY(!backend.modified());
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(!root->property("editing").toBool());

        QByteArray wrapped;
        for (int i = 0; i < 250; ++i)
            wrapped += "段落 " + QByteArray::number(i) + QByteArray("足够长需要折行的中文正文内容，").repeated(5) + "\n\n";
        QVERIFY(write(first, wrapped));
        QTRY_COMPARE(backend.source(), QString::fromUtf8(wrapped));
        const auto topBlock = [&] {
            int at = -1;
            const double y = page->property("contentY").toReal() - body->y() + 36;
            QMetaObject::invokeMethod(body, "positionAt", Q_RETURN_ARG(int, at), Q_ARG(double, 1.0), Q_ARG(double, y));
            return doc->findBlock(at).blockNumber();
        };
        page->setProperty("contentY", 8100);
        const int before = topBlock();
        QVERIFY(before > 0);
        const auto oldColor = window->color();
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(window->color() != oldColor);
        QCoreApplication::processEvents();
        QCOMPARE(topBlock(), before);
        window->resize(580, 720);
        QTRY_VERIFY(body->width() < 580);
        QCOMPARE(topBlock(), before);
        QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
        QTest::qWait(50);
        QCOMPARE(topBlock(), before);
        QTest::keyClick(window, Qt::Key_0, Qt::ControlModifier);
        window->resize(940, 720);
        QTRY_VERIFY(body->width() > 700);
        QCOMPARE(topBlock(), before);
    }

    static void checkWrap(QQuickWindow *window, Backend &backend, const QTemporaryDir &dir) {
        auto *root = current(window);
        auto *page = item(root, "page");
        auto *button = item(root, "wordWrap");
        const auto path = dir.filePath("wrap.log");
        const auto line = QByteArray("some words ").repeated(80) + "xyz";
        QVERIFY(write(path, line));
        backend.openPath(path);
        QTRY_COMPARE(backend.path(), path);
        QVERIFY(button->isVisible() && button->property("checked").toBool());
        QCOMPARE(page->property("contentWidth").toReal(), page->width());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_VERIFY(page->property("contentWidth").toReal() > 5 * page->width());
        const QPointF point(300, 225);
        QWheelEvent wheel(point, window->mapToGlobal(point), {}, {0, -120}, Qt::NoButton,
                          Qt::ShiftModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &wheel);
        QVERIFY(page->property("contentX").toReal() > 0);
        // Shift + vertical phased touchpad gesture also scrolls horizontally.
        const qreal xBeforePad = page->property("contentX").toReal();
        QWheelEvent shiftPad(point, window->mapToGlobal(point), {0, -15}, {0, -180}, Qt::NoButton,
                             Qt::ShiftModifier, Qt::ScrollUpdate, false, Qt::MouseEventSynthesizedBySystem);
        QCoreApplication::sendEvent(window, &shiftPad);
        QCOMPARE(page->property("contentX").toReal(), xBeforePad + 15.0);
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(item(root, "query")->hasActiveFocus());
        for (auto key : {Qt::Key_X, Qt::Key_Y, Qt::Key_Z}) QTest::keyClick(window, key);
        QTRY_VERIFY(page->property("contentX").toReal() > 4 * page->width());
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        auto *edit = item(root, "editPage");
        auto *input = item(root, "editor");
        QVERIFY(edit && input);
        QTRY_VERIFY(edit->property("contentWidth").toReal() > 5 * edit->width());
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        QTRY_VERIFY(edit->property("contentX").toReal() > 4 * edit->width());
        QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
        QTRY_COMPARE(edit->property("contentX").toReal(), 0.0);
        QCOMPARE(input->property("cursorPosition").toInt(), line.size());
        QVERIFY(!backend.modified());
        QCOMPARE(backend.editorText().toUtf8(), line);
        QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(page->property("contentX").toReal() > 4 * page->width());
        backend.newFile();
        QVERIFY(root->property("wordWrap").toBool());
        QVERIFY(!button->isVisible());
    }

    static void checkTextFiles(QQuickWindow *window, Backend &backend, TestPicker &picker, const QTemporaryDir &dir) {
        auto *root = current(window);
        auto *page = item(root, "page");
        auto *doc = item(root, "body")->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        const auto text = dir.filePath("notes.TXT"), json = dir.filePath("settings.JSON");
        QByteArray bytes = "\xef\xbb\xbf# 标题\r\n";
        for (int i = 0; i < 1000; ++i) bytes += QByteArray::number(i) + "  **literal**\r\n";
        bytes += "- last";
        QVERIFY(write(text, bytes));
        QVERIFY(write(json, "{\"enabled\":true,\"count\":3}"));
        backend.openPath(text);
        QTRY_COMPARE(backend.path(), text);
        QCOMPARE(doc->toPlainText(), backend.editorText());
        QVERIFY(backend.outline().isEmpty());
        page->setProperty("contentY", 8100);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        auto *input = item(root, "editor");
        QVERIFY(input && input->hasActiveFocus());
        const int cursor = input->property("cursorPosition").toInt();
        QVERIFY(cursor > 0);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(!root->property("editing").toBool());
        QCOMPARE(page->property("contentY").toReal(), 8100.0);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QCOMPARE(input->property("cursorPosition").toInt(), cursor);
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Return);
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Tab);
        QTest::keyClick(window, Qt::Key_X);
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier);
        QFile saved(text);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), bytes + "\r\n    x");
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_COMPARE(doc->toPlainText(), backend.editorText());
        page->setProperty("contentY", 8100);
        backend.openPath(json);
        QTRY_COMPARE(backend.path(), json);
        QCOMPARE(doc->toPlainText(), backend.editorText());
        QVERIFY(doc->find("enabled").charFormat().hasProperty(QTextFormat::ForegroundBrush));
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        auto *source = item(root, "editor")->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        QVERIFY(!source->firstBlock().layout()->formats().isEmpty());
        picker.url = QUrl::fromLocalFile(dir.filePath("converted.md"));
        backend.save(true);
        QVERIFY(backend.markdown());
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QCOMPARE(backend.editorText(), QString("{\"enabled\":true,\"count\":3}****"));
        backend.open(QUrl::fromLocalFile(text), true);
        QTRY_COMPARE(backend.path(), text);
        QCOMPARE(page->property("contentY").toReal(), 8100.0);
    }

    static void checkEditor(QQuickWindow *window, TestPicker &picker, const QTemporaryDir &dir, const QString &path) {
        auto *tab = current(window);
        auto *backend = backendOf(window);
        auto *body = item(tab, "body");
        auto *page = item(tab, "page");
        auto *doc = body->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        QVERIFY(!item(tab, "editor"));
        QTest::keyClick(window, Qt::Key_Home);
        const auto pos = doc->find("First").selectionStart() + 2;
        QRectF at;
        QVERIFY(QMetaObject::invokeMethod(body, "positionToRectangle", Q_RETURN_ARG(QRectF, at), Q_ARG(int, pos)));
        const auto click = body->mapToScene(at.center()).toPoint();
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, click);
        QTRY_VERIFY(item(tab, "editor"));
        auto *input = item(tab, "editor");
        QTRY_VERIFY(input->hasActiveFocus());
        auto *source = input->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        QCOMPARE(input->property("cursorPosition").toInt(), source->toPlainText().indexOf("# First") + 4);
        QVERIFY(!backend->modified());
        auto *editPage = item(tab, "editPage");
        QVERIFY(editPage);
        QTest::keyClick(window, Qt::Key_Home, Qt::ControlModifier);
        QCOMPARE(backend->cursorLocation(input->property("cursorPosition").toInt()), "1:1");
        auto *editMode = item(tab, "editMode");
        QVERIFY(editMode && editMode->property("checked").toBool());
        checkScrolling(window, editPage, true);
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        QInputMethodEvent preedit("zhong", {});
        QCoreApplication::sendEvent(window, &preedit);
        QVERIFY(input->property("inputMethodComposing").toBool());
        QVERIFY(!backend->modified());
        QInputMethodEvent commit;
        commit.setCommitString("- 中文");
        QCoreApplication::sendEvent(window, &commit);
        QVERIFY(backend->modified());
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY(source->toPlainText().endsWith("- 中文\n- "));
        QTest::keyClick(window, Qt::Key_J);
        QVERIFY(!doc->toPlainText().contains("中文"));
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(doc->toPlainText().contains("中文"));
        QVERIFY(!editMode->property("checked").toBool());
        QVERIFY(backend->modified());
        QVERIFY(page->property("contentY").toReal() > 0);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(input->hasActiveFocus());
        QCOMPARE(input->property("cursorPosition").toInt(), source->characterCount() - 1);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(!source->toPlainText().endsWith("j"));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(source->toPlainText().endsWith("j"));
        // Closing a modified tab asks first; canceling keeps it.
        const int tabs = tabCount(window);
        QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
        auto *unsaved = popup(window, "unsaved");
        QTRY_VERIFY(unsaved->property("opened").toBool());
        QTRY_COMPARE(window->activeFocusItem()->objectName(), "confirmSave");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!unsaved->property("visible").toBool());
        QCOMPARE(tabCount(window), tabs);
        QVERIFY(backend->modified());
        picker.url = QUrl::fromLocalFile(dir.filePath("copy.md"));
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(backend->name(), "copy.md");
        QVERIFY(item(tab, "saveFeedback")->isVisible());
        QVERIFY(!backend->modified());
        QFile copy(picker.url.toLocalFile());
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), source->toPlainText().toUtf8());
        // Ctrl+N starts the new file in a tab of its own.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(tabCount(window), tabs + 1);
        tab = current(window);
        backend = backendOf(window);
        unsaved = popup(window, "unsaved");
        QTRY_VERIFY(tab->property("editing").toBool());
        QVERIFY(backend->editorText().isEmpty());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QCOMPARE(backend->editorText(), "****");
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(!backend->modified());
        QTest::keyClick(window, Qt::Key_A);
        QVERIFY(!window->close());
        QTRY_VERIFY(unsaved->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!unsaved->property("visible").toBool());
        QCOMPARE(backend->editorText(), "a");
        backend->open(QUrl::fromLocalFile(path));
        QTRY_VERIFY(unsaved->property("opened").toBool());
        auto *discard = unsaved->findChild<QObject *>("discard");
        QVERIFY(discard && QMetaObject::invokeMethod(discard, "click"));
        QTRY_COMPARE(backend->name(), "示例.md");
        QTRY_VERIFY(!unsaved->property("visible").toBool());
        QCOMPARE(current(window), tab);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(tab->property("editing").toBool());
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        auto *query = item(tab, "query");
        QTRY_VERIFY(query->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_H);
        QTest::keyClick(window, Qt::Key_T);
        auto *draft = item(tab, "editor");
        draft->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Home, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_A);
        query->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(draft->property("selectedText").toString(), "ht");
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(!backend->modified());
        QTest::keyClick(window, Qt::Key_Home, Qt::ControlModifier);
        QElapsedTimer latency;
        latency.start();
        for (int i = 0; i < 80; ++i) {
            QTest::keyClick(window, Qt::Key_X);
            QCoreApplication::processEvents();
        }
        qInfo() << "Key dispatch + pending events (us/key)" << latency.nsecsElapsed() / 80000;
        QVERIFY(backend->editorText().startsWith(QString(80, 'x')));
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier);
        QVERIFY(!backend->modified());
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(backend->modified());
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(!backend->modified());
        // Closing a modified tab can save it first; then the tab is gone.
        QTest::keyClick(window, Qt::Key_A);
        const QString text = backend->editorText();
        QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(unsaved->property("opened").toBool());
        auto *save = unsaved->findChild<QObject *>("confirmSave");
        QVERIFY(save && QMetaObject::invokeMethod(save, "click"));
        QTRY_COMPARE(tabCount(window), tabs);
        QFile written(path);
        QVERIFY(written.open(QIODevice::ReadOnly));
        QCOMPARE(written.readAll(), text.toUtf8());
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        tab = current(window);
        backend = backendOf(window);
        QTRY_VERIFY(tab->property("editing").toBool());
        QVERIFY(backend->editorText().isEmpty());
        QTest::keyClick(window, Qt::Key_X);
        QCOMPARE(backend->editorText(), "x");
        picker.url = QUrl::fromLocalFile(dir.filePath("new.md"));
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier);
        QTRY_COMPARE(backend->name(), "new.md");
        QVERIFY(!backend->modified());
        QVERIFY(write(picker.url.toLocalFile(), "external"));
        QTest::keyClick(window, Qt::Key_Y);
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(popup(window, "error")->property("opened").toBool());
        QTRY_VERIFY(!backend->diskNotice().isEmpty());
        QVERIFY(item(tab, "diskNotice")->height() > 0);
        QVERIFY(backend->modified());
        QCOMPARE(backend->editorText(), "xy");
    }

private slots:
    void initTestCase() {
        qputenv("QT_QUICK_CONTROLS_MATERIAL_VARIANT", "Dense");
        QQuickStyle::setStyle("Material");
    }

    void loadOnlyLocalText() {
        QTemporaryDir dir;
        TestPicker picker;
        Backend backend(picker);
        connect(&backend, &Backend::openRequested, &backend, [&backend](const QUrl &url) { backend.open(url); });
        QSignalSpy errors(&backend, &Backend::failed);
        QSignalSpy loaded(&backend, &Backend::loaded);
        const QString path = dir.filePath("a b.md");
        QVERIFY(write(path, "# 中文\r\n"));
        picker.url = QUrl::fromLocalFile(path);
        backend.choose();
        QTRY_COMPARE(loaded.count(), 1);
        QCOMPARE(backend.name(), "a b.md");
        QCOMPARE(backend.source(), "# 中文\r\n");
        backend.open(QUrl("https://example.org/a.md"));
        QCOMPARE(errors.count(), 1);
        for (const auto &data : {QByteArray("a\0b", 3), QByteArray("\xff"), QByteArray(SourceFile::maxBytes + 1, 'a')}) {
            QVERIFY(write(path, data));
            backend.choose();
            QTRY_VERIFY(!backend.busy());
        }
        backend.open(QUrl::fromLocalFile(dir.filePath("missing.md")));
        QTRY_COMPARE(errors.count(), 5);
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(backend.source(), "# 中文\r\n");
    }

    void largeMarkdownAsText() {
        QTemporaryDir dir;
        TestPicker picker;
        Backend backend(picker);
        const auto path = dir.filePath("large.md");
        const auto line = QByteArray("# ") + QByteArray(1021, 'a') + "\n";
        const auto bytes = line.repeated(SourceFile::maxBytes / line.size());
        QVERIFY(write(path, bytes));
        backend.openPath(path);
        QTRY_COMPARE(backend.path(), path);
        QVERIFY(backend.largeMarkdown());
        QVERIFY(!backend.markdown());
        QCOMPARE(backend.source().toUtf8(), bytes);
        QSignalSpy errors(&backend, &Backend::failed);
        const auto invalid = dir.filePath("long.json");
        QVERIFY(write(invalid, QByteArray(SourceFile::normalBytes + 1, 'a')));
        backend.openPath(invalid);
        QTRY_COMPARE(errors.count(), 1);
        QCOMPARE(backend.path(), path);
    }

    void followsTextSize() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.textSize(), 12);
        QVERIFY(write(dir.filePath("shell.toml"), "[font]\nbase-size = 15\n"));
        QTRY_COMPARE(theme.textSize(), 15);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void appearanceFollowsMatchingDesktopOnly() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir("theme"));
        const auto path = dir.filePath("theme/colors.toml");
        QVERIFY(write(path, "mode=dark\nbackground=#112233\nbright_blue=#4444ee\n"));
        Theme theme(dir.path());
        QCOMPARE(theme.mode(), "system");
        theme.setMode("dark");
        QCOMPARE(theme.background(), QColor("#112233"));
        theme.setMode("light");
        QVERIFY(theme.light());
        QVERIFY(theme.background().lightness() > theme.foreground().lightness());
        QVERIFY(!theme.colors().contains("bright_blue"));
        QCOMPARE(Theme(dir.path()).mode(), "light");
        QVERIFY(write(path, "mode=light\nbackground=#fefefe\naccent=#127644\n"));
        QTRY_COMPARE(theme.accent(), QColor("#127644"));
        theme.setMode("dark");
        QVERIFY(!theme.light());
        QCOMPARE(theme.background(), QColor("#0e0e10"));
        theme.setMode("system");
        QCOMPARE(theme.background(), QColor("#fefefe"));
        QCOMPARE(Theme(dir.path()).mode(), "system");
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        const auto path = dir.filePath("omarchy/language");
        Translator translator(path);
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(QDir(dir.path()).mkdir("omarchy"));
        QVERIFY(write(path, "zh-CN\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("保存"));
        QCOMPARE(translator.language(), QString("zh"));
        QVERIFY(write(path, "ar\n"));
        QTRY_COMPARE(translator.language(), QString("en"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Save"));
        QCOMPARE(QGuiApplication::layoutDirection(), Qt::LeftToRight);
    }

    void englishCatalogListsEveryString() {
        // en.json must contain exactly the source strings.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value())
                problems << "counted strings require plural support: " + it.key();
            else if (value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void chineseCatalogMatchesEnglish() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        QCOMPARE(QDir(folder).entryList({"*.json"}, QDir::Files, QDir::Name), QStringList({"en.json", "zh.json"}));
        const auto english = readCatalog(folder + "/en.json");
        const auto chinese = readCatalog(folder + "/zh.json");
        QCOMPARE(chinese.keys(), english.keys());
        for (auto it = chinese.begin(); it != chinese.end(); ++it) {
            QVERIFY2(!it.value().toString().isEmpty(), qPrintable(it.key()));
            QCOMPARE(placeholders(it.value().toString()), placeholders(it.key()));
        }
    }

    void readingPositionsMatchRawText() {
        TestPicker picker;
        Backend backend(picker);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit {}", QUrl());
        QScopedPointer<QObject> view(component.create());
        QVERIFY2(view, qPrintable(component.errorString()));
        auto *target = view->property("textDocument").value<QQuickTextDocument *>();
        auto *doc = target->textDocument();
        doc->setMarkdown(QString(120, 'a') + "\n\n| x | y |\n|---|---|\n| 中文 | 😀 |\n\nend");
        const auto raw = doc->toRawText();
        for (int pos = 0; pos <= raw.size(); ++pos) {
            const int start = pos ? raw.lastIndexOf(QChar::ParagraphSeparator, pos - 1) + 1 : 0;
            const auto mark = backend.anchor(target, pos);
            QCOMPARE(mark["column"].toInt(), pos - start);
            QCOMPARE(mark["key"].toString(), QString::number(qHash(QStringView(raw).mid(start, 96), 0), 16));
            QCOMPARE(backend.locate(target, mark), pos);
        }
        doc->setPlainText("start\nend");
        const auto mark = backend.anchor(target, 8);
        doc->setPlainText("prefix\nstart\nend");
        QCOMPARE(backend.locate(target, mark), 15);
    }

    void markdownReadingDetails() {
        QTemporaryDir root;
        QVERIFY(QDir(root.path()).mkdir("docs"));
        QImage photo(4, 4, QImage::Format_RGB32);
        photo.fill(Qt::red);
        QVERIFY(photo.save(root.filePath("outside.png")));
        QVERIFY(QFile::link(root.filePath("outside.png"), root.filePath("docs/symlink.png")));
        const auto path = root.filePath("docs/test.md");
        const QByteArray text = "中文**“标点”**也要正常。\n\n![外部](../outside.png) ![链接](symlink.png)\n\n"
                                "~~~cpp\nint a = 1;\n~~~\n\n~~~cpp\n// example\n\nint b = 2;\n~~~\n\n"
                                "~~~unknown\n![](example.png) **“标点”**\n~~~\n";
        QVERIFY(write(path, text));
        TestPicker picker;
        Backend backend(picker);
        backend.open(QUrl::fromLocalFile(path));
        QTRY_COMPARE(backend.name(), "test.md");
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { readOnly: true; width: 600; textFormat: TextEdit.RichText }", QUrl());
        QScopedPointer<QObject> view(component.create());
        QVERIFY2(view, qPrintable(component.errorString()));
        auto *target = view->property("textDocument").value<QQuickTextDocument *>();
        auto *doc = target->textDocument();
        Theme theme(root.path());
        backend.render(target, false, Qt::gray, Qt::blue, theme.colors());
        QCOMPARE(doc->firstBlock().text(), "中文“标点”也要正常。");
        QVERIFY(doc->find("标点").charFormat().fontWeight() >= QFont::Bold);
        QVERIFY(doc->toPlainText().contains("[外部] [链接]"));
        QVERIFY(backend.preview(0).isNull());
        QCOMPARE(backend.codeBlocks().size(), 3);
        QCOMPARE(doc->find("int").charFormat().foreground().color(), theme.colors().value("magenta").value<QColor>());
        for (int i = 0; i < 3; ++i) {
            backend.copyCode(target, backend.codeBlocks().at(i).toMap().value("position").toInt());
            const QStringList expected{"int a = 1;", "// example\n\nint b = 2;", "![](example.png) **“标点”**"};
            QCOMPARE(QGuiApplication::clipboard()->text(), expected[i]);
        }
        backend.render(target, true, Qt::gray, Qt::blue, theme.colors());
        QCOMPARE(doc->toPlainText().toUtf8(), text);
        QVERIFY(backend.codeBlocks().isEmpty());
    }

    void previewPreservesHighDpiImageSize() {
        QTemporaryDir root;
        const auto path = root.filePath("notes.md");
        QVERIFY(write(path, ""));
        QImage photo(20, 10, QImage::Format_RGB32);
        photo.fill(Qt::cyan);
        QVERIFY(photo.save(root.filePath("photo.png")));
        QVERIFY(QFile::copy(root.filePath("photo.png"), root.filePath("photo@2x.png")));
        const auto normal = prepareMarkdown("![photo](photo.png)", path);
        const auto retina = prepareMarkdown("![photo](photo@2x.png)", path, normal.cache);
        QCOMPARE(retina.images.value("photo@2x.png").deviceIndependentSize(), QSizeF(10, 5));
        const auto back = prepareMarkdown("![photo](photo.png)", path, retina.cache);
        QCOMPARE(back.images.value("photo.png").deviceIndependentSize(), QSizeF(20, 10));
    }

    void previewReusesOnlyUnchangedAssets() {
        QTemporaryDir root;
        const auto path = root.filePath("notes.md");
        const auto image = root.filePath("photo.png");
        QImage photo(20, 10, QImage::Format_RGB32);
        photo.fill(Qt::cyan);
        QVERIFY(photo.save(image));
        const QString text = "![photo](photo.png)\n\n$x$\n\n```svg\n"
                             "<svg xmlns='http://www.w3.org/2000/svg' width='40' height='20'>"
                             "<rect width='40' height='20' fill='red'/></svg>\n```\n";
        QVERIFY(write(path, text.toUtf8()));
        const auto first = prepareMarkdown(text, path);
        const auto next = prepareMarkdown("new paragraph\n\n" + text, path, first.cache);
        QVERIFY(!first.images.value("photo.png").isNull());
        QCOMPARE(next.images.value("photo.png").cacheKey(), first.images.value("photo.png").cacheKey());
        QVERIFY(!first.drawings.value(0).isNull());
        QCOMPARE(next.drawings.value(0).cacheKey(), first.drawings.value(0).cacheKey());
        if (!first.cache.math.isEmpty())
            QCOMPARE(next.cache.math.value("x").cacheKey(), first.cache.math.value("x").cacheKey());

        photo.fill(Qt::blue);
        QVERIFY(photo.save(image));
        const auto changed = prepareMarkdown(QString(text).replace("red", "blue").replace("$x$", "$y$"), path, next.cache);
        QCOMPARE(changed.images.value("photo.png").pixelColor(0, 0), QColor(Qt::blue));
        QCOMPARE(changed.drawings.value(0).pixelColor(0, 0), QColor(Qt::blue));
        QVERIFY(!changed.cache.math.contains("x"));
        QVERIFY(QFile::remove(image));
        QVERIFY(!prepareMarkdown("![photo](photo.png)", path, changed.cache).images.contains("photo.png"));
    }

    void drawingsKeepDocumentOrder() {
        // Uncached drawings render a few at a time; each must land on its own fence.
        const QStringList colors{"red", "lime", "blue", "yellow", "cyan", "magenta"};
        QString text;
        for (const auto &color : colors)
            text += "~~~svg\n<svg xmlns='http://www.w3.org/2000/svg' width='40' height='20'>"
                    "<rect width='40' height='20' fill='" + color + "'/></svg>\n~~~\n\n";
        const auto first = prepareMarkdown(text, {});
        QCOMPARE(first.drawings.size(), colors.size());
        for (int i = 0; i < colors.size(); ++i)
            QCOMPARE(first.drawings.value(i).pixelColor(0, 0), QColor(colors[i]));
        const auto next = prepareMarkdown(QString(text).replace("blue", "black"), {}, first.cache);
        QCOMPARE(next.drawings.value(0).cacheKey(), first.drawings.value(0).cacheKey());
        QCOMPARE(next.drawings.value(2).pixelColor(0, 0), QColor("black"));

        // Four 2048x1800 RGBA drawings exceed the 48 MiB budget: the 4th drops, a later small one still fits.
        QString budgeted;
        for (int i = 0; i < 4; ++i)
            budgeted += "~~~svg\n<svg xmlns='http://www.w3.org/2000/svg' width='1024' height='900'>"
                        "<rect width='1024' height='900' fill='" + colors[i] + "'/></svg>\n~~~\n\n";
        budgeted += "~~~svg\n<svg xmlns='http://www.w3.org/2000/svg' width='40' height='20'>"
                    "<rect width='40' height='20' fill='white'/></svg>\n~~~\n\n";
        const auto capped = prepareMarkdown(budgeted, {});
        qsizetype totalBytes = 0;
        for (const auto &img : capped.drawings)
            totalBytes += img.sizeInBytes();
        QVERIFY(totalBytes > 0 && totalBytes <= 48 * 1024 * 1024);
        QVERIFY(capped.drawings.contains(0) && capped.drawings.contains(1) && capped.drawings.contains(2));
        QVERIFY(!capped.drawings.contains(3));
        QVERIFY(capped.drawings.contains(4));

        // Multiple documents opening at once still obey the single process-wide concurrency cap.
        const int limit = qBound(1, QThread::idealThreadCount(), 4);
        std::atomic<bool> done{false};
        std::atomic<int> peak{0};
        const QByteArray self = QByteArray::number(qint64(::getpid()));
        std::thread monitor([&] {
            while (!done.load(std::memory_order_relaxed)) {
                int active = 0;
                for (const auto &entry : QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                    if (!entry[0].isDigit()) continue;
                    QFile stat("/proc/" + entry + "/stat");
                    if (!stat.open(QIODevice::ReadOnly)) continue;
                    const auto line = stat.readAll();
                    const int lparen = int(line.indexOf('(')), rparen = int(line.lastIndexOf(')'));
                    if (lparen < 0 || rparen <= lparen) continue;
                    if (line.mid(lparen + 1, rparen - lparen - 1) != "bwrap") continue;
                    const auto fields = line.mid(rparen + 2).split(' ');
                    if (fields.size() >= 2 && fields[1] == self) ++active;
                }
                int prev = peak.load(std::memory_order_relaxed);
                while (active > prev && !peak.compare_exchange_weak(prev, active)) {}
                QThread::msleep(2);
            }
        });
        QList<QFuture<MarkdownAssets>> docs;
        for (int d = 0; d < 4; ++d) {
            QString doc;
            for (int i = 0; i < 4; ++i)
                doc += QString("~~~svg\n<svg xmlns='http://www.w3.org/2000/svg' width='640' height='360'>"
                               "<rect width='640' height='360' fill='%1' opacity='0.%2'/></svg>\n~~~\n\n")
                           .arg(colors[(d + i) % colors.size()]).arg(d + 5);
            docs.append(QtConcurrent::run([doc] { return prepareMarkdown(doc, {}); }));
        }
        QList<qsizetype> counts;
        for (auto &f : docs)
            counts.append(f.result().drawings.size());
        done.store(true, std::memory_order_relaxed);
        monitor.join();
        for (const qsizetype count : counts)
            QCOMPARE(count, 4);
        QVERIFY2(peak.load() <= limit, qPrintable(QString("peak bwrap=%1 limit=%2").arg(peak.load()).arg(limit)));
    }

    void richDocuments() {
        QTemporaryDir root;
        const auto path = root.filePath("rich.md");
        const QByteArray svg = "<svg xmlns='http://www.w3.org/2000/svg' width='120' height='40'>"
                               "<rect width='80' height='40' fill='red'/></svg>";
        QVERIFY(write(root.filePath("local.svg"), svg));
        const QByteArray diagram = "flowchart LR\n    A[开始] --> B[完成]";
        const QByteArray text = "---\r\ntitle: 标题\r\ntags: [一, 二]\r\n---\r\n# 公式\n\n"
             "行内 $x^2$ 和价格 $20 与 $30。\n\n$$\n\\frac{1}{n}\\sum_{i=1}^{n} x_i\n$$\n\n"
             "$$\\begin{pmatrix} 1 & 2 \\\\ 3 & 4 \\end{pmatrix}$$\n\n"
             "$$\\notARealCommand{xyz}$$\n\n`$code$`\n\n~~~text\n$no$\n~~~\n\n"
             "~~~mermaid\n" + diagram + "\n~~~\n\n~~~svg\n" + svg + "\n~~~\n\n"
             "![站点](local.svg)\n\n~~~mermaid\nnot a diagram\n~~~\n\n## 结束\n";
        QVERIFY(write(path, text));
        TestPicker picker;
        Backend backend(picker);
        backend.open(QUrl::fromLocalFile(path));
        QTRY_COMPARE_WITH_TIMEOUT(backend.name(), "rich.md", 10000);
        QCOMPARE(backend.frontmatter(), "title: 标题\r\ntags: [一, 二]");
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit {readOnly: true; width: 600; textFormat: TextEdit.RichText}", QUrl());
        QScopedPointer<QObject> view(component.create());
        QVERIFY2(view, qPrintable(component.errorString()));
        auto *target = view->property("textDocument").value<QQuickTextDocument *>();
        auto *doc = target->textDocument();
        Theme theme(root.path());
        backend.render(target, false, Qt::gray, Qt::blue, theme.colors());
        QCOMPARE(doc->firstBlock().text(), "公式");
        const auto plain = doc->toPlainText();
        QVERIFY(plain.contains("$20 与 $30"));
        QVERIFY(plain.contains("$code$") && plain.contains("$no$"));
        QVERIFY(plain.contains("$$\\notARealCommand{xyz}$$"));
        QVERIFY(plain.contains("not a diagram"));
        const bool rich = QFileInfo::exists(QCoreApplication::applicationDirPath() + "/renderers/mmdr");
        QCOMPARE(plain.count(QChar::ObjectReplacementCharacter), rich ? 6 : 2);
        QCOMPARE(backend.codeBlocks().size(), 4);
        backend.copyCode(target, backend.codeBlocks().at(1).toMap()["position"].toInt());
        QCOMPARE(QGuiApplication::clipboard()->text().toUtf8(), diagram);
        backend.copyCode(target, backend.codeBlocks().at(2).toMap()["position"].toInt());
        QCOMPARE(QGuiApplication::clipboard()->text().toUtf8(), svg);
        QCOMPARE(backend.headingPosition("#结束"), doc->find("结束").block().position());
        backend.render(target, true, Qt::gray, Qt::blue, theme.colors());
        QCOMPARE(backend.source().toUtf8(), text);
        QVERIFY(doc->toPlainText().contains("title: 标题"));
        QVERIFY(doc->toPlainText().contains("$x^2$"));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        checkLibrary(window, s.library, s.picker, s.dir);
        checkTextFiles(window, *backendOf(window), s.picker, s.dir);
        checkWrap(window, *backendOf(window), s.dir);

        const auto path = s.dir.filePath("示例.md");
        const QByteArray md = "**文字** 与 [link](https://example.org)\n\n"
                              "![说明](https://example.org/a)![图](file:///test)\n\n"
                              "> Hello\n\n| A | B |\n|:---|:---|\n| 表格值 | 2 |\n\n<em>test</em>\n\n"
                              "```text\nflowchart LR\n  A --> B\n```\n\n";
        const QByteArray links = "# 你好\n\n[下一节](#章节-1) 文档：https://example.org/中文路径，然后 http://localhost:4321/x?a=1&b=2#ok。\n\n"
                                 "(https://example.org/a_(b)). [指定链接](https://example.org/a，b) www.test.org。\n\n"
                                 "`https://code.test` [禁止](javascript:noop)\n\n```\nhttps://block.test\n```\n\n"
                                 "## 章节\n\n## 章节\n\n";
        QVERIFY(write(path, links + md + QByteArray("一行正文\n\n").repeated(200)));
        // A file not open yet gets a new tab.
        const int tabs = tabCount(window);
        s.picker.url = QUrl::fromLocalFile(path);
        QTest::keyClick(window, Qt::Key_O, Qt::ControlModifier);
        QTRY_COMPARE(backendOf(window)->path(), path);
        QCOMPARE(tabCount(window), tabs + 1);
        Backend &backend = *backendOf(window);
        auto *body = find(window, "body");
        QVERIFY(body);
        auto *doc = body->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        QTRY_COMPARE(doc->firstBlock().text(), QString("你好"));
        QCOMPARE(doc->firstBlock().blockFormat().headingLevel(), 1);
        QVERIFY(doc->toPlainText().contains("<em>test</em>"));
        QVERIFY(!doc->toPlainText().contains(QChar::ObjectReplacementCharacter));
        QVERIFY(doc->toPlainText().contains("[说明][图]"));
        const auto code = doc->find("flowchart LR");
        QVERIFY(!code.isNull());
        const auto blocks = backend.codeBlocks();
        const auto box = std::find_if(blocks.cbegin(), blocks.cend(), [&](const QVariant &block) {
            const auto range = block.toMap();
            return range["position"].toInt() <= code.selectionStart() && code.selectionStart() <= range["endPosition"].toInt();
        });
        QVERIFY(box != blocks.cend());
        QVERIFY(doc->find("A --> B").selectionEnd() <= box->toMap()["endPosition"].toInt());
        backend.copyCode(body->property("textDocument").value<QQuickTextDocument *>(), box->toMap()["position"].toInt());
        QCOMPARE(QGuiApplication::clipboard()->text(), "flowchart LR\n  A --> B");
        auto *table = doc->find("表格值").currentTable();
        QVERIFY(table);
        auto *page = find(window, "page");
        QVERIFY(page);
        QCOMPARE(table->cellAt(0, 0).firstCursorPosition().block().text(), "A");
        checkLinks(window, body, backend);
        checkScrolling(window, page);
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(page->property("contentY").toReal() > 0);
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_COMPARE(doc->firstBlock().text(), QString("# 你好"));
        QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
        QCOMPARE(body->property("wrapMode").toInt(), int(QTextOption::NoWrap));
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_COMPARE(doc->firstBlock().text(), QString("你好"));
        QVERIFY(body->property("wrapMode").toInt() != int(QTextOption::NoWrap));
        QVERIFY(page->property("contentY").toReal() > 0);
        QFile saved(path);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), backend.source().toUtf8());
        auto *help = popup(window, "help");
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        checkReadingTools(window, backend, s.dir);
        checkEditor(window, s.picker, s.dir, path);
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warnings.join('\n')));
    }

    void themeKeepsCurrentMatch() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        const auto path = s.dir.filePath("search.md");
        QVERIFY(write(path, (QByteArray("a hit\n\n") + QByteArray("foo\n\n").repeated(35)).repeated(5)));
        backendOf(window)->openPath(path);
        QTRY_COMPARE(backendOf(window)->path(), path);
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_A);
        QTest::keyClick(window, Qt::Key_Return);
        QTest::keyClick(window, Qt::Key_Return);
        auto *body = find(window, "body");
        const auto selected = [&] { return body->property("selectionStart").toInt(); };
        const int third = selected();
        QVERIFY(third > 0);
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(s.theme.light());
        QCoreApplication::processEvents();
        QCOMPARE(selected(), third);
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY(selected() > third);
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(selected(), 0);
    }

    void hiddenViewsFollowTheTheme() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        const auto path = s.dir.filePath("theme.md");
        QVERIFY(write(path, "# Title\n\n```cpp\nint x = 1;\n```\n"));
        backendOf(window)->openPath(path);
        QTRY_COMPARE(backendOf(window)->path(), path);
        auto *root = current(window);
        auto *doc = find(window, "body")->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        const auto ink = [&] { return doc->find("int").charFormat().foreground().color(); };
        const auto magenta = [&] { return s.theme.colors().value("magenta").value<QColor>(); };
        QCOMPARE(ink(), magenta());
        // A change while editing reaches the preview on return, even with the text unchanged.
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(root->property("editing").toBool());
        const auto before = magenta();
        s.theme.setMode(s.theme.light() ? "dark" : "light");
        QTRY_VERIFY(magenta() != before);
        QCoreApplication::processEvents();
        QCOMPARE(ink(), before);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(!root->property("editing").toBool());
        QCOMPARE(ink(), magenta());
        // And a change while reading reaches the editor when it opens again.
        auto *source = item(root, "editor")->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        const auto marker = [&] { return source->firstBlock().layout()->formats().first().format.foreground().color(); };
        QCOMPARE(marker(), s.theme.accent());
        s.theme.setMode(s.theme.light() ? "dark" : "light");
        QTRY_COMPARE(ink(), magenta());
        QVERIFY(marker() != s.theme.accent());
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(root->property("editing").toBool());
        QCOMPARE(marker(), s.theme.accent());
    }

    void longCodeBoxStaysVisible() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        const auto path = s.dir.filePath("long.md");
        QByteArray code;
        for (int i = 0; i < 400; ++i)
            code += "line " + QByteArray::number(i) + "\n";
        const QByteArray intro = "# Top\n\n"
                                 + QByteArray("足够长会在窗口变窄时重新折行的中文导语段落，用来验证覆盖层缓存失效。").repeated(4)
                                 + "\n\n> 这是一段同样会在变窄或放大时重新折行的引用内容。\n\n```text\n";
        QVERIFY(write(path, intro + code + "```\n\nEnd\n"));
        backendOf(window)->openPath(path);
        QTRY_COMPARE(backendOf(window)->path(), path);
        auto *page = find(window, "page");
        auto *body = find(window, "body");
        auto *doc = body->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        const auto rectOf = [body](int pos) {
            QRectF r;
            QMetaObject::invokeMethod(body, "positionToRectangle", Q_RETURN_ARG(QRectF, r), Q_ARG(int, pos));
            return r;
        };
        const auto checkAligned = [&] {
            auto *quote = item(body, "quoteBar");
            auto *copy = item(body, "copyCode");
            auto *box = find(window, "codeBox");
            if (!quote || !copy || !box) return false;
            const auto *header = copy->parentItem();
            const qreal quoteY = rectOf(doc->find("引用内容").selectionStart()).top();
            const qreal codeY = rectOf(doc->find("line 0").selectionStart()).top();
            return qAbs(quote->y() - quoteY) < 2.0
                   && qAbs((box->y() - body->y()) - (codeY - 12.0)) < 2.0
                   && qAbs(header->y() - (codeY - 43.0)) < 2.0;
        };
        QTRY_VERIFY(checkAligned());
        // Narrowing and zooming reflow the prose above; overlays must track the moved blocks.
        window->resize(560, 720);
        QTRY_VERIFY(body->width() < 560 && checkAligned());
        QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
        QTRY_VERIFY(checkAligned());
        // Raw mode clears overlays; returning to preview realigns them.
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_VERIFY(!item(body, "copyCode") && !find(window, "codeBox") && !item(body, "quoteBar"));
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_VERIFY(checkAligned());
        QTest::keyClick(window, Qt::Key_0, Qt::ControlModifier);
        window->resize(940, 720);
        QTRY_VERIFY(body->width() > 700 && checkAligned());
        // Screens below its header, the box still covers the view while the header is gone.
        page->setProperty("contentY", page->property("contentHeight").toReal() / 2);
        QTRY_VERIFY(!item(body, "copyCode"));
        auto *box = find(window, "codeBox");
        QVERIFY(box && box->isVisible());
        QVERIFY(box->mapToScene({0, 0}).y() < 0);
        QVERIFY(box->mapToScene({0, box->height()}).y() > window->height());
    }

    void scrollBandSnapsWithHysteresis() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        const auto path = s.dir.filePath("banded.md");
        QByteArray content = "```cpp\nint first = 0;\n```\n\n";
        for (int i = 0; i < 400; ++i)
            content += "# Section " + QByteArray::number(i) + "\n\n段落正文内容 " + QByteArray::number(i) + "\n\n";
        content += "```cpp\nint last = 1;\n```\n";
        QVERIFY(write(path, content));
        backendOf(window)->openPath(path);
        QTRY_COMPARE(backendOf(window)->path(), path);

        auto *page = find(window, "page");
        auto *body = find(window, "body");
        QVERIFY(body->flags().testFlag(QQuickItem::ItemObservesViewport));
        QCOMPARE(body->property("renderType").toInt(), 1); // TextEdit.NativeRendering
        // Top code header must stay unclipped when the document starts with a code block.
        QTRY_VERIFY(item(body, "copyCode"));
        QVERIFY(page->property("bandY").toReal() <= body->y());

        auto checkBand = [](QQuickItem *view) {
            const qreal h = view->height();
            const qreal mid = view->property("contentHeight").toReal() * 0.4;
            view->setProperty("contentY", mid);
            const qreal baseY = view->property("bandY").toReal();
            const qreal baseH = view->property("bandHeight").toReal();
            QVERIFY(baseY <= mid && baseY + baseH >= mid + h);
            // Small oscillations around the current view stay inside the band without shifting it.
            view->setProperty("contentY", mid + 40);
            view->setProperty("contentY", mid - 40);
            QCOMPARE(view->property("bandY").toReal(), baseY);
            // Scrolling past the lookahead margin shifts the band forward and keeps backward hysteresis.
            view->setProperty("contentY", baseY + baseH - h);
            const qreal shiftedY = view->property("bandY").toReal();
            QVERIFY(shiftedY > baseY);
            view->setProperty("contentY", view->property("contentY").toReal() - 40);
            QCOMPARE(view->property("bandY").toReal(), shiftedY);
        };
        checkBand(page);

        // Trailing code block padding stays inside the band at the bottom of the document.
        const qreal endY = page->property("contentHeight").toReal() - page->height();
        page->setProperty("contentY", endY);
        QTRY_VERIFY(find(window, "codeBox"));
        QVERIFY(page->property("bandY").toReal() + page->property("bandHeight").toReal() >= body->y() + body->height());

        // Editor uses the same clipped band and keeps cursor auto-scrolling working.
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(find(window, "editor") && find(window, "editor")->hasActiveFocus());
        auto *editPage = find(window, "editPage");
        auto *editor = find(window, "editor");
        QVERIFY(editor->flags().testFlag(QQuickItem::ItemObservesViewport));
        QCOMPARE(editor->property("renderType").toInt(), 1);
        checkBand(editPage);
        QTest::keyClick(window, Qt::Key_Home, Qt::ControlModifier);
        QTRY_COMPARE(editPage->property("contentY").toReal(), 0.0);
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        QTRY_VERIFY(editPage->property("contentY").toReal() > editPage->property("contentHeight").toReal() - editPage->height() - 10);

        // Huge runs of blank lines must not inflate the clipped band far beyond its target span.
        const auto blanksPath = s.dir.filePath("blanks.txt");
        QVERIFY(write(blanksPath, "Start\n" + QByteArray("\n").repeated(12000) + "Finish"));
        backendOf(window)->openPath(blanksPath);
        QTRY_COMPARE(backendOf(window)->path(), blanksPath);
        page->setProperty("contentY", page->property("contentHeight").toReal() * 0.5);
        QVERIFY(page->property("bandHeight").toReal() <= page->height() * 4.0);
    }

    void editorBandKeepsTailEditsAndSearchVisible() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        auto hasInkInRect = [window](QQuickItem *item, const QRectF &localRect) {
            const QImage shot = window->grabWindow();
            const qreal dpr = window->devicePixelRatio();
            const QPointF tl = item->mapToScene(localRect.topLeft()) * dpr;
            const QPointF br = item->mapToScene(localRect.bottomRight()) * dpr;
            const QRect area = QRect(tl.toPoint(), br.toPoint()).intersected(shot.rect());
            if (area.isEmpty()) return false;
            const QRgb bg = shot.pixel(4, shot.height() - 4);
            for (int y = area.top(); y <= area.bottom(); y += 2)
                for (int x = area.left(); x <= area.right(); x += 2)
                    if (shot.pixel(x, y) != bg) return true;
            return false;
        };

        auto typeText = [window](const char *text) {
            for (const char *p = text; *p; ++p)
                QTest::keyClick(window, *p);
        };

        // Both a short file and a large (>10k) file ending with a non-empty line and NO trailing newline:
        // Ctrl+End must render the last line and cursor inside both viewport and band.
        for (const int repeat : {5, 600}) {
            const auto path = s.dir.filePath(QString("tail-%1.txt").arg(repeat));
            QByteArray data;
            for (int i = 0; i < repeat; ++i)
                data += "line " + QByteArray::number(i) + " " + QByteArray("padding ").repeated(3) + "\n";
            data += "TAIL_NO_NEWLINE_MARKER";
            QVERIFY(write(path, data));
            backendOf(window)->openPath(path);
            QTRY_COMPARE(backendOf(window)->path(), path);
            QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
            QTRY_VERIFY(find(window, "editor") && find(window, "editor")->hasActiveFocus());
            auto *editPage = find(window, "editPage");
            auto *editor = find(window, "editor");
            QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
            const QRectF caret = editor->property("cursorRectangle").toRectF();
            const qreal caretTop = editor->y() + caret.top();
            const qreal caretBottom = editor->y() + caret.bottom();
            const qreal viewTop = editPage->property("contentY").toReal();
            const qreal bandTop = editPage->property("bandY").toReal();
            const qreal bandBottom = bandTop + editPage->property("bandHeight").toReal();
            QVERIFY(caretTop >= viewTop && caretBottom <= viewTop + editPage->height() + 1.0);
            QVERIFY(caretTop >= bandTop - 1.0 && caretBottom <= bandBottom + 1.0);
            QRectF lineStart;
            QMetaObject::invokeMethod(editor, "positionToRectangle", Q_RETURN_ARG(QRectF, lineStart),
                                      Q_ARG(int, data.size() - 22));
            QVERIFY(hasInkInRect(editor, QRectF(lineStart.left(), lineStart.top(), 140, lineStart.height())));

            // Appending lines at the end and toggling Alt+Z must keep the new tail inside the band.
            for (int k = 0; k < 4; ++k) {
                QTest::keyClick(window, Qt::Key_Return);
                typeText("ADDED_TAIL_LINE_CONTENT");
            }
            QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
            QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
            const QRectF grown = editor->property("cursorRectangle").toRectF();
            const qreal grownBottom = editor->y() + grown.bottom();
            const qreal newBandBottom = editPage->property("bandY").toReal() + editPage->property("bandHeight").toReal();
            QVERIFY(grownBottom <= newBandBottom + 1.0);
            QVERIFY(hasInkInRect(editor, QRectF(editor->property("leftPadding").toReal(), grown.top(), 140, grown.height())));

            // Searching for a distant keyword in edit mode scrolls it into view while keeping focus in query.
            if (repeat == 600) {
                QTest::keyClick(window, Qt::Key_Home, Qt::ControlModifier);
                QTRY_COMPARE(editPage->property("contentY").toReal(), 0.0);
                QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
                auto *query = find(window, "query");
                QTRY_VERIFY(query && query->hasActiveFocus());
                typeText("TAIL_NO_NEWLINE");
                QVERIFY(query->hasActiveFocus());
                const QRectF matchCaret = editor->property("cursorRectangle").toRectF();
                const qreal matchY = editor->y() + matchCaret.top();
                const qreal yAfter = editPage->property("contentY").toReal();
                QVERIFY(yAfter > 1000.0);
                QVERIFY(matchY >= yAfter && matchY + matchCaret.height() <= yAfter + editPage->height() + 1.0);
                const qreal bTop = editPage->property("bandY").toReal();
                const qreal bBot = bTop + editPage->property("bandHeight").toReal();
                QVERIFY(matchY >= bTop - 1.0 && matchY + matchCaret.height() <= bBot + 1.0);
                // Clicking the bottom 48 px margin below the last line returns focus to the editor at EOF.
                editPage->setProperty("contentY", editPage->property("contentHeight").toReal() - editPage->height());
                const QPoint bottomMargin = editPage->mapToScene({editPage->width() / 2, editPage->height() - 24}).toPoint();
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, bottomMargin);
                QTRY_VERIFY(editor->hasActiveFocus());
                QCOMPARE(editor->property("cursorPosition").toInt(), editor->property("length").toInt());
                // Clicking the top 24 px margin above line 1 also returns focus and moves the caret to line 1.
                QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
                QTRY_VERIFY(query->hasActiveFocus());
                editPage->setProperty("contentY", 0.0);
                const QPoint topMargin = editPage->mapToScene({editPage->width() / 2, 10}).toPoint();
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, topMargin);
                QTRY_VERIFY(editor->hasActiveFocus());
                QVERIFY(editor->property("cursorPosition").toInt() < 50);
                QTest::keyClick(window, Qt::Key_Escape);
            }
            // Discard draft edits before opening the next fixture.
            QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
            auto *unsaved = popup(window, "unsaved");
            QTRY_VERIFY(unsaved->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(unsaved->findChild<QObject *>("discard"), "click"));
            QTRY_VERIFY(backendOf(window)->name().isEmpty());
        }
    }

    void hiddenRecentActionsDontInterceptClicks() {
        Session s;
        const auto first = s.dir.filePath("first.md"), second = s.dir.filePath("second.md");
        QVERIFY(write(first, "first"));
        QVERIFY(write(second, "second"));
        s.library.visit(first);
        s.library.visit(second);
        QVERIFY(s.show());
        auto *window = s.window;
        auto *remove = find(window, "removeRecent1");
        QVERIFY(remove);
        QTRY_COMPARE(remove->opacity(), 0.0);
        QVERIFY(!remove->isEnabled());
        clickItem(window, remove);
        QCOMPARE(s.library.entries().size(), 2);
        QTRY_COMPARE(backendOf(window)->path(), first);
    }

    void unsavedFitsLargeText() {
        Session s;
        QVERIFY(write(s.dir.filePath("shell.toml"), "[font]\nbase-size = 32\n"));
        QTRY_COMPARE(s.theme.textSize(), 32);
        QVERIFY(s.show());
        auto *window = s.window;
        window->resize(340, 320);
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_A);
        QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
        auto *dialog = popup(window, "unsaved");
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *content = dialog->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        for (const auto name : {"confirmSave", "discard", "cancel"}) {
            auto *button = item(content, name);
            QVERIFY(button);
            QVERIFY2(content->boundingRect().contains(button->mapRectToItem(content, button->boundingRect())), name);
        }
        QCOMPARE(window->activeFocusItem()->objectName(), "confirmSave");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(backendOf(window)->editorText(), "a");
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warnings.join('\n')));
    }

    void appearanceControlsPreserveDraft() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_A);
        auto *editor = find(window, "editor");
        QVERIFY(editor);
        auto *appearance = popup(window, "appearanceMenu");
        QVERIFY(appearance);
        clickItem(window, find(window, "appearance"));
        QTRY_VERIFY(appearance->property("opened").toBool());
        QCOMPARE(appearance->property("count").toInt(), 3);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(s.theme.mode(), "light");
        QTRY_VERIFY(!appearance->property("visible").toBool());
        const auto cycle = [window] { QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier | Qt::ShiftModifier); };
        cycle();
        QCOMPARE(s.theme.mode(), "dark");
        cycle();
        QCOMPARE(s.theme.mode(), "system");
        QVERIFY(backendOf(window)->modified());
        QCOMPARE(backendOf(window)->editorText(), "a");
        QCOMPARE(editor->property("cursorPosition").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(backendOf(window)->editorText(), "");

        window->resize(340, 320);
        auto *more = find(window, "more");
        QVERIFY(more);
        QTRY_VERIFY(more->mapToScene(more->boundingRect().center()).x() < window->width());
        clickItem(window, more);
        auto *menu = more->property("menu").value<QObject *>();
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        auto *wrap = menu->findChild<QObject *>("moreWrap");
        QVERIFY(wrap && wrap->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(wrap, "click"));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(!current(window)->property("wordWrap").toBool());
        QVERIFY(!find(window, "wordWrap")->property("checked").toBool());
        QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
        QVERIFY(current(window)->property("wordWrap").toBool());
        clickItem(window, more);
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(wrap->property("checked").toBool());
        auto *option = menu->findChild<QObject *>("moreAppearance");
        QVERIFY(option);
        QVERIFY(QMetaObject::invokeMethod(option, "click"));
        QTRY_VERIFY(appearance->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!appearance->property("visible").toBool());
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warnings.join('\n')));
    }

    void compactWindow() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        window->resize(340, 320);
        QVERIFY(!find(window, "fileFilter")->isVisible());
        const auto path = s.dir.filePath("a very long document name.md");
        QVERIFY(write(path, "# Title\n"));
        s.picker.url = QUrl::fromLocalFile(path);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backendOf(window)->path(), path);
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(tabCount(window), 2);
        const auto tabVisible = [&](const QString &name) {
            auto *tab = find(window, name);
            auto *host = current(window)->property("tabHost").value<QQuickItem *>();
            if (!tab || !host) return false;
            const auto x = tab->mapToItem(host, QPointF()).x();
            return tab->width() >= 108 && x >= -1 && x + tab->width() <= host->width() + 1;
        };
        QTRY_VERIFY(tabVisible("tab1"));
        auto *more = find(window, "more");
        QVERIFY(more && more->isVisible());
        clickItem(window, more);
        auto *menu = more->property("menu").value<QObject *>();
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(menu->property("height").toReal() <= window->height());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTRY_COMPARE(backendOf(window)->path(), path);
        QTest::keyClick(window, Qt::Key_F1);
        auto *help = popup(window, "help");
        QTRY_VERIFY(help->property("opened").toBool());
        QVERIFY(help->property("width").toReal() <= window->width() - 24);
        QVERIFY(help->property("height").toReal() <= window->height() - 24);
        auto *scroll = help->property("contentItem").value<QQuickItem *>();
        QVERIFY(scroll && scroll->property("contentHeight").toReal() > scroll->height());
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(!help->property("visible").toBool());
        window->resize(640, 480);
        QTRY_VERIFY(find(window, "appearance")->isVisible());
        QVERIFY(find(window, "more")->isVisible());
        QTRY_VERIFY(tabVisible("tab0") && tabVisible("tab1"));
        QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier);
        QTRY_VERIFY(popup(window, "quickOpen")->property("opened").toBool());
        s.picker.folder = s.dir.path();
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(!popup(window, "quickOpen")->property("visible").toBool());
        QCOMPARE(s.library.entries().first().toMap()["path"].toString(), s.dir.path());
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warnings.join('\n')));
    }

    void tabsKeepTheirOwnState() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        const auto a = s.dir.filePath("a.md"), b = s.dir.filePath("b.txt");
        QVERIFY(write(a, "# Alpha\n\n" + QByteArray("alpha 正文\n\n").repeated(300)));
        QVERIFY(write(b, "beta " + QByteArray("words ").repeated(100) + "\n"));
        QCOMPARE(tabCount(window), 1);
        auto *first = current(window);
        // Ctrl+O fills the home page; another file gets a tab of its own.
        s.picker.url = QUrl::fromLocalFile(a);
        QTest::keyClick(window, Qt::Key_O, Qt::ControlModifier);
        QTRY_COMPARE(backendOf(window)->path(), a);
        QCOMPARE(current(window), first);
        QVERIFY(QMetaObject::invokeMethod(window, "openPath", Q_ARG(QString, b)));
        QTRY_COMPARE(backendOf(window)->path(), b);
        QCOMPARE(tabCount(window), 2);
        auto *second = current(window);
        auto *firstBackend = first->property("backend").value<Backend *>();
        auto *secondBackend = backendOf(window);
        // Every way of opening a file already open switches to its tab.
        QTest::keyClick(window, Qt::Key_O, Qt::ControlModifier);
        QTRY_COMPARE(current(window), first);
        QVERIFY(QMetaObject::invokeMethod(window, "openUrl", Q_ARG(QUrl, QUrl::fromLocalFile(b))));
        QCOMPARE(current(window), second);
        QVERIFY(QMetaObject::invokeMethod(window, "openPath", Q_ARG(QString, s.dir.path() + "/./a.md")));
        QCOMPARE(current(window), first);
        QCOMPARE(tabCount(window), 2);

        // Each tab keeps its own position, search, mode, draft, undo and wrap.
        auto *firstPage = item(first, "page");
        firstPage->setProperty("contentY", 800);
        QTest::keyClick(window, Qt::Key_Tab, Qt::ControlModifier);
        QCOMPARE(current(window), second);
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(item(second, "query")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_B);
        QTest::keyClick(window, Qt::Key_E);
        QTest::keyClick(window, Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(current(window), first);
        QCOMPARE(firstPage->property("contentY").toReal(), 800.0);
        QVERIFY(!item(first, "query")->isVisible());
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(item(first, "editor") && item(first, "editor")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_X);
        QVERIFY(firstBackend->modified());
        clickItem(window, item(window->contentItem(), "tab1"));
        QCOMPARE(current(window), second);
        auto *query = item(second, "query");
        QVERIFY(query->isVisible());
        QCOMPARE(query->property("text").toString(), "be");
        QVERIFY(!second->property("editing").toBool());
        QVERIFY(!secondBackend->modified());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!query->isVisible());
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(item(second, "editor") && item(second, "editor")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Y);
        QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier);
        QVERIFY(!second->property("wordWrap").toBool());
        QVERIFY(first->property("wordWrap").toBool());
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(!secondBackend->modified());
        QVERIFY(firstBackend->editorText().endsWith("x"));

        // A tab reloading in the background leaves the focus where the user types.
        clickItem(window, item(window->contentItem(), "tab0"));
        QCOMPARE(current(window), first);
        auto *editor = item(first, "editor");
        QTRY_VERIFY(editor->hasActiveFocus());
        QVERIFY(write(b, "beta changed\n"));
        QTRY_COMPARE(secondBackend->source(), "beta changed\n");
        QTest::qWait(100);
        QCOMPARE(current(window), first);
        QVERIFY(editor->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(!firstBackend->modified());

        // Ctrl+T opens a home page, which Ctrl+N fills before opening another;
        // Ctrl+W and a middle click close an unmodified tab at once.
        QTest::keyClick(window, Qt::Key_T, Qt::ControlModifier);
        QCOMPARE(tabCount(window), 3);
        auto *third = current(window);
        QVERIFY(third != first && third != second);
        QVERIFY(backendOf(window)->name().isEmpty());
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(current(window), third);
        QTRY_VERIFY(third->property("editing").toBool());
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(tabCount(window), 4);
        QTRY_VERIFY(current(window)->property("editing").toBool());
        QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
        QCOMPARE(tabCount(window), 3);
        QCOMPARE(current(window), third);
        QTest::keyClick(window, Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(current(window), second);
        QTest::keyClick(window, Qt::Key_9, Qt::ControlModifier);
        QCOMPARE(current(window), third);
        QPointer<Backend> closed = backendOf(window);
        clickItem(window, item(window->contentItem(), "tab2"), Qt::MiddleButton);
        QCOMPARE(tabCount(window), 2);
        QCOMPARE(current(window), second);
        QTRY_VERIFY(closed.isNull());
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warnings.join('\n')));
    }

    void failedSaveStopsQuit() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_X);
        auto *draft = backendOf(window);
        QTest::keyClick(window, Qt::Key_T, Qt::ControlModifier);
        s.picker.url = QUrl::fromLocalFile(s.dir.filePath("missing/draft.md"));
        QTest::keyClick(window, Qt::Key_Q, Qt::ControlModifier);
        auto *dialog = popup(window, "unsaved");
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog->findChild<QObject *>("confirmSave"), "click"));
        QTRY_VERIFY(popup(window, "error")->property("opened").toBool());
        QVERIFY(window->isVisible());
        QCOMPARE(tabCount(window), 2);
        QCOMPARE(backendOf(window), draft);
        QCOMPARE(draft->editorText(), "x");
        QVERIFY(draft->modified());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!popup(window, "error")->property("visible").toBool());
        s.picker.url = QUrl::fromLocalFile(s.dir.filePath("draft.md"));
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier);
        QVERIFY(!draft->modified());
        QCOMPARE(tabCount(window), 2);
        QVERIFY(window->isVisible());
    }

    void closingAsksForEachModifiedTab() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        QStringList paths;
        for (const char *name : {"a.md", "b.md", "c.md"}) {
            paths << s.dir.filePath(name);
            QVERIFY(write(paths.last(), "# " + QByteArray(name) + "\n"));
        }
        auto edit = [window](Qt::Key key) {
            QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
            QTRY_VERIFY(find(window, "editor") && find(window, "editor")->hasActiveFocus());
            QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
            QTest::keyClick(window, key);
        };
        auto dialog = [window] { return popup(window, "unsaved"); };
        // Closing the last document leaves a home page.
        QVERIFY(QMetaObject::invokeMethod(window, "openPath", Q_ARG(QString, paths[0])));
        QTRY_COMPARE(backendOf(window)->path(), paths[0]);
        QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
        QCOMPARE(tabCount(window), 1);
        QVERIFY(backendOf(window)->name().isEmpty());

        for (const auto &path : paths) {
            QVERIFY(QMetaObject::invokeMethod(window, "openPath", Q_ARG(QString, path)));
            QTRY_COMPARE(backendOf(window)->path(), path);
        }
        QCOMPARE(tabCount(window), 3);
        QTest::keyClick(window, Qt::Key_1, Qt::ControlModifier);
        edit(Qt::Key_X);
        QTest::keyClick(window, Qt::Key_3, Qt::ControlModifier);
        QCOMPARE(backendOf(window)->path(), paths[2]);
        edit(Qt::Key_Z);
        QTest::keyClick(window, Qt::Key_T, Qt::ControlModifier);
        clickItem(window, item(window->contentItem(), "tab3"), Qt::MiddleButton);
        QCOMPARE(tabCount(window), 3);
        // A middle click on a modified tab shows it and asks; canceling keeps it.
        clickItem(window, item(window->contentItem(), "tab0"), Qt::MiddleButton);
        QCOMPARE(backendOf(window)->path(), paths[0]);
        QTRY_VERIFY(dialog()->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog()->property("visible").toBool());
        QCOMPARE(tabCount(window), 3);
        QVERIFY(backendOf(window)->modified());

        // Quitting asks for each modified tab in turn and skips the others:
        // discarding drops a, canceling at c stops.
        QTest::keyClick(window, Qt::Key_2, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Q, Qt::ControlModifier);
        QCOMPARE(backendOf(window)->path(), paths[0]);
        QTRY_VERIFY(dialog()->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog()->findChild<QObject *>("discard"), "click"));
        QTRY_COMPARE(backendOf(window)->path(), paths[2]);
        QCOMPARE(tabCount(window), 2);
        QTRY_VERIFY(dialog()->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog()->property("visible").toBool());
        QTest::qWait(50);
        QVERIFY(window->isVisible());
        QCOMPARE(tabCount(window), 2);
        QFile kept(paths[0]);
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), QByteArray("# a.md\n"));
        // Saving the last one lets the window close.
        QTest::keyClick(window, Qt::Key_Q, Qt::ControlModifier);
        QTRY_VERIFY(dialog()->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog()->findChild<QObject *>("confirmSave"), "click"));
        QTRY_VERIFY(!window->isVisible());
        QFile saved(paths[2]);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), QByteArray("# c.md\nz"));
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warnings.join('\n')));
    }

    void livePreviewEditorInteractions() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;
        const auto path = s.dir.filePath("live.md");
        const QByteArray md =
            "# Title match\n\n"
            "Alpha **targetword** and match here\n\n"
            "> Quoted match line\n\n"
            "```cpp\n"
            "int match = 1;\n"
            "```\n";
        QVERIFY(write(path, md));
        backendOf(window)->openPath(path);
        QTRY_COMPARE(backendOf(window)->path(), path);

        // Enter edit mode (Live Preview is enabled by default).
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(find(window, "editor") && find(window, "editor")->hasActiveFocus());
        auto *tab = current(window);
        auto *editor = find(window, "editor");
        auto *sourceMode = find(window, "sourceMode");
        auto *doc = editor->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        QVERIFY(tab->property("liveEditing").toBool());
        QVERIFY(sourceMode && sourceMode->isVisible() && !sourceMode->property("checked").toBool());

        // Live overlays (quote bar and code box) appear in edit mode.
        QTRY_VERIFY(find(window, "editorQuoteBar") && find(window, "editorQuoteBar")->isVisible());
        QTRY_VERIFY(find(window, "editorCodeBox") && find(window, "editorCodeBox")->isVisible());
        QVERIFY(find(window, "editorQuoteBar")->height() > 0);
        QVERIFY(find(window, "editorCodeBox")->height() > 0);

        // Cross-line search in Live Preview must not mark search stale when active block changes.
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        auto *query = find(window, "query");
        auto *countLabel = find(window, "searchCount");
        QTRY_VERIFY(query && query->hasActiveFocus() && countLabel);
        for (const char c : {'m', 'a', 't', 'c', 'h'})
            QTest::keyClick(window, c);
        QTRY_COMPARE(countLabel->property("text").toString(), QString("1 / 4"));
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(editor->property("selectedText").toString(), QString("match"));
        QCOMPARE(countLabel->property("text").toString(), QString("2 / 4"));
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(editor->property("selectedText").toString(), QString("match"));
        QCOMPARE(countLabel->property("text").toString(), QString("3 / 4"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!query->isVisible());
        QTRY_VERIFY(editor->hasActiveFocus());

        // Double-clicking a word on a folded line selects the exact word before unfolding.
        QTest::keyClick(window, Qt::Key_Home, Qt::ControlModifier);
        const int wordPos = doc->toPlainText().indexOf("targetword");
        QVERIFY(wordPos > 0);
        // Line 2 is inactive so '**' is folded.
        auto isFolded = [&](int line, int col) {
            for (const auto &r : doc->findBlockByNumber(line).layout()->formats())
                if (col >= r.start && col < r.start + r.length)
                    return r.format.foreground().color() == Qt::transparent;
            return false;
        };
        QTRY_VERIFY(isFolded(2, 6));
        QRectF wordRect;
        QVERIFY(QMetaObject::invokeMethod(editor, "positionToRectangle", Q_RETURN_ARG(QRectF, wordRect),
                                          Q_ARG(int, wordPos + 4)));
        const QPoint clickPt = editor->mapToScene(wordRect.center()).toPoint();
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, clickPt);
        QCOMPARE(editor->property("selectedText").toString(), QString("targetword"));
        // After mouseDoubleClickInterval, the line unfolds while keeping the selection intact.
        QTRY_VERIFY_WITH_TIMEOUT(!isFolded(2, 6), QGuiApplication::styleHints()->mouseDoubleClickInterval() + 500);
        QCOMPARE(editor->property("selectedText").toString(), QString("targetword"));

        // Ctrl+U toggles Live Preview <-> Plain source in edit mode.
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_VERIFY(!tab->property("liveEditing").toBool());
        QVERIFY(sourceMode->property("checked").toBool());
        QCOMPARE(editor->property("font").value<QFont>().family(), QString("monospace"));
        QTRY_VERIFY(!find(window, "editorQuoteBar") && !find(window, "editorCodeBox"));

        // Clicking sourceMode button toggles back to Live Preview, and Ctrl+U keeps checked in sync.
        clickItem(window, sourceMode);
        QTRY_VERIFY(tab->property("liveEditing").toBool());
        QVERIFY(!sourceMode->property("checked").toBool());
        QTRY_VERIFY(find(window, "editorQuoteBar") && find(window, "editorCodeBox"));
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_VERIFY(!tab->property("liveEditing").toBool());
        QVERIFY(sourceMode->property("checked").toBool());
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_VERIFY(tab->property("liveEditing").toBool());
        QVERIFY(!sourceMode->property("checked").toBool());

        // Document text remains unmodified throughout all live preview interactions.
        QVERIFY(!backendOf(window)->modified());
        QCOMPARE(backendOf(window)->editorText().toUtf8(), md);
        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warnings.join('\n')));
    }

    void livePreviewRegressions() {
        Session s;
        QVERIFY(s.show());
        auto *window = s.window;

        // H1: 500-section Markdown round-trip Ctrl+U keeps TextArea.contentHeight in sync with QTextDocument.
        const auto longPath = s.dir.filePath("long500.md");
        QByteArray longMd;
        for (int i = 0; i < 500; ++i)
            longMd += "# Section " + QByteArray::number(i) + "\n\nBody **bold** text line " + QByteArray::number(i) + ".\n\n";
        QVERIFY(write(longPath, longMd));
        backendOf(window)->openPath(longPath);
        QTRY_COMPARE(backendOf(window)->path(), longPath);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(find(window, "editor") && find(window, "editor")->hasActiveFocus());
        auto *editPage = find(window, "editPage");
        auto *editor = find(window, "editor");
        auto *doc = editor->property("textDocument").value<QQuickTextDocument *>()->textDocument();

        const qreal liveHeight = editor->property("contentHeight").toReal();
        QVERIFY2(qAbs(liveHeight - doc->size().height()) < 2.0,
                 qPrintable(QString("live=%1 doc=%2").arg(liveHeight).arg(doc->size().height())));
        // Move cursor to middle and round-trip Ctrl+U (Live -> Plain -> Live).
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_VERIFY(!current(window)->property("liveEditing").toBool());
        const qreal plainHeight = editor->property("contentHeight").toReal();
        QVERIFY2(qAbs(plainHeight - doc->size().height()) < 2.0,
                 qPrintable(QString("plain=%1 doc=%2").arg(plainHeight).arg(doc->size().height())));
        QVERIFY(qAbs(liveHeight - plainHeight) > 500.0);
        const QRectF plainCaret = editor->property("cursorRectangle").toRectF();
        const qreal plainY = editPage->property("contentY").toReal();
        QVERIFY(editor->y() + plainCaret.top() >= plainY - 1.0
                && editor->y() + plainCaret.bottom() <= plainY + editPage->height() + 1.0);

        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_VERIFY(current(window)->property("liveEditing").toBool());
        const qreal backLiveHeight = editor->property("contentHeight").toReal();
        QVERIFY2(qAbs(backLiveHeight - doc->size().height()) < 2.0,
                 qPrintable(QString("backLive=%1 doc=%2").arg(backLiveHeight).arg(doc->size().height())));
        QVERIFY(qAbs(backLiveHeight - liveHeight) < 2.0);
        const QRectF liveCaret = editor->property("cursorRectangle").toRectF();
        const qreal liveY = editPage->property("contentY").toReal();
        QVERIFY(editor->y() + liveCaret.top() >= liveY - 1.0
                && editor->y() + liveCaret.bottom() <= liveY + editPage->height() + 1.0);

        // M3: Dual Markdown tabs + Ctrl+U does not desync background tab; switching back syncs font,
        // highlighting, and viewport anchor.
        const auto tabBPath = s.dir.filePath("tabB.md");
        QByteArray tabBMd;
        for (int i = 0; i < 120; ++i)
            tabBMd += "## Heading " + QByteArray::number(i) + "\n\nParagraph **word** " + QByteArray::number(i) + "\n\n";
        QVERIFY(write(tabBPath, tabBMd));
        QVERIFY(QMetaObject::invokeMethod(window, "openPath", Q_ARG(QString, tabBPath)));
        QTRY_COMPARE(backendOf(window)->path(), tabBPath);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(find(window, "editor") && find(window, "editor")->hasActiveFocus());
        auto *tabB = current(window);
        auto *tabBPage = find(window, "editPage");
        auto *tabBEditor = find(window, "editor");
        auto *tabBDoc = tabBEditor->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        tabBPage->setProperty("contentY", 1200.0);
        auto topBlockOf = [](QQuickItem *view, QQuickItem *field, QTextDocument *d) {
            int pos = -1;
            const qreal y = view->property("contentY").toReal() - field->y() + 36.0;
            QMetaObject::invokeMethod(field, "positionAt", Q_RETURN_ARG(int, pos),
                                      Q_ARG(double, field->property("leftPadding").toReal()), Q_ARG(double, y));
            return d->findBlock(pos).blockNumber();
        };
        const int anchorBlock = topBlockOf(tabBPage, tabBEditor, tabBDoc);
        QVERIFY(anchorBlock > 5);

        // Switch to tab A, toggle Ctrl+U -> background tab B must keep its own editorLive until resumed.
        QTest::keyClick(window, Qt::Key_1, Qt::ControlModifier);
        QTRY_COMPARE(backendOf(window)->path(), longPath);
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_VERIFY(!current(window)->property("liveEditing").toBool());
        QVERIFY(tabB->property("editorLive").toBool());

        // Switch back to tab B -> resume() syncs editorLive, font, height, and restores viewport anchor.
        QTest::keyClick(window, Qt::Key_2, Qt::ControlModifier);
        QTRY_COMPARE(current(window), tabB);
        QTRY_VERIFY(!tabB->property("editorLive").toBool());
        QCOMPARE(tabBEditor->property("font").value<QFont>().family(), QString("monospace"));
        QVERIFY(qAbs(tabBEditor->property("contentHeight").toReal() - tabBDoc->size().height()) < 2.0);
        QVERIFY2(qAbs(topBlockOf(tabBPage, tabBEditor, tabBDoc) - anchorBlock) <= 2,
                 qPrintable(QString("got=%1 expected=%2").arg(topBlockOf(tabBPage, tabBEditor, tabBDoc)).arg(anchorBlock)));

        // Toggle back to Live before M2 and compact menu checks.
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_VERIFY(tabB->property("liveEditing").toBool());

        // M3: a tab left in reading mode returns to its caret after another tab switched the edit mode.
        const int caret = int(tabBDoc->toPlainText().indexOf("Paragraph **word** 60"));
        QVERIFY(caret > 0);
        tabBEditor->setProperty("cursorPosition", caret);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(!tabB->property("editing").toBool());
        QTest::keyClick(window, Qt::Key_1, Qt::ControlModifier);
        QTRY_COMPARE(backendOf(window)->path(), longPath);
        const bool wasLive = current(window)->property("liveEditing").toBool();
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_COMPARE(current(window)->property("liveEditing").toBool(), !wasLive);
        QTest::keyClick(window, Qt::Key_2, Qt::ControlModifier);
        QTRY_COMPARE(current(window), tabB);
        QVERIFY(tabB->property("editorLive").toBool() == wasLive);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(tabB->property("editing").toBool());
        QVERIFY(tabB->property("editorLive").toBool() != wasLive);
        QCOMPARE(tabBEditor->property("cursorPosition").toInt(), caret);
        if (!tabB->property("editorLive").toBool())
            QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_VERIFY(tabB->property("liveEditing").toBool());

        // M2: NoWrap + narrow window + mouse click expanding a long link keeps cursor horizontally in view.
        const auto widePath = s.dir.filePath("nowrap.md");
        const QByteArray wideMd =
            "# Top\n\n"
            "[short](https://example.org/very/long/path/" + QByteArray("segment/").repeated(16) + "end) tailword\n";
        QVERIFY(write(widePath, wideMd));
        QVERIFY(QMetaObject::invokeMethod(window, "openPath", Q_ARG(QString, widePath)));
        QTRY_COMPARE(backendOf(window)->path(), widePath);
        window->resize(420, 460);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(find(window, "editor") && find(window, "editor")->hasActiveFocus());
        auto *widePage = find(window, "editPage");
        auto *wideEditor = find(window, "editor");
        auto *wideDoc = wideEditor->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        QTest::keyClick(window, Qt::Key_Z, Qt::AltModifier); // Switch to NoWrap
        QTRY_COMPARE(wideEditor->property("wrapMode").toInt(), int(QTextOption::NoWrap));
        QTest::keyClick(window, Qt::Key_Home, Qt::ControlModifier);
        const int tailPos = wideDoc->toPlainText().indexOf("tailword");
        QVERIFY(tailPos > 0);
        QRectF foldedRect;
        QVERIFY(QMetaObject::invokeMethod(wideEditor, "positionToRectangle", Q_RETURN_ARG(QRectF, foldedRect),
                                          Q_ARG(int, tailPos + 2)));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, wideEditor->mapToScene(foldedRect.center()).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(widePage->property("contentX").toReal() > 100.0,
                                 QGuiApplication::styleHints()->mouseDoubleClickInterval() + 600);
        const QRectF expandedCaret = wideEditor->property("cursorRectangle").toRectF();
        const qreal viewX = widePage->property("contentX").toReal();
        QVERIFY2(expandedCaret.x() >= viewX && expandedCaret.x() + expandedCaret.width() <= viewX + widePage->width() + 2.0,
                 qPrintable(QString("caretX=%1 viewX=%2 width=%3").arg(expandedCaret.x()).arg(viewX).arg(widePage->width())));

        // Compact window overflow menu (moreSourceMode) toggles Live <-> Plain cleanly.
        window->resize(340, 360);
        auto *sourceBtn = find(window, "sourceMode");
        QTRY_VERIFY(sourceBtn && !sourceBtn->isVisible());
        auto *more = find(window, "more");
        QVERIFY(more && more->isVisible());
        // The toolbar lays out a frame after the window shrinks.
        QTRY_VERIFY(more->mapToScene(more->boundingRect().center()).x() < window->width());
        clickItem(window, more);
        auto *menu = more->property("menu").value<QObject *>();
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        auto *moreSource = menu->findChild<QObject *>("moreSourceMode");
        QVERIFY(moreSource && !moreSource->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(moreSource, "click"));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTRY_VERIFY(!current(window)->property("liveEditing").toBool());
        clickItem(window, more);
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(moreSource->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(moreSource, "click"));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTRY_VERIFY(current(window)->property("liveEditing").toBool());

        QVERIFY2(s.warnings.isEmpty(), qPrintable(s.warnings.join('\n')));
    }
};

QTEST_MAIN(OmarkTests)
#include "omark_tests.moc"
