// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "../ui/intrangevalidator.h"
#include <QApplication>
#include <QKeyEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>
#include <iostream>

namespace {
int failures = 0;
void check(bool value, const char* description) {
    if (!value) {
        std::cerr << "FAIL " << description << '\n';
        ++failures;
    }
}

struct Fixture {
    QWidget window;
    QVBoxLayout layout{&window};
    QLineEdit editor;
    QLineEdit next;
    QSlider slider;
    int model = 60;
    int commits = 0;

    Fixture() {
        layout.addWidget(&editor);
        layout.addWidget(&next);
        layout.addWidget(&slider);
        editor.setValidator(new IntRangeValidator(0, 100, &editor));
        slider.setRange(0, 100);
        slider.setValue(model);
        editor.setText(QString::number(model));
        QObject::connect(&editor, &QLineEdit::editingFinished, &window, [this]() {
            ++commits;
            bool ok = false;
            const int value = editor.text().toInt(&ok);
            check(ok && value >= 0 && value <= 100, "commit receives a normalized value");
            QSignalBlocker blocker(&slider);
            slider.setValue(value);
            model = value;
        });
        QObject::connect(&slider, &QSlider::valueChanged, &window, [this](int value) {
            editor.setText(QString::number(value));
            model = value;
        });
        window.show();
        editor.setFocus();
        QApplication::processEvents();
    }

    void type(const QString& text) {
        editor.setFocus();
        QApplication::processEvents();
        editor.selectAll();
        // insert() follows QLineEdit's user-edit validation, unlike setText().
        editor.insert(text);
    }

    void enter() {
        QKeyEvent event(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(&editor, &event);
        QApplication::processEvents();
    }

    void blur() {
        next.setFocus();
        QApplication::processEvents();
    }

    void expect(int value, const char* description) {
        check(editor.text() == QString::number(value) && slider.value() == value && model == value,
              description);
    }
};
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    for (bool useEnter : {false, true}) {
        for (int input : {0, 60, 100, 101, 999}) {
            Fixture f;
            f.type(QString::number(input));
            if (useEnter) f.enter(); else f.blur();
            f.expect((std::min)(input, 100), "range commit synchronizes editor, slider and model");
            check(f.commits == 1, "Enter or focus loss commits once");
            if (useEnter) {
                f.blur();
                check(f.commits == 1, "focus loss after Enter does not duplicate the commit");
            }
        }
        Fixture f;
        f.type("");
        if (useEnter) f.enter(); else f.blur();
        f.expect(60, "empty input restores the previous committed value");
        check(f.commits == 1, "empty input is corrected before committing");
    }
    {
        Fixture f;
        f.slider.setValue(0);
        f.type("999"); f.enter();
        f.expect(100, "original regression: zero followed by 999 commits the upper bound");
    }
    {
        Fixture f;
        f.type("999");
        QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
        QApplication::sendEvent(&f.editor, &tab);
        QApplication::processEvents();
        f.expect(100, "Tab normalizes intermediate input before moving focus");
    }
    {
        Fixture f;
        f.type("75"); f.enter();
        f.type(""); f.blur();
        f.expect(75, "empty input restores the latest user commit");
        f.slider.setValue(42);
        f.type(""); f.enter();
        f.expect(42, "slider updates the fallback value");
        f.editor.setText("23"); // Loading another source's model.
        f.slider.setValue(23); f.model = 23;
        f.type("9"); f.type(""); f.blur();
        f.expect(23, "unfinished user input does not replace the source's committed value");
    }
    {
        Fixture f;
        f.type("1000"); f.blur();
        f.expect(60, "invalid four-digit paste is rejected without changing the model");
    }
    std::cout << "numericedit_tests: " << failures << " failures\n";
    return failures ? 1 : 0;
}
