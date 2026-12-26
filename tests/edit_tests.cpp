#include <QAbstractTextDocumentLayout>
#include <QRandomGenerator>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextLayout>
#include <QtTest>

#include "sourceedit.h"

namespace {

const QVariantMap colors{{"foreground", QColor("#e6e6e9")}, {"accent", QColor("#ffd60a")},
                         {"green", QColor("#9ece6a")},      {"blue", QColor("#7aa2f7")}};

// Text marks the cursor with | or a selection with [ and ]; returns the same
// notation after the key, or "unhandled".
QString press(const QString &marked, int key, int modifiers = Qt::NoModifier) {
    QString text = marked;
    const int bar = text.indexOf('|');
    int anchor = bar, position = bar;
    if (bar >= 0) {
        text.remove(bar, 1);
    } else {
        anchor = text.indexOf('[');
        text.remove(anchor, 1);
        position = text.indexOf(']');
        text.remove(position, 1);
    }
    QTextDocument doc(text);
    SourceEdit highlighter(&doc, colors);
    QTextCursor cursor(&doc);
    cursor.setPosition(anchor);
    cursor.setPosition(position, QTextCursor::KeepAnchor);
    if (!SourceEdit::key(cursor, key, modifiers))
        return "unhandled";
    QString out = doc.toPlainText();
    if (!cursor.hasSelection())
        return out.insert(cursor.position(), '|');
    out.insert(cursor.selectionEnd(), ']');
    return out.insert(cursor.selectionStart(), '[');
}

QTextCharFormat formatAt(const QTextDocument &doc, int line, int column) {
    for (const auto &range : doc.findBlockByNumber(line).layout()->formats())
        if (column >= range.start && column < range.start + range.length)
            return range.format;
    return {};
}

bool hiddenAt(const QTextDocument &doc, int line, int column) {
    const auto fmt = formatAt(doc, line, column);
    return fmt.foreground().color() == Qt::transparent && qAbs(fmt.fontPointSize() - 0.1) < 0.01;
}

// First line whose state or formats differ from highlighting the same text afresh, or -1.
int staleLine(const QTextDocument &doc) {
    QTextDocument fresh(doc.toPlainText());
    fresh.documentLayout();
    SourceEdit highlighter(&fresh, colors, QStringLiteral("markdown"), true);
    for (auto a = doc.firstBlock(), b = fresh.firstBlock(); a.isValid(); a = a.next(), b = b.next())
        if (a.userState() != b.userState() || a.layout()->formats() != b.layout()->formats())
            return a.blockNumber();
    return -1;
}

} // namespace

