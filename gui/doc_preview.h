// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SYNAPSE_KNOWLEDGE_GUI_DOC_PREVIEW_H
#define SYNAPSE_KNOWLEDGE_GUI_DOC_PREVIEW_H

#include <QString>
#include <QVector>

class QTextDocument;

struct DocumentPreviewBlock {
    QString kind;
    int level = 0;
    QString text;
    QString target;
    QString info;
};

struct DocumentPreview {
    QString title;
    QString sourceSha256;
    qint64 sourceBytes = 0;
    int warnings = 0;
    QVector<DocumentPreviewBlock> blocks;
};

void renderDocumentPreview(const DocumentPreview &preview, QTextDocument *document);

#endif
