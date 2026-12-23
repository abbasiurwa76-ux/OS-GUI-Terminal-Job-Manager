// Owner: Farooq, 242751
#include "terminal_tab.hpp"
#include "ui_utils.hpp"
#include <QDateTime>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QShortcut>
#include <QSplitter>
#include <QTextCharFormat>
#include <QTextEdit>
#include <QVBoxLayout>

TerminalTab::TerminalTab(EngineBridge& engine,QWidget* parent)
    :QWidget(parent),engine_(engine){
    auto* root=new QVBoxLayout(this);root->setContentsMargins(20,18,20,16);root->setSpacing(12);
    auto* head=new QHBoxLayout;
    auto* title=new QVBoxLayout;
    title->addWidget(sectionLabel("Command executor","terminal"));
    title->addWidget(muted("Farooq · 242751   |   POSIX pipelines and foreground execution"));
    head->addLayout(title);head->addStretch();
    status_=muted("Starting engine");head->addWidget(status_);
    result_=new QLabel("Ready");result_->setObjectName("resultBadge");head->addWidget(result_);
    root->addLayout(head);
    auto* splitter=new QSplitter(Qt::Horizontal);
    auto* left=new QFrame;left->setObjectName("card");
    auto* lv=new QVBoxLayout(left);lv->setContentsMargins(12,12,12,12);lv->setSpacing(10);
    auto* toolbar=new QHBoxLayout;
    toolbar->addWidget(sectionLabel("Terminal output","terminal"));toolbar->addStretch();
    auto* clear=button("Clear",QStyle::SP_DialogResetButton);
    auto* interrupt=button("Interrupt",QStyle::SP_MediaStop);
    toolbar->addWidget(clear);toolbar->addWidget(interrupt);lv->addLayout(toolbar);
    output_=new QTextEdit;output_->setObjectName("terminalOutput");
    output_->setReadOnly(true);output_->setFont(monoFont());
    output_->document()->setMaximumBlockCount(5000);
    output_->setAcceptRichText(false);lv->addWidget(output_,1);
    auto* entry=new QHBoxLayout;
    auto* prompt=new QLabel("GTJM $");prompt->setObjectName("prompt");prompt->setFont(monoFont());
    input_=new QLineEdit;input_->setObjectName("terminalInput");
    input_->setFont(monoFont());input_->setPlaceholderText("Type a Linux command or pipeline…");
    input_->installEventFilter(this);
    auto* execute=button("Run",QStyle::SP_MediaPlay,nullptr,"terminal");
    entry->addWidget(prompt);entry->addWidget(input_,1);entry->addWidget(execute);lv->addLayout(entry);
    auto* hints=muted("Enter Run   ·   Ctrl+C Interrupt   ·   Ctrl+L Clear   ·   ↑ ↓ History");
    lv->addWidget(hints);
    auto* right=new QFrame;right->setObjectName("card");
    auto* rv=new QVBoxLayout(right);rv->setContentsMargins(12,12,12,12);rv->setSpacing(10);
    rv->addWidget(sectionLabel("Pipeline stages","terminal"));
    rv->addWidget(muted("Live child PIDs, process groups and exit status."));
    stages_=new QTableView;
    stageModel_=new QStandardItemModel(this);
    stageModel_->setHorizontalHeaderLabels({"Stage","PID","PGID","Command","State","Exit"});
    tableSetup(stages_,stageModel_,3);rv->addWidget(stages_,1);
    splitter->addWidget(left);splitter->addWidget(right);
    splitter->setStretchFactor(0,3);splitter->setStretchFactor(1,2);
    splitter->setSizes({760,450});root->addWidget(splitter,1);
    connect(execute,&QPushButton::clicked,this,[this]{run();});
    connect(input_,&QLineEdit::returnPressed,this,[this]{run();});
    connect(clear,&QPushButton::clicked,output_,&QTextEdit::clear);
    connect(interrupt,&QPushButton::clicked,this,[this]{engine_.interrupt();});
    auto* cl=new QShortcut(QKeySequence("Ctrl+L"),this);
    cl->setContext(Qt::WidgetWithChildrenShortcut);connect(cl,&QShortcut::activated,output_,&QTextEdit::clear);
    auto* ci=new QShortcut(QKeySequence("Ctrl+C"),this);
    ci->setContext(Qt::WidgetWithChildrenShortcut);connect(ci,&QShortcut::activated,this,[this]{engine_.interrupt();});
    append("GTJM command executor\n",QColor("#60A5FA"));
    append("Try: printf 'apple\nbanana\napple\n' | grep apple | wc -l\n\n",QColor("#94A3B8"));
    setOnline(false);
}
void TerminalTab::setOnline(bool online){
    online_=online;status_->setText(online?"● Engine connected":"○ Engine offline");
    status_->setStyleSheet(online?"color:#10B981":"color:#F87171");
    input_->setEnabled(online);
    if(online)input_->setFocus();
}
void TerminalTab::append(const QString& text,const QColor& color){
    auto c=output_->textCursor();c.movePosition(QTextCursor::End);
    QTextCharFormat format;format.setForeground(color);format.setFont(monoFont());
    c.insertText(text,format);output_->setTextCursor(c);output_->ensureCursorVisible();
}
void TerminalTab::run(){
    QString command=input_->text().trimmed();
    if(command.isEmpty()||!online_)return;
    input_->clear();
    if(command=="clear"){output_->clear();return;}
    if(command=="exit"){if(exitRequested)exitRequested();return;}
    history_<<command;if(history_.size()>500)history_.removeFirst();
    historyIndex_=history_.size();draft_.clear();
    append("\n["+QDateTime::currentDateTime().toString("hh:mm:ss")+"] ",QColor("#94A3B8"));
    append("GTJM $ "+command+"\n",QColor("#60A5FA"));
    QString request = command;

    if (rtEnabled_) {
        QString first =
            command.simplified().section(' ',0,0);

        QStringList builtins = {
            "cd","pwd","help","history","exit","clear",
            "export","unset","alias","unalias",
            "batch","at","cron","crontab",
            "jobs","fg","bg","kill","stop","continue"
        };

        if (command.endsWith("&")) {
            append(
                "[RT] Background job submitted normally; "
                "use Promote in Jobs tab.\n",
                QColor("#FBBF24")
            );
        }
        else if (!builtins.contains(first)) {
            request = rtProgram_ + " " +
                rtMode_ + " " +
                QString::number(rtPriority_) +
                " --hex " +
                QString::fromLatin1(
                    command.toUtf8().toHex()
                );

            append(
                "[RT] " + rtMode_ +
                " priority " +
                QString::number(rtPriority_) +
                "\n",
                QColor("#EF4444")
            );
        }
    }

    if(engine_.sendLine(request)) {
        result_->setText("Submitted");result_->setStyleSheet("color:#94A3B8");
    }else backendProblem("Unable to send command");
}
bool TerminalTab::eventFilter(QObject* watched,QEvent* event){
    if(watched==input_ && event->type()==QEvent::KeyPress){
        auto* key=static_cast<QKeyEvent*>(event);
        if(key->key()==Qt::Key_Up){
            if(historyIndex_==history_.size())draft_=input_->text();
            if(historyIndex_>0){--historyIndex_;input_->setText(history_.at(historyIndex_));}
            return true;
        }
        if(key->key()==Qt::Key_Down){
            if(historyIndex_<history_.size())++historyIndex_;
            input_->setText(historyIndex_==history_.size()?draft_:history_.at(historyIndex_));
            return true;
        }
    }
    return QWidget::eventFilter(watched,event);
}
void TerminalTab::consumeStdout(const QByteArray& bytes){
    QString text=decoder_(bytes);append(text,QColor("#A7F3D0"));
}
void TerminalTab::consumeStderr(const QByteArray& bytes){
    for(const auto& line:takeLines(errors_,bytes))handleLine(line);
}
void TerminalTab::backendProblem(const QString& text){append("[GTJM] "+text+"\n",QColor("#FCA5A5"));}
void TerminalTab::handleLine(const QByteArray& line){
    auto f=line.split('|');
    if(f.size()==6&&f[0]=="@STAGE"){
        auto row=items({raw(f[1]),raw(f[2]),raw(f[3]),decoded(f[5]),"Running","—"});
        badge(row[4],"Running");
        if(stageModel_->rowCount()>=200)stageModel_->removeRow(0);
        stageModel_->appendRow(row);stages_->scrollToBottom();return;
    }
    if(f.size()==3&&f[0]=="@REAPED"){
        for(int r=stageModel_->rowCount()-1;r>=0;--r)
            if(stageModel_->item(r,1)->text()==raw(f[1])){
                auto state=f[2]=="0"?"Done":"Failed";
                stageModel_->item(r,4)->setText(state);badge(stageModel_->item(r,4),state);
                stageModel_->item(r,5)->setText(raw(f[2]));break;
            }
        return;
    }
    if(f.size()==3&&f[0]=="@EXIT"){
        result_->setText("Exit "+raw(f[1])+"  ·  "+raw(f[2])+" ms");
        result_->setStyleSheet(f[1]=="0"?"color:#10B981":"color:#F87171");return;
    }
    if(line.startsWith("[JOB]"))append(raw(line)+"\n",QColor("#86EFAC"));
    else if(line.startsWith("[SCHEDULE]"))append(raw(line)+"\n",QColor("#FBBF24"));
    else append(raw(line)+"\n",QColor("#FCA5A5"));
}
