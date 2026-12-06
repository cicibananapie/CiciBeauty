// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <algorithm>
#include <QIntValidator>
#include <QLineEdit>

// QLineEdit only emits editingFinished for acceptable input (or successful
// fixup). QIntValidator otherwise leaves values such as 999 in Intermediate.
class IntRangeValidator final : public QIntValidator {
public:
    IntRangeValidator(int minimum, int maximum, QLineEdit* editor)
        : QIntValidator(minimum, maximum, editor), lastValue_(minimum) {
        const auto rememberValue = [this, editor]() {
            bool ok = false;
            const int value = editor->text().toInt(&ok);
            if (ok && value >= bottom() && value <= top()) {
                lastValue_ = value;
            }
        };
        // Model/slider updates use setText(), which clears the modified flag.
        // Intermediate user edits must not replace the last committed value.
        QObject::connect(editor, &QLineEdit::textChanged, this, [editor, rememberValue]() {
            if (!editor->isModified()) {
                rememberValue();
            }
        });
        QObject::connect(editor, &QLineEdit::editingFinished, this, rememberValue);
    }

    void fixup(QString& input) const override {
        bool ok = false;
        const int value = input.toInt(&ok);
        input = QString::number(std::clamp(ok ? value : lastValue_, bottom(), top()));
    }

private:
    int lastValue_;
};