class EditTests : public QObject {
    Q_OBJECT

private slots:
    void keys_data() {
        QTest::addColumn<QString>("before");
        QTest::addColumn<int>("key");
        QTest::addColumn<int>("modifiers");
        QTest::addColumn<QString>("after");
        const int none = Qt::NoModifier, ctrl = Qt::ControlModifier;
        QTest::newRow("bullet") << "- a|" << +Qt::Key_Return << none << "- a\n- |";
        QTest::newRow("enter key") << "* a|" << +Qt::Key_Enter << int(Qt::KeypadModifier) << "* a\n* |";
        QTest::newRow("splits line") << "- ab|cd" << +Qt::Key_Return << none << "- ab\n- |cd";
        QTest::newRow("ordered") << "  9) a|" << +Qt::Key_Return << none << "  9) a\n  10) |";
        QTest::newRow("task") << "- [x] done|" << +Qt::Key_Return << none << "- [x] done\n- [ ] |";
        QTest::newRow("quote") << "> a|" << +Qt::Key_Return << none << "> a\n> |";
        QTest::newRow("quoted list") << "> 1. a|" << +Qt::Key_Return << none << "> 1. a\n> 2. |";
        QTest::newRow("indent") << "    code|" << +Qt::Key_Return << none << "    code\n    |";
        QTest::newRow("plain") << "text|" << +Qt::Key_Return << none << "unhandled";
        QTest::newRow("in prefix") << "|- a" << +Qt::Key_Return << none << "unhandled";
        QTest::newRow("shift return") << "- a|" << +Qt::Key_Return << int(Qt::ShiftModifier) << "unhandled";
        QTest::newRow("exit item") << "a\n  - |" << +Qt::Key_Return << none << "a\n|";
        QTest::newRow("exit task") << "- [ ] |" << +Qt::Key_Return << none << "|";
        QTest::newRow("exit quoted item") << "> - |" << +Qt::Key_Return << none << ">|";
        QTest::newRow("exit quote level") << ">> |" << +Qt::Key_Return << none << ">|";
        QTest::newRow("fence") << "```\n  - a|\n```" << +Qt::Key_Return << none << "```\n  - a\n  |\n```";
        QTest::newRow("code task") << "# T\n    - [x]|" << +Qt::Key_Return << none << "# T\n    - [x]\n    |";
        QTest::newRow("code quote") << "a\n\n    >|" << +Qt::Key_Return << none << "a\n\n    >\n    |";
        QTest::newRow("code ordered") << "# T\n    1. a|" << +Qt::Key_Return << none << "# T\n    1. a\n    |";
        QTest::newRow("nested after blank") << "- parent\n\n    - a|" << +Qt::Key_Return << none
                                            << "- parent\n\n    - a\n    - |";

        QTest::newRow("tab item") << "- a|" << +Qt::Key_Tab << none << "    - a|";
        QTest::newRow("tab text") << "a|b" << +Qt::Key_Tab << none << "a    |b";
        QTest::newRow("tab lines") << "[a\n\nb]\nc" << +Qt::Key_Tab << none << "[    a\n\n    b]\nc";
        QTest::newRow("tab stops at line start") << "[a\n]b" << +Qt::Key_Tab << none << "[    a]\nb";
        QTest::newRow("backtab") << "      a|" << +Qt::Key_Backtab << int(Qt::ShiftModifier) << "  a|";
        QTest::newRow("backtab lines") << "[  a\n\tb\nc]" << +Qt::Key_Backtab << int(Qt::ShiftModifier) << "[a\nb\nc]";

        QTest::newRow("bold") << "a [b] c" << +Qt::Key_B << ctrl << "a **[b]** c";
        QTest::newRow("unbold") << "a **[b]** c" << +Qt::Key_B << ctrl << "a [b] c";
        QTest::newRow("unbold inside") << "[**b**]" << +Qt::Key_B << ctrl << "[b]";
        QTest::newRow("empty bold") << "a|" << +Qt::Key_B << ctrl << "a**|**";
        QTest::newRow("italic") << "[b]" << +Qt::Key_I << ctrl << "*[b]*";
        QTest::newRow("italic in bold") << "**[b]**" << +Qt::Key_I << ctrl << "***[b]***";
        QTest::newRow("unitalic in both") << "***[b]***" << +Qt::Key_I << ctrl << "**[b]**";
        QTest::newRow("code") << "[x]" << +Qt::Key_QuoteLeft << ctrl << "`[x]`";
        QTest::newRow("uncode") << "`[x]`" << +Qt::Key_QuoteLeft << ctrl << "[x]";
        QTest::newRow("multi block") << "[a\nb]" << +Qt::Key_B << ctrl << "unhandled";
        QTest::newRow("link") << "[text]" << +Qt::Key_K << ctrl << "[text](|)";
        QTest::newRow("link url") << "[https://a.b/c]" << +Qt::Key_K << ctrl << "[|](https://a.b/c)";
        QTest::newRow("empty link") << "|" << +Qt::Key_K << ctrl << "[|]()";
        QTest::newRow("other") << "a|" << +Qt::Key_A << none << "unhandled";
    }

    void keys() {
        QFETCH(QString, before);
        QFETCH(int, key);
        QFETCH(int, modifiers);
        QFETCH(QString, after);
        QCOMPARE(press(before, key, modifiers), after);
    }

    void batchHighlightLayout() {
        QTextDocument doc(QString("## 标题\n正文含 **重点** 与 `code`\n").repeated(500));
        doc.setTextWidth(360);
        doc.setModified(false);
        QSignalSpy updates(doc.documentLayout(), &QAbstractTextDocumentLayout::update);
        SourceEdit highlighter(&doc, colors);
        QVERIFY(doc.isLayoutEnabled());
        QVERIFY(!doc.isModified());
        QVERIFY(doc.size().height() > 10000);
        QCOMPARE(formatAt(doc, 998, 3).fontWeight(), int(QFont::Bold));
        QVERIFY2(updates.size() < 10, qPrintable(QString::number(updates.size())));
    }

    void textHighlight() {
        QTextDocument doc("# comment\n[main]\nname = value\n" + QString(4097, '1'));
        SourceEdit highlighter(&doc, colors, "ini");
        QCOMPARE(formatAt(doc, 2, 7).foreground().color(), QColor("#9ece6a"));
        highlighter.setLanguage("txt");
        QVERIFY(doc.firstBlock().layout()->formats().isEmpty());
        QVERIFY(doc.findBlockByNumber(2).layout()->formats().isEmpty());
        highlighter.setLanguage("json");
        QVERIFY(doc.lastBlock().layout()->formats().isEmpty());
        doc.setPlainText("\"title\"\n" + QString(100000, '1'));
        highlighter.rehighlight();
        QVERIFY(doc.firstBlock().layout()->formats().isEmpty());
    }

