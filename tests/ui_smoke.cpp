#define LPK_UI_TEST
#include "qt_main.cpp"

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    applyTheme(app);
    Window window;
    window.setObjectName("main");
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    app.processEvents();
    if (!window.grab().save("preview.png")) return 1;
    auto buttons = window.findChildren<QPushButton*>();
    for (int i : {2, 1}) {
        for (auto b : buttons)
            if (b->text().trimmed() == names[i]) b->click();
        app.processEvents();
        bool active = false;
        for (auto b : buttons)
            if (b->text().trimmed() == names[i] && b->isChecked()) active = true;
        if (!active) return 2;
        if (!window.grab().save(QString("preview%1.png").arg(i))) return 3;
    }
    if (argc < 2) return 0;
    const auto choices = window.findChildren<QRadioButton*>();
    if (choices.size() != 3) return 6;
    // Optional fresh destination for an internal-slot split integration test.
    const bool internal = argc == 3;
    if (internal && QFileInfo::exists(app.arguments().at(2))) return 7;
    int choice = internal ? 2 : 0;
    QTemporaryDir temp;
    if (!temp.isValid()) return 4;
    auto edits = window.findChildren<QLineEdit*>();
    edits.first()->setText(app.arguments().at(1));
    edits.first()->textEdited(edits.first()->text());
    auto start = [&] {
        choices[choice]->click();
        edits.last()->setText(internal ? app.arguments().at(2) : temp.filePath(QString::number(choice)));
        edits.last()->textEdited(edits.last()->text());
        window.findChild<QPushButton*>("primary")->click();
    };
    start();
    QTimer timer;
    QObject::connect(&timer,&QTimer::timeout,[&]{
        if (!window.findChild<QPushButton*>("primary")->isEnabled()) return;
        qInfo() << window.findChild<QPlainTextEdit*>()->toPlainText();
        QDirIterator files(edits.last()->text(), {"skeleton.atlas","spine-composite.json"},
                           QDir::Files, QDirIterator::Subdirectories);
        int manifests = 0, characters = 0, layers = 0;
        while (files.hasNext()) {
            auto path = files.next();
            if (path.endsWith("spine-composite.json")) ++manifests;
            else if (path.contains("/character_only/")) ++characters;
            else if (path.contains(choice == 2 ? "/separate/" : "/composite/layers/")) ++layers;
        }
        if (internal) {
            QDirIterator reports(edits.last()->text(), {"slot-groups.json"}, QDir::Files, QDirIterator::Subdirectories);
            return app.exit(reports.hasNext() && layers >= 2 && !manifests ? 0 : 8);
        }
        if (manifests != (choice != 2) || characters != (choice == 0) || layers != 3)
            return app.exit(10 + choice);
        if (++choice == 3) return app.exit(0);
        start();
    });
    timer.start(100);
    return app.exec();
}
