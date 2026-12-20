#include "backend.h"

#include <QTextDocument>

namespace {
// Keep a fingerprint rather than putting document excerpts into the recent-file list.
QString fingerprint(QStringView text, int start) {
    const auto sample = text.sliced(start).left(96);
    return QString::number(qHash(sample, 0), 16);
}
}

QVariantMap Backend::anchor(QQuickTextDocument *target, int pos) const {
    const QString text = target->textDocument()->toRawText();
    pos = qBound(0, pos, int(text.size()));
    const int start = pos ? text.lastIndexOf(QChar::ParagraphSeparator, pos - 1) + 1 : 0;
    return {{"pos", pos}, {"column", pos - start}, {"key", fingerprint(text, start)}};
}

int Backend::locate(QQuickTextDocument *target, const QVariantMap &anchor) const {
    // A saved source position can be restored without constructing the editor.
    const auto text = target ? target->textDocument()->toRawText() : editorText().replace('\n', QChar::ParagraphSeparator);
    const int pos = qBound(0, anchor.value("pos").toInt(), int(text.size()));
    const int column = qBound(0, anchor.value("column").toInt(), pos);
    const auto key = anchor.value("key").toString();
    if (key.isEmpty() || fingerprint(text, pos - column) == key) return pos;
    int nearest = -1;
    for (int i = 0;;) {
        if (fingerprint(text, i) == key && (nearest < 0 || qAbs(i + column - pos) < qAbs(nearest - pos)))
            nearest = i + column;
        if (nearest >= 0 && i + column >= pos) break;
        const auto end = text.indexOf(QChar::ParagraphSeparator, i);
        if (end < 0) break;
        i = end + 1;
    }
    return nearest < 0 ? pos : qMin(nearest, int(text.size()));
}