    void highlight() {
        QTextDocument doc("# Title\n- [ ] **b** *i* `c` [t](u)\n````js\n# not\n```\n````\n> q\n---");
        doc.documentLayout(); // Without a layout the document announces no edits, as in an editor it would.
        SourceEdit highlighter(&doc, colors);
        const auto ink = [&](int line, int column) { return formatAt(doc, line, column).foreground().color(); };
        QCOMPARE(ink(0, 0), QColor("#ffd60a"));
        QCOMPARE(formatAt(doc, 0, 3).fontWeight(), int(QFont::Bold));
        QCOMPARE(ink(1, 0), QColor("#ffd60a"));
        QCOMPARE(ink(1, 2), QColor("#ffd60a"));
        QCOMPARE(formatAt(doc, 1, 8).fontWeight(), int(QFont::Bold));
        QVERIFY(formatAt(doc, 1, 13).fontItalic());
        const auto code = ink(1, 17);
        QVERIFY(code.red() > 0x9e && code.red() < 0xe6);
        QVERIFY(code.green() > code.red());
        QCOMPARE(ink(1, 21), QColor("#7aa2f7"));
        QCOMPARE(ink(1, 24).rgb(), QColor("#e6e6e9").rgb());
        QVERIFY(ink(1, 24).alphaF() < 1);
        // A shorter fence doesn't close a longer one, and Markdown inside is code.
        QCOMPARE(ink(3, 0), code);
        QCOMPARE(ink(4, 0), code);
        QCOMPARE(doc.findBlockByNumber(4).userState(), 8);
        QCOMPARE(doc.findBlockByNumber(5).userState(), 0);
        QCOMPARE(ink(6, 0), QColor("#ffd60a"));
        QVERIFY(ink(7, 0).alphaF() < 1);

        // Closing the fence later rehighlights the rest incrementally.
        QTextCursor(doc.findBlockByNumber(5)).insertText("x");
        QCOMPARE(ink(6, 0), code);
        highlighter.setColors({{"foreground", QColor("white")}, {"green", QColor("red")}});
        QCOMPARE(ink(6, 0).red(), 255);
        QCOMPARE(ink(6, 0).green(), 128);
    }

    void inlineScannerGuards() {
        QTextDocument doc(
            "foo__bar and baz__qux and a__init__b and __bold__\n"
            "`a**b` 普通文字 `c**d` and $a_1 + b_2$\n"
            "$5 和 **重点** $10\n"
            "\\*escaped\\* and foo_bar_baz and _italic_\n"
            "***both*** and **bold *inner*** and ***head* tail**\n");
        doc.documentLayout();
        SourceEdit highlighter(&doc, colors);
        const auto weight = [&](int line, int col) { return formatAt(doc, line, col).fontWeight(); };
        const auto italic = [&](int line, int col) { return formatAt(doc, line, col).fontItalic(); };

        // Word-boundary check prevents intraword __ from bolding, while real __bold__ still bolds.
        QVERIFY(weight(0, 5) < int(QFont::Bold));  // 'b' in foo__bar
        QVERIFY(weight(0, 10) < int(QFont::Bold)); // 'n' in and
        QVERIFY(weight(0, 29) < int(QFont::Bold)); // 'i' in a__init__b
        QCOMPARE(weight(0, 43), int(QFont::Bold)); // 'b' in __bold__

        // Inline code and math spans protect inner markers from leaking emphasis.
        QVERIFY(weight(1, 8) < int(QFont::Bold));  // '普' between `a**b` and `c**d`
        QVERIFY(!italic(1, 29));                   // '1' inside $a_1 + b_2$

        // Currency "$5 ... $10" is not math, so **重点** inside is still bolded.
        QCOMPARE(weight(2, 7), int(QFont::Bold));  // '重' in **重点**

        // Backslash escapes and intraword underscores do not italicize; real _italic_ does.
        QVERIFY(!italic(3, 3));                    // 's' in \*escaped\*
        QVERIFY(!italic(3, 21));                   // 'b' in foo_bar_baz
        QVERIFY(italic(3, 34));                    // 'i' in _italic_

        // Combined bold+italic forms work cleanly.
        QCOMPARE(weight(4, 3), int(QFont::Bold));
        QVERIFY(italic(4, 3));
        QCOMPARE(weight(4, 17), int(QFont::Bold));
        QVERIFY(!italic(4, 17));
        QCOMPARE(weight(4, 23), int(QFont::Bold));
        QVERIFY(italic(4, 23));
        QCOMPARE(weight(4, 39), int(QFont::Bold));
        QVERIFY(italic(4, 39));
        QCOMPARE(weight(4, 46), int(QFont::Bold));
        QVERIFY(!italic(4, 46));
    }

