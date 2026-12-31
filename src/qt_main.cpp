#include "lpk_unpacker.h"
#include <QtWidgets>
#include <QtConcurrent/QtConcurrentRun>

namespace {
const QStringList names{"LPK 解包", "Spine 规范化", "Live2D 规范化"};
const QStringList descriptions{
    "从 Live2DViewerEX 资源包中提取模型、贴图和动作。",
    "按图层分开时，也会尝试按 JSON 插槽名称拆分人物、背景和特效，并保留原模型。",
    "自动检查 .moc 和 .moc3 文件头，导出完整版和不含音频的人物版。"};

QPixmap symbol(int type, QColor color, int size) {
    QPixmap pix(size*2, size*2);
    pix.setDevicePixelRatio(2);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(size/24.,size/24.);
    p.setPen(QPen(color,1.7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    if (type == 0) {
        p.drawPolygon(QPolygon{{12,2},{22,7},{22,17},{12,22},{2,17},{2,7}});
        p.drawPolyline(QPolygon{{2,7},{12,12},{22,7}});
        p.drawLine(12,12,12,22);
        p.drawLine(7,5,17,10);
    } else if (type == 1) {
        p.drawPolyline(QPolygon{{5,18},{10,6},{19,14},{5,18}});
        p.setBrush(QColor("#142942"));
        for(auto point : QPolygon{{5,18},{10,6},{19,14}}) p.drawEllipse(point,3,3);
    } else if (type == 2) {
        p.drawPolygon(QPolygon{{12,2},{22,7},{12,12},{2,7}});
        for(int y : {12,17}) p.drawPolyline(QPolygon{{2,y},{12,y+5},{22,y}});
    } else {
        p.drawPolyline(QPolygon{{6,9},{12,3},{18,9}});
        p.drawLine(12,3,12,15);
        p.drawPolyline(QPolygon{{3,14},{3,20},{21,20},{21,14}});
    }
    return pix;
}

struct Result { QString error; int count = 0; };

Result process(int mode, QString input, QString dest, QString config, lpk::SpineExport layout) {
    try {
        const std::filesystem::path src(input.toStdWString()), out(dest.toStdWString());
        if (!mode) {
            lpk::UnpackOptions options;
            options.allow_manual_fileid = false;
            options.config_path = config.toStdWString();
            lpk::unpack(src,out,options);
            return {};
        }
        return {{},mode == 1 ? lpk::standardize_spine(src,out,{false, layout})
                             : lpk::standardize_live2d(src,out,{})};
    } catch (const std::exception& e) {
        QString message = QString::fromUtf8(e.what());
        if (message.contains(QChar::ReplacementCharacter))
            message = QString::fromLocal8Bit(e.what());
        return {message};
    } catch (...) {
        return {"发生未知错误"};
    }
}

struct Paths { QString input, output; bool custom = false; };

class Window : public QWidget {
    Paths paths[3];
    int mode = 0;
    QButtonGroup tabs;
    QButtonGroup spineChoices;
    QWidget *spineRow = new QWidget;
    QWidget *side = new QWidget, *form = new QWidget, *configRow = nullptr;
    QLabel *heading = new QLabel, *hint = new QLabel, *status = new QLabel("就绪");
    QPushButton *source = new QPushButton, *run = new QPushButton;
    QLineEdit *input = new QLineEdit, *config = new QLineEdit, *output = new QLineEdit;
    QPlainTextEdit *log = new QPlainTextEdit;
    QProgressBar *progress = new QProgressBar;
    QFutureWatcher<Result> watcher;

    void record(QString text) {
        log->appendPlainText(QTime::currentTime().toString("HH:mm:ss   ") + text);
    }
    void state(QString text, QString color) {
        status->setText(text);
        status->setStyleSheet("color:"+color+";font-weight:bold;");
    }
    void fail(QString message) {
        state("操作失败","#bb3949");
        record(message);
    }
    void suggest() {
        auto &s = paths[mode];
        if (!s.custom && mode) {
            QString base = QDir::cleanPath(QDir::fromNativeSeparators(s.input));
            if (QFileInfo(base).isFile()) base = QFileInfo(base).absolutePath();
            QString suffix = mode == 1 ? "_spine" : "_live2d";
            if (mode == 1) {
                auto layout = static_cast<lpk::SpineExport>(spineChoices.checkedId());
                if (layout == lpk::SpineExport::Separate) suffix += "_separate";
                if (layout == lpk::SpineExport::Composite) suffix += "_composite";
            }
            s.output = s.input.isEmpty() ? QString() : QDir::toNativeSeparators(base + suffix);
        }
        output->setText(s.output);
    }
    void select(int index) {
        mode = index;
        tabs.button(mode)->setChecked(true);
        heading->setText(names[mode]);
        hint->setText(descriptions[mode]);
        configRow->setVisible(!mode);
        spineRow->setVisible(mode == 1);
        input->setText(paths[mode].input);
        input->setPlaceholderText(mode ? "已解包的模型目录或模型 JSON" : "选择 .lpk 文件");
        source->setText(mode ? "  拖入模型文件夹，或点击选择目录" : "  拖入 .lpk 文件，或点击选择文件");
        run->setText(mode ? "开始规范化" : "开始解包");
        suggest();
    }
    void setInput(QString path) {
        paths[mode].input = QDir::toNativeSeparators(path.trimmed());
        if (!mode) {
            QString sibling = QFileInfo(path).dir().filePath("config.json");
            config->setText(QFileInfo(sibling).isFile() ? QDir::toNativeSeparators(sibling) : QString());
        }
        suggest();
    }
    void browse() {
        QString path = mode ? QFileDialog::getExistingDirectory(this,"选择模型目录",input->text())
                            : QFileDialog::getOpenFileName(this,"选择资源包",input->text(),"LPK (*.lpk)");
        if (!path.isEmpty()) {
            setInput(path);
            input->setText(paths[mode].input);
        }
    }
    QWidget *field(QString name, QLineEdit *edit, std::function<void()> choose) {
        auto row = new QWidget;
        auto layout = new QHBoxLayout(row);
        layout->setContentsMargins(0,0,0,0);
        auto label = new QLabel(name);
        label->setFixedWidth(76);
        label->setBuddy(edit);
        edit->setAcceptDrops(false);
        edit->setClearButtonEnabled(true);
        auto button = new QPushButton("浏览");
        connect(button,&QPushButton::clicked,this,choose);
        layout->addWidget(label);
        layout->addWidget(edit,1);
        layout->addWidget(button);
        return row;
    }
    void start() {
        const auto &s = paths[mode];
        QFileInfo in(s.input);
        if (mode ? !(in.isDir() || in.isFile()) : !in.isFile())
            return fail(mode ? "请选择有效的模型目录或配置文件。" : "请选择有效的 LPK 文件。");
        if (!mode && !config->text().trimmed().isEmpty() && !QFileInfo(config->text().trimmed()).isFile())
            return fail("找不到配置文件，请检查路径。");
        if (s.output.isEmpty() || QFileInfo(s.output).isFile() ||
            (mode && QDir(in.isDir()?s.input:in.absolutePath()) == QDir(s.output)))
            return fail("请选择独立的输出目录。");
        side->setEnabled(false);
        form->setEnabled(false);
        progress->show();
        state("处理中","#087c75");
        record(names[mode]+"  ·  "+s.input);
        if (mode == 1) record("导出方式  ·  " + spineChoices.checkedButton()->text());
        watcher.setFuture(QtConcurrent::run(process,mode,s.input,s.output,config->text().trimmed(),
            static_cast<lpk::SpineExport>(spineChoices.checkedId())));
    }
    void finish() {
        side->setEnabled(true);
        form->setEnabled(true);
        progress->hide();
        auto result = watcher.result();
        if (!result.error.isEmpty()) return fail(result.error);
        state("已完成","#087c75");
        QString out = paths[mode].output;
        record((mode ? QString("已规范化 %1 个模型").arg(result.count) : "解包完成")+"  ·  "+out);
        if (!mode) for (int i : {1,2}) paths[i].input = out;
    }
protected:
    void closeEvent(QCloseEvent *e) override {
        if (!form->isEnabled()) {
            e->ignore();
            record("任务正在执行，请在完成后关闭窗口。");
        }
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        if (form->isEnabled() && e->mimeData()->hasUrls()) e->acceptProposedAction();
    }
    void dropEvent(QDropEvent *e) override {
        if (!form->isEnabled()) return;
        QString cfg;
        for (const auto &url : e->mimeData()->urls()) {
            QFileInfo f(url.toLocalFile());
            if (f.fileName().toLower()=="config.json") { cfg=f.absoluteFilePath(); continue; }
            if (f.suffix().toLower()=="lpk") select(0);
            else if (f.isDir() || f.suffix().toLower()=="json") {
                QDir dir(f.isDir()?f.absoluteFilePath():f.absolutePath());
                if (!dir.entryList({"*.moc","*.moc3"},QDir::Files).isEmpty()) select(2);
                else if (!mode) select(1);
            } else continue;
            setInput(f.absoluteFilePath());
            input->setText(paths[mode].input);
        }
        if (!cfg.isEmpty()) {
            select(0);
            config->setText(QDir::toNativeSeparators(cfg));
        }
        e->acceptProposedAction();
    }
public:
    Window() {
        setWindowTitle("LpkUnpacker  ·  模型资源工具");
        setWindowIcon(QIcon(symbol(0,"#12af99",48)));
        setAcceptDrops(true);
        resize(930,620);
        auto root = new QHBoxLayout(this);
        root->setContentsMargins(0,0,0,0);
        root->setSpacing(0);
        root->addWidget(side);
        side->setObjectName("sidebar");
        side->setFixedWidth(206);
        auto nav = new QVBoxLayout(side);
        nav->setContentsMargins(14,28,14,24);
        auto brand = new QHBoxLayout;
        auto logo = new QLabel;
        logo->setPixmap(symbol(0,"#50e1c6",32));
        brand->addWidget(logo);
        auto title = new QLabel("LpkUnpacker");
        title->setStyleSheet("font: bold 19px 'Segoe UI'; color:white");
        brand->addWidget(title,1);
        nav->addLayout(brand);
        nav->addSpacing(38);
        nav->addWidget(new QLabel("   模型工具"));
        nav->addSpacing(5);
        for (int i=0;i<3;++i) {
            auto b = new QPushButton(QIcon(symbol(i,"#70dfca",20)),"  "+names[i]);
            b->setIconSize({20,20});
            b->setCheckable(true);
            tabs.addButton(b,i);
            nav->addWidget(b);
        }
        nav->addStretch();
        nav->addWidget(new QLabel("   Live2DViewerEX"));
        connect(&tabs,&QButtonGroup::idClicked,this,&Window::select);
        auto body = new QVBoxLayout;
        root->addLayout(body,1);
        body->setContentsMargins(30,24,30,24);
        body->setSpacing(10);
        auto top = new QHBoxLayout;
        heading->setStyleSheet("font-size:24px;font-weight:bold");
        top->addWidget(heading,1);
        top->addWidget(status);
        state("就绪","#087c75");
        body->addLayout(top);
        hint->setStyleSheet("color:#62748a");
        hint->setWordWrap(true);
        body->addWidget(hint);
        body->addSpacing(5);
        form->setObjectName("panel");
        body->addWidget(form);
        auto fields = new QVBoxLayout(form);
        fields->setContentsMargins(20,20,20,20);
        fields->setSpacing(12);
        source->setObjectName("drop");
        source->setIcon(QIcon(symbol(3,"#098578",24)));
        source->setIconSize({24,24});
        fields->addWidget(source);
        connect(source,&QPushButton::clicked,this,&Window::browse);
        fields->addWidget(field("输入路径",input,[this]{browse();}));
        config->setPlaceholderText("自动查找同目录 config.json，创意工坊资源包需要配置");
        configRow = field("配置文件",config,[this]{
            auto path = QFileDialog::getOpenFileName(this,"选择配置",config->text(),"JSON (*.json)");
            if (!path.isEmpty()) config->setText(QDir::toNativeSeparators(path));
        });
        fields->addWidget(configRow);
        auto choices = new QHBoxLayout(spineRow);
        choices->setContentsMargins(0,6,0,6);
        auto label = new QLabel("导出方式");
        label->setFixedWidth(76);
        choices->addWidget(label);
        auto addChoice = [&](lpk::SpineExport layout, QString title, QString tip) {
            auto button = new QRadioButton(title);
            button->setToolTip(tip);
            spineChoices.addButton(button, static_cast<int>(layout));
            choices->addWidget(button);
            choices->addSpacing(12);
        };
        addChoice(lpk::SpineExport::CompositeAndCharacter, "组合 + 单独人物", "保留组合，并额外导出一份独立人物模型");
        addChoice(lpk::SpineExport::Composite, "保留组合", "保留图层顺序和组合清单，不额外复制人物");
        addChoice(lpk::SpineExport::Separate, "按图层分开", "优先拆分子模型。单骨骼 JSON 按插槽名称分组，无法识别时保留原模型。");
        choices->addStretch();
        spineChoices.button(static_cast<int>(lpk::SpineExport::CompositeAndCharacter))->setChecked(true);
        connect(&spineChoices,&QButtonGroup::idClicked,this,[this]{ suggest(); });
        fields->addWidget(spineRow);
        fields->addWidget(field("输出目录",output,[this]{
            auto path = QFileDialog::getExistingDirectory(this,"选择输出目录",output->text());
            if (!path.isEmpty()) {
                paths[mode].custom = true;
                paths[mode].output = QDir::toNativeSeparators(path);
                suggest();
            }
        }));
        connect(input,&QLineEdit::textEdited,this,&Window::setInput);
        connect(output,&QLineEdit::textEdited,this,[this](QString text){
            paths[mode].custom = !text.trimmed().isEmpty();
            paths[mode].output = text.trimmed();
        });
        auto actions = new QHBoxLayout;
        auto open = new QPushButton("打开输出目录");
        connect(open,&QPushButton::clicked,this,[this]{
            QFileInfo folder(paths[mode].output);
            if (!folder.isDir() || !QDesktopServices::openUrl(QUrl::fromLocalFile(folder.absoluteFilePath())))
                fail("无法打开输出目录，请确认目录已生成。");
        });
        actions->addStretch();
        actions->addWidget(open);
        run->setObjectName("primary");
        actions->addWidget(run);
        fields->addLayout(actions);
        connect(run,&QPushButton::clicked,this,&Window::start);
        connect(&watcher,&QFutureWatcher<Result>::finished,this,&Window::finish);
        progress->setRange(0,0);
        progress->setFixedHeight(4);
        progress->hide();
        body->addWidget(progress);
        auto tools = new QHBoxLayout;
        tools->addWidget(new QLabel("运行日志"),1);
        auto clear = new QPushButton("清空");
        clear->setObjectName("clear");
        connect(clear,&QPushButton::clicked,log,&QPlainTextEdit::clear);
        tools->addWidget(clear);
        body->addLayout(tools);
        log->setReadOnly(true);
        log->setMaximumBlockCount(500);
        log->setMinimumHeight(60);
        body->addWidget(log,1);
        paths[0].output = QDir::toNativeSeparators(QDir::current().filePath("output"));
        paths[1].input = paths[2].input = paths[0].output;
        select(0);
        record("准备就绪，等待选择资源。");
    }
};
}

void applyTheme(QApplication &app) {
    app.setStyle("Fusion");
    app.setStyleSheet(R"(
        QWidget {font:14px "Microsoft YaHei UI";color:#213750;}
        #main {background:#f4f7fb;}
        QWidget#sidebar {background:#142942;}
        #sidebar QLabel {color:#9bb1ca;font-size:12px;}
        QPushButton,QLineEdit,QPlainTextEdit,QWidget#panel {
            background:white;border:1px solid #d7e0ea;border-radius:7px;padding:8px 12px;
            selection-background-color:#087e73;selection-color:white;
        }
        QWidget#panel {padding:0;border-radius:12px;}
        QPushButton:hover,QLineEdit:focus,QPushButton:focus {border-color:#109889;background:#f1fbfa;}
        #sidebar QPushButton {text-align:left;color:#e0ebf8;background:transparent;border:none;padding:13px;}
        #sidebar QPushButton:hover,#sidebar QPushButton:focus {background:#233e59;}
        #sidebar QPushButton:checked {background:#20505d;color:white;font-weight:bold;}
        #primary {background:#087e73;color:white;font-weight:bold;min-width:96px;border-color:#087e73;}
        #primary:hover {background:#09695f;}
        #primary:disabled {background:#819899;}
        #drop {background:#effbf8;border:1px dashed #72bfb3;color:#086e64;min-height:54px;}
        #drop:hover {background:#dff6f1;}
        #clear {border:none;background:transparent;color:#087e73;padding:3px;}
        QPlainTextEdit {font-size:13px;color:#425973;padding:7px;}
        QProgressBar::chunk {background:#119f90;}
    )");
}

#ifndef LPK_UI_TEST
int main(int argc,char **argv) {
    QApplication app(argc,argv);
    applyTheme(app);
    Window window;
    window.setObjectName("main");
    window.show();
    return app.exec();
}
#endif
