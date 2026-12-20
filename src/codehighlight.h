#pragma once

#include <QVariantMap>

class QTextDocument;

void highlightCode(QTextDocument *doc, int start, int end, const QString &language, const QVariantMap &colors);