    void frontmatterStates() {
        QTextDocument closed("---\ntitle: Demo\n---\n# Heading\n");
        closed.documentLayout();
        SourceEdit hlClosed(&closed, colors);
        QCOMPARE(closed.findBlockByNumber(0).userState(), -2);
        QCOMPARE(closed.findBlockByNumber(1).userState(), -2);
        QCOMPARE(closed.findBlockByNumber(2).userState(), 0);
        QCOMPARE(formatAt(closed, 3, 2).fontWeight(), int(QFont::Bold));

        QTextDocument dotClosed("---\ntitle: Demo\n...\n# Heading\n");
        dotClosed.documentLayout();
        SourceEdit hlDot(&dotClosed, colors);
        QCOMPARE(dotClosed.findBlockByNumber(0).userState(), -2);
        QCOMPARE(dotClosed.findBlockByNumber(2).userState(), 0);
        QCOMPARE(formatAt(dotClosed, 3, 2).fontWeight(), int(QFont::Bold));

        // Unclosed leading "---" must not swallow the rest of the document.
        QTextDocument unclosed("---\n# Heading\n**bold**\n");
        unclosed.documentLayout();
        SourceEdit hlUnclosed(&unclosed, colors);
        QCOMPARE(unclosed.findBlockByNumber(0).userState(), -4);
        QCOMPARE(formatAt(unclosed, 1, 2).fontWeight(), int(QFont::Bold));
        QCOMPARE(formatAt(unclosed, 2, 2).fontWeight(), int(QFont::Bold));
    }

    void livePreviewHighlighting() {
        const QVariantMap palette{
            {"background", QColor("#1a1b26")}, {"foreground", QColor("#e6e6e9")},
            {"accent", QColor("#ffd60a")},     {"green", QColor("#9ece6a")},
            {"blue", QColor("#7aa2f7")},       {"magenta", QColor("#bb9af7")},
            {"cyan", QColor("#7dcfff")},       {"orange", QColor("#ff9e64")},
        };
        const QString text =
            "# H1\n"
            "## H2\n"
            "### H3\n"
            "#### H4\n"
            "Text **bold** *em* ~~del~~ `code` [x](a_(b)) ![alt](pic.png)\n"
            "> quote\n"
            "| a | **b** |\n"
            "```cpp\n"
            "int v = 42;\n"
            "```\n"
            "## \n"
            "> \n";
        QTextDocument doc;
        doc.documentLayout();
        QFont baseFont;
        baseFont.setPixelSize(18);
        doc.setDefaultFont(baseFont);
        const QColor surface("#292a36");
        const QColor link("#89b4fa");
        SourceEdit hl(&doc, palette, QStringLiteral("markdown"), true, surface, link);
        doc.setPlainText(text);
        doc.setModified(false);
        // Make one edit so undo stack is populated, then verify active-block switches keep undo intact.
        QTextCursor c(&doc);
        c.movePosition(QTextCursor::End);
        c.insertText("z");
        QVERIFY(doc.isUndoAvailable());
        doc.setModified(false);
        const QString snapshot = doc.toPlainText();

        auto isHidden = [&](int line, int col) {
            const auto fmt = formatAt(doc, line, col);
            return fmt.foreground().color() == Qt::transparent && qAbs(fmt.fontPointSize() - 0.1) < 0.01;
        };

        // Headings use FontSizeAdjustment (scaling with defaultFont) and fold "# " when inactive.
        QCOMPARE(formatAt(doc, 0, 2).intProperty(QTextFormat::FontSizeAdjustment), 3);
        QCOMPARE(formatAt(doc, 1, 3).intProperty(QTextFormat::FontSizeAdjustment), 2);
        QCOMPARE(formatAt(doc, 2, 4).intProperty(QTextFormat::FontSizeAdjustment), 1);
        QCOMPARE(formatAt(doc, 3, 5).intProperty(QTextFormat::FontSizeAdjustment), 0);
        QCOMPARE(formatAt(doc, 0, 2).fontWeight(), int(QFont::Bold));
        QVERIFY(!formatAt(doc, 0, 2).hasProperty(QTextFormat::FontPointSize));
        QVERIFY(isHidden(0, 0));
        QVERIFY(isHidden(0, 1));

        // Inactive inline line folds delimiters, styles link with nested parens, never folds images.
        QVERIFY(isHidden(4, 5));   // '**' before bold
        QCOMPARE(formatAt(doc, 4, 7).fontWeight(), int(QFont::Bold));
        QVERIFY(isHidden(4, 14));  // '*' before em
        QVERIFY(formatAt(doc, 4, 15).fontItalic());
        QVERIFY(isHidden(4, 19));  // '~~' before del
        QVERIFY(formatAt(doc, 4, 21).fontStrikeOut());
        QVERIFY(isHidden(4, 27));  // '`' before code
        QCOMPARE(formatAt(doc, 4, 28).background().color(), surface);
        QVERIFY(formatAt(doc, 4, 28).fontFixedPitch());
        QVERIFY(isHidden(4, 34));  // '[' of [x](a_(b))
        QCOMPARE(formatAt(doc, 4, 35).foreground().color(), link);
        QVERIFY(formatAt(doc, 4, 35).fontUnderline());
        QVERIFY(isHidden(4, 36));  // ']('
        QVERIFY(isHidden(4, 43));  // outer ')' of [x](a_(b))
        // Image ![alt](pic.png) must NOT fold.
        QVERIFY(!isHidden(4, 45));
        QVERIFY(!isHidden(4, 51));
        QCOMPARE(formatAt(doc, 4, 47).foreground().color(), link);

        // Quote prefix folds when inactive and has body; empty heading/quote never fold.
        QVERIFY(isHidden(5, 0));
        QVERIFY(!isHidden(10, 0));
        QVERIFY(!isHidden(11, 0));

        // Table row uses monospace with FontSizeAdjustment -1 while keeping inline bold.
        QVERIFY(formatAt(doc, 6, 0).fontFixedPitch());
        QCOMPARE(formatAt(doc, 6, 0).intProperty(QTextFormat::FontSizeAdjustment), -1);
        QCOMPARE(formatAt(doc, 6, 8).fontWeight(), int(QFont::Bold));
        QVERIFY(isHidden(6, 6));

        // Fenced code in Live mode uses monospace + real language syntax highlighting.
        QVERIFY(formatAt(doc, 8, 0).fontFixedPitch());
        QCOMPARE(formatAt(doc, 8, 0).foreground().color(), QColor("#bb9af7")); // "int" -> magenta
        QCOMPARE(formatAt(doc, 8, 8).foreground().color(), QColor("#ff9e64")); // "42" -> orange

        // Switching active block reveals delimiters on the new block and folds the old block
        // without changing text, modified state, or undo history.
        QVERIFY(hl.setActiveBlock(4));
        QVERIFY(!hl.setActiveBlock(4)); // Same block is a no-op returning false.
        QVERIFY(!isHidden(4, 5));
        QVERIFY(!isHidden(4, 34));
        QVERIFY(!isHidden(4, 27));
        QCOMPARE(doc.toPlainText(), snapshot);
        QVERIFY(!doc.isModified());
        QVERIFY(doc.isUndoAvailable());

        QVERIFY(hl.setActiveBlock(0));
        QVERIFY(isHidden(4, 5));
        QVERIFY(!isHidden(0, 0));
        QCOMPARE(formatAt(doc, 0, 0).foreground().color(), QColor("#ffd60a"));
        QCOMPARE(doc.toPlainText(), snapshot);
        QVERIFY(!doc.isModified());

        // Toggling live mode via refresh() preserves modified=false and undo stack.
        hl.setLive(false);
        hl.setLive(true);
        QVERIFY(!doc.isModified());
        QVERIFY(doc.isUndoAvailable());
        doc.undo();
        QCOMPARE(doc.toPlainText(), text);
        doc.redo();
        QCOMPARE(doc.toPlainText(), snapshot);
    }

    void commonMarkLinkAndFlankingAndIndentedGuards() {
        const QVariantMap palette{
            {"background", QColor("#1a1b26")}, {"foreground", QColor("#e6e6e9")},
            {"accent", QColor("#ffd60a")},     {"green", QColor("#9ece6a")},
            {"blue", QColor("#7aa2f7")},
        };
        const QString text =
            "[TODO](fix before release)\n"
            "[x](url \"(\") do not delete) done\n"
            "[link](<foo)bar>)\n"
            "[a [b] c](url)\n"
            "foo*.md bar*.md and foo**.txt and bar**.txt\n"
            "把**温度**写进 **“重点”** 中文**“重点”**中文\n"
            "\n"
            "    > out.txt\n"
            "    printf(\"[key](value)\")\n"
            "    **a**\n"
            "\n"
            "- item\n"
            "    - **nested**\n"
            "para\n"
            "    > not quote\n";
        QTextDocument doc;
        doc.documentLayout();
        SourceEdit hl(&doc, palette, QStringLiteral("markdown"), true);
        doc.setPlainText(text);

        auto isHidden = [&](int line, int col) {
            const auto fmt = formatAt(doc, line, col);
            return fmt.foreground().color() == Qt::transparent && qAbs(fmt.fontPointSize() - 0.1) < 0.01;
        };

        // H2: "[TODO](fix before release)" is plain text, never folded.
        QVERIFY(!isHidden(0, 0));
        QVERIFY(!isHidden(0, 6));

        // H2: Quoted "(" inside link title closes cleanly; trailing text stays visible.
        QVERIFY(isHidden(1, 0));   // '['
        QCOMPARE(formatAt(doc, 1, 1).foreground().color(), QColor("#7aa2f7"));
        QVERIFY(isHidden(1, 2));   // ']('
        QVERIFY(isHidden(1, 11));  // closing ')' of link
        QVERIFY(!isHidden(1, 13)); // 'd' in "do not delete) done"
        QVERIFY(!isHidden(1, 26)); // ')' in "delete)"

        // H2: Pointy-bracket destination allows ')' inside <...>.
        QVERIFY(isHidden(2, 0));
        QCOMPARE(formatAt(doc, 2, 1).foreground().color(), QColor("#7aa2f7"));
        QVERIFY(isHidden(2, 5));
        QVERIFY(isHidden(2, 16));

        // H2: Balanced nested brackets inside link label.
        QVERIFY(isHidden(3, 0));
        QCOMPARE(formatAt(doc, 3, 4).foreground().color(), QColor("#7aa2f7"));
        QVERIFY(isHidden(3, 8));
        QVERIFY(isHidden(3, 13));

        // M4: Flanking check rejects foo*.md bar*.md and foo**.txt bar**.txt.
        QVERIFY(!formatAt(doc, 4, 4).fontItalic());
        QVERIFY(!isHidden(4, 3));
        QVERIFY(formatAt(doc, 4, 25).fontWeight() < int(QFont::Bold));
        QVERIFY(!isHidden(4, 23));

        // M4: Valid Chinese bold and Chinese quotes remain bold and fold cleanly.
        QVERIFY(isHidden(5, 1));
        QCOMPARE(formatAt(doc, 5, 3).fontWeight(), int(QFont::Bold));
        QCOMPARE(formatAt(doc, 5, 13).fontWeight(), int(QFont::Bold));
        QVERIFY(isHidden(5, 21));
        QCOMPARE(formatAt(doc, 5, 24).fontWeight(), int(QFont::Bold));

        // M5: Indented code blocks after blank line use state -3 and never fold Markdown syntax.
        QCOMPARE(doc.findBlockByNumber(7).userState(), -3);
        QCOMPARE(doc.findBlockByNumber(8).userState(), -3);
        QCOMPARE(doc.findBlockByNumber(9).userState(), -3);
        QVERIFY(formatAt(doc, 7, 4).fontFixedPitch());
        QVERIFY(!isHidden(7, 4));  // '>'
        QVERIFY(!isHidden(8, 12)); // '['
        QVERIFY(!isHidden(9, 4));  // '**'

        // M5: Nested list directly under a list item is NOT an indented code block.
        QCOMPARE(doc.findBlockByNumber(12).userState(), -5);
        QVERIFY(isHidden(12, 6));
        QCOMPARE(formatAt(doc, 12, 8).fontWeight(), int(QFont::Bold));

        // M5: 4-space indented '>' directly after paragraph is neither quote nor folded.
        QCOMPARE(doc.findBlockByNumber(14).userState(), 0);
        QVERIFY(!isHidden(14, 4));
        QVERIFY(formatAt(doc, 14, 4).foreground().color() != QColor("#ffd60a"));
    }

    void frontmatterIncrementalEdits() {
        QTextDocument doc("---\ntitle: Demo\n---\n# Heading\n");
        doc.documentLayout();
        SourceEdit hl(&doc, colors);
        QCOMPARE(doc.findBlockByNumber(0).userState(), -2);
        QCOMPARE(doc.findBlockByNumber(1).userState(), -2);
        QCOMPARE(doc.findBlockByNumber(2).userState(), 0);
        QCOMPARE(formatAt(doc, 3, 2).fontWeight(), int(QFont::Bold));

        // Removing one '-' breaks closing delimiter -> block 0 drops out of frontmatter.
        QTextCursor c(&doc);
        c.setPosition(doc.findBlockByNumber(2).position() + 2);
        c.deleteChar();
        QCOMPARE(doc.findBlockByNumber(0).userState(), -4);
        QCOMPARE(doc.findBlockByNumber(1).userState(), 0);
        QCOMPARE(doc.findBlockByNumber(2).userState(), 0);
        QCOMPARE(formatAt(doc, 3, 2).fontWeight(), int(QFont::Bold));

        // Restoring '-' restores frontmatter identically to fresh load.
        c.setPosition(doc.findBlockByNumber(2).position() + 2);
        c.insertText("-");
        QCOMPARE(doc.findBlockByNumber(0).userState(), -2);
        QCOMPARE(doc.findBlockByNumber(1).userState(), -2);
        QCOMPARE(doc.findBlockByNumber(2).userState(), 0);
        QCOMPARE(formatAt(doc, 3, 2).fontWeight(), int(QFont::Bold));

        // Undoing twice walks back cleanly through both states.
        doc.undo();
        QCOMPARE(doc.findBlockByNumber(0).userState(), -4);
        doc.undo();
        QCOMPARE(doc.findBlockByNumber(0).userState(), -2);
        QCOMPARE(doc.findBlockByNumber(1).userState(), -2);
        QCOMPARE(doc.findBlockByNumber(2).userState(), 0);

        // Frontmatter longer than 128 lines is still detected cleanly.
        QString longFm = "---\n";
        for (int i = 0; i < 140; ++i)
            longFm += QString("k%1: v%1\n").arg(i);
        longFm += "---\n# Body\n";
        doc.setPlainText(longFm);
        QCOMPARE(doc.findBlockByNumber(0).userState(), -2);
        QCOMPARE(doc.findBlockByNumber(140).userState(), -2);
        QCOMPARE(doc.findBlockByNumber(141).userState(), 0);
        QCOMPARE(formatAt(doc, 142, 2).fontWeight(), int(QFont::Bold));
    }

    void unclosedFrontmatterEdits() {
        QTextDocument doc("---\ntitle: Demo\nend\n# Heading\n" + QString("text\n").repeated(200));
        doc.documentLayout();
        SourceEdit hl(&doc, colors, QStringLiteral("markdown"), true);
        const auto state = [&](int line) { return doc.findBlockByNumber(line).userState(); };
        QTextCursor c(&doc);

        // Typing at the end closes nothing, until the text typed is a closing line.
        c.movePosition(QTextCursor::End);
        c.insertText("tail");
        QCOMPARE(state(0), -4);
        c.insertText("\n--");
        QCOMPARE(state(0), -4);
        c.insertText("-");
        QCOMPARE(state(0), -2);
        QCOMPARE(state(203), -2);
        QCOMPARE(doc.lastBlock().userState(), 0);
        QCOMPARE(staleLine(doc), -1);
        c.deletePreviousChar();
        QCOMPARE(state(0), -4);
        QCOMPARE(staleLine(doc), -1);

        // The first closing line of a multi-line paste wins; later text is Markdown again.
        c.setPosition(doc.findBlockByNumber(2).position());
        c.insertText("a: 1\n...\n---\n");
        QCOMPARE(state(0), -2);
        QCOMPARE(state(2), -2);
        QCOMPARE(state(3), 0);
        QCOMPARE(formatAt(doc, 6, 2).fontWeight(), int(QFont::Bold));
        QCOMPARE(staleLine(doc), -1);
        // Edits after the closing line leave it alone.
        c.movePosition(QTextCursor::End);
        c.insertText("\n---\n");
        QCOMPARE(state(3), 0);
        QCOMPARE(staleLine(doc), -1);
        doc.undo();
        doc.undo();
        QCOMPARE(state(0), -4);
        QCOMPARE(staleLine(doc), -1);
        doc.redo();
        QCOMPARE(state(3), 0);
        QCOMPARE(staleLine(doc), -1);
        // Breaking the opening line drops it.
        c.setPosition(0);
        c.insertText("x");
        QCOMPARE(state(0), 0);
        QCOMPARE(staleLine(doc), -1);
    }

    void indentedCodeStates() {
        QTextDocument doc("intro\n\n    [key](value)\n    **more**");
        doc.documentLayout();
        SourceEdit hl(&doc, colors, QStringLiteral("markdown"), true);
        const auto states = [&] {
            QList<int> out;
            for (auto b = doc.firstBlock(); b.isValid(); b = b.next())
                out << b.userState();
            return out;
        };
        const QList<int> code{0, -4, -3, -3}, paragraph{0, 0, 0, 0};
        QCOMPARE(states(), code);
        QVERIFY(!hiddenAt(doc, 2, 4) && !hiddenAt(doc, 3, 4));
        // Text on the blank line turns the code below into a paragraph, and back.
        QTextCursor c(doc.findBlockByNumber(1));
        c.insertText("text");
        QCOMPARE(states(), paragraph);
        QVERIFY(hiddenAt(doc, 2, 4) && hiddenAt(doc, 3, 4));
        QCOMPARE(staleLine(doc), -1);
        doc.undo();
        QCOMPARE(states(), code);
        QCOMPARE(staleLine(doc), -1);
        doc.redo();
        QCOMPARE(states(), paragraph);
        QCOMPARE(staleLine(doc), -1);

        // A heading can't continue into a paragraph, so code may follow it directly.
        doc.setPlainText("# Example\n    printf(\"[key](value)\")");
        QCOMPARE(states(), (QList<int>{-4, -3}));
        QVERIFY(!hiddenAt(doc, 1, 12));

        // A blank line doesn't end a list.
        doc.setPlainText("- parent\n\n    - **nested**\n\npara\n\n    **code**");
        QCOMPARE(states(), (QList<int>{-5, -6, -5, -6, 0, -4, -3}));
        QVERIFY(hiddenAt(doc, 2, 6));
        QCOMPARE(formatAt(doc, 2, 8).fontWeight(), int(QFont::Bold));
        QVERIFY(!hiddenAt(doc, 6, 4));
    }

    // Whatever the edits, incremental highlighting must match highlighting afresh.
    void incrementalMatchesFresh() {
        const QStringList pieces{"\n", "\n\n", "---", "\n---\n", "...", "# T\n", "- a\n", "1. b\n", "    **c**\n",
                                 "\t[k](v)\n", "  ", "    ", "```\n", "~~~", "> q\n", "para\n", "x", "***\n"};
        QRandomGenerator random(1);
        for (int round = 0; round < 60; ++round) {
            QTextDocument doc(round % 2 ? "---\nk: v\n" : "");
            doc.documentLayout();
            SourceEdit hl(&doc, colors, QStringLiteral("markdown"), true);
            for (int step = 0; step < 60; ++step) {
                const QString before = doc.toPlainText();
                const int action = random.bounded(10);
                QTextCursor c(&doc);
                c.setPosition(random.bounded(doc.characterCount()));
                if (action < 6) {
                    c.insertText(pieces[random.bounded(int(pieces.size()))]);
                } else if (action < 8) {
                    c.setPosition(qMin(c.position() + 1 + random.bounded(8), doc.characterCount() - 1),
                                  QTextCursor::KeepAnchor);
                    c.removeSelectedText();
                } else {
                    action == 8 ? doc.undo() : doc.redo();
                }
                const int line = staleLine(doc);
                QVERIFY2(line < 0, qPrintable(QString("round %1 step %2 line %3\nbefore:\n%4\nafter:\n%5")
                                                  .arg(round).arg(step).arg(line).arg(before, doc.toPlainText())));
            }
        }
    }

    void nestedLinks() {
        QTextDocument doc("[see [source](https://example.org)](archived)\n"
                          "[a [b] c](url)\n"
                          "[![alt](img.png)](https://example.org)\n");
        doc.documentLayout();
        SourceEdit hl(&doc, colors, QStringLiteral("markdown"), true);
        // Links can't nest: only the inner one folds, the outer brackets are text.
        const QString text = doc.firstBlock().text();
        const int inner = text.indexOf("[source"), label = inner + 1, innerEnd = text.indexOf(')');
        for (int i = 0; i < text.size(); ++i) {
            const bool folded = i == inner || (i >= label + 6 && i <= innerEnd);
            QVERIFY2(hiddenAt(doc, 0, i) == folded, qPrintable(QString::number(i)));
            QCOMPARE(formatAt(doc, 0, i).fontUnderline(), i >= label && i < label + 6);
        }

        QVERIFY(hiddenAt(doc, 1, 0) && hiddenAt(doc, 1, 8) && hiddenAt(doc, 1, 13));
        QVERIFY(formatAt(doc, 1, 4).fontUnderline());

        // An image inside a link keeps the link; the image's own syntax stays visible.
        QVERIFY(hiddenAt(doc, 2, 0) && hiddenAt(doc, 2, 17) && hiddenAt(doc, 2, 37));
        QVERIFY(!hiddenAt(doc, 2, 1) && !hiddenAt(doc, 2, 3) && !hiddenAt(doc, 2, 8));
        QVERIFY(formatAt(doc, 2, 3).fontUnderline());
    }
};

QTEST_MAIN(EditTests)
#include "edit_tests.moc"
