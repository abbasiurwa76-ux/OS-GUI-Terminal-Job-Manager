// Owner: Urwa, 242703
#include "jobs_tab.hpp"
#include <QScrollArea>
#include <QSizePolicy>
#include "ui_utils.hpp"
#include <QComboBox>
#include <QSlider>
#include <QColor>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

JobsTab::JobsTab(EngineBridge& engine,QWidget* parent):QWidget(parent),engine_(engine){
    
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0,0,0,0);
    outer->setSpacing(0);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(
        Qt::ScrollBarAlwaysOff
    );

    auto* content = new QWidget;
    content->setMinimumHeight(850);

    auto* root = new QVBoxLayout(content);

    scroll->setWidget(content);
    outer->addWidget(scroll);
root->setContentsMargins(20,18,20,16);root->setSpacing(12);
    auto* head=new QHBoxLayout;auto* title=new QVBoxLayout;
    title->addWidget(sectionLabel("Background jobs","jobs"));
    title->addWidget(muted("Urwa · 242703   |   Process groups, RR and Priority+Aging"));
    head->addLayout(title);head->addStretch();
    status_=muted("Starting engine");summary_=new QLabel("0 running / 4 slots");summary_->setObjectName("resultBadge");
    head->addWidget(status_);head->addWidget(summary_);root->addLayout(head);
    auto* card=new QFrame;card->setObjectName("card");
    card->setMinimumHeight(380);
    auto* controls=new QVBoxLayout(card);controls->setContentsMargins(12,12,12,12);controls->setSpacing(10);
    auto* launch=new QHBoxLayout;
    command_=new QLineEdit;command_->setPlaceholderText("Background command, e.g. sleep 60 or echo hello");
    auto* start=button("Submit job",QStyle::SP_MediaPlay,nullptr,"jobs");
    launch->addWidget(command_,1);launch->addWidget(start);controls->addLayout(launch);
    auto* actions=new QHBoxLayout;
    auto* stop=button("Stop",QStyle::SP_MediaPause);
    auto* resume=button("Continue",QStyle::SP_MediaPlay);
    auto* kill=button("Kill",QStyle::SP_DialogCloseButton);kill->setProperty("danger",true);
    auto* fg=button("Foreground",QStyle::SP_ArrowUp);
    auto* bg=button("Background",QStyle::SP_ArrowDown);
    for(auto* b:{stop,resume,kill,fg,bg})actions->addWidget(b);
    actions->addStretch();
    actions->addWidget(muted("Priority"));
    priority_=new QSpinBox;priority_->setRange(0,20);priority_->setValue(5);
    auto* apply=button("Apply",QStyle::SP_DialogApplyButton);
    actions->addWidget(priority_);actions->addWidget(apply);
    policy_=new QComboBox;policy_->addItem("Round Robin","rr");policy_->addItem("Priority + Aging","priority");
    actions->addWidget(policy_);controls->addLayout(actions);
    // Owner: Urwa Imran, 242703
    auto* rtRow = new QHBoxLayout;

    auto* rtTitle = new QLabel("REAL-TIME LANE");
    rtTitle->setStyleSheet(
        "color:#EF4444;font-weight:bold;"
    );

    auto* rtPolicy = new QComboBox;
    rtPolicy->addItem("SCHED_FIFO", "fifo");
    rtPolicy->addItem("SCHED_RR", "rr");

    auto* rtPriority = new QSlider(Qt::Horizontal);
    rtPriority->setRange(1,10);
    rtPriority->setValue(5);
    rtPriority->setMinimumWidth(100);

    auto* rtValue = new QLabel("5");

    auto* promote = button(
        "Promote", QStyle::SP_ArrowUp
    );

    auto* demote = button(
        "Demote", QStyle::SP_ArrowDown
    );

    promote->setStyleSheet(
        "QPushButton{background:#B91C1C;color:white;"
        "border:1px solid #EF4444;padding:8px;"
        "border-radius:8px;}"
        "QPushButton:hover{background:#DC2626;}"
    );

    rtRow->addWidget(rtTitle);
    rtRow->addWidget(rtPolicy);
    rtRow->addWidget(new QLabel("Priority"));
    rtRow->addWidget(rtPriority);
    rtRow->addWidget(rtValue);
    rtRow->addWidget(promote);
    rtRow->addWidget(demote);

    controls->addLayout(rtRow);

    rtStatus_ = muted(
        "RT Lane ready - select a running job"
    );
    rtStatus_->setStyleSheet("color:#F87171");
    controls->addWidget(rtStatus_);

    connect(rtPriority, &QSlider::valueChanged,
        this, [rtValue](int value) {
            rtValue->setText(QString::number(value));
        });

    connect(promote, &QPushButton::clicked,
        this, [this,rtPolicy,rtPriority] {

            auto key = selectedKey(table_,model_);

            if (key.isEmpty()) {
                rtStatus_->setText("Select a job first");
                return;
            }

            QString request = "promote " + key + " " +
                rtPolicy->currentData().toString() + " " +
                QString::number(rtPriority->value());

            if (!engine_.sendLine(request))
                rtStatus_->setText("Job manager offline");
            else
                engine_.sendLine("jobs");
        });

    connect(demote, &QPushButton::clicked,
        this, [this] {
            action("demote");
        });

    // Owner: Urwa Imran, 242703
    auto* safetyControls = new QHBoxLayout;

    auto* safetyTitle = new QLabel(
        "RESOURCE SAFETY"
    );

    safetyTitle->setStyleSheet(
        "color:#A78BFA;font-weight:bold"
    );

    auto* deadlockButton = button(
        "Deadlock Demo",QStyle::SP_MessageBoxWarning
    );

    auto* bankerButton = button(
        "Banker Test",QStyle::SP_DialogApplyButton
    );

    auto* statusButton = button(
        "Resource Status",QStyle::SP_BrowserReload
    );

    safetyControls->addWidget(safetyTitle);
    safetyControls->addStretch();
    safetyControls->addWidget(deadlockButton);
    safetyControls->addWidget(bankerButton);
    safetyControls->addWidget(statusButton);

    controls->addLayout(safetyControls);

    safety_ = new QPlainTextEdit;
    safety_->setReadOnly(true);
    safety_->setFont(monoFont());
    safety_->setMinimumHeight(90);
    safety_->setMaximumHeight(130);
    safety_->setMaximumBlockCount(200);

    safety_->setStyleSheet(
        "background:#0F172A;color:#C4B5FD;"
        "border:1px solid #475569;border-radius:8px;"
    );

    safety_->setPlainText(
        "Resource safety monitor ready"
    );

    controls->addWidget(safety_);

    connect(deadlockButton,&QPushButton::clicked,
        this,[this] {
            safety_->clear();

            if (!engine_.sendLine("deadlock-demo"))
                safety_->appendPlainText(
                    "Job manager offline"
                );
        });

    connect(bankerButton,&QPushButton::clicked,
        this,[this] {
            safety_->clear();

            if (!engine_.sendLine("banker-demo"))
                safety_->appendPlainText(
                    "Job manager offline"
                );
        });

    connect(statusButton,&QPushButton::clicked,
        this,[this] {
            safety_->clear();

            if (!engine_.sendLine("safety-status"))
                safety_->appendPlainText(
                    "Job manager offline"
                );
        });

    slice_=muted("Scheduler idle");controls->addWidget(slice_);root->addWidget(card);
    auto* split=new QSplitter(Qt::Vertical);
    split->setMinimumHeight(360);
    split->setChildrenCollapsible(false);
    auto* tblCard=new QFrame;tblCard->setObjectName("card");
    auto* tv=new QVBoxLayout(tblCard);tv->setContentsMargins(12,12,12,12);
    tv->addWidget(sectionLabel("Job table","jobs"));
    table_=new QTableView;model_=new QStandardItemModel(this);
    model_->setHorizontalHeaderLabels({"Job","PID","PGID","State","Phase","CPU ms","Exit","Signal","Priority","Command"});
    tableSetup(table_,model_,9);tv->addWidget(table_,1);
    auto* logCard=new QFrame;logCard->setObjectName("card");
    auto* lv=new QVBoxLayout(logCard);lv->setContentsMargins(12,12,12,12);
    auto* logHead=new QHBoxLayout;
    logHead->addWidget(sectionLabel("Live job log","jobs"));logHead->addStretch();
    selected_=muted("Select a job");logHead->addWidget(selected_);lv->addLayout(logHead);
    log_=new QPlainTextEdit;log_->setReadOnly(true);log_->setFont(monoFont());
    log_->setMaximumBlockCount(3000);lv->addWidget(log_,1);
    split->addWidget(tblCard);split->addWidget(logCard);split->setSizes({380,180});
    root->addWidget(split,1);
    connect(start,&QPushButton::clicked,this,[this]{submit();});
    connect(command_,&QLineEdit::returnPressed,this,[this]{submit();});
    connect(stop,&QPushButton::clicked,this,[this]{action("stop");});
    connect(resume,&QPushButton::clicked,this,[this]{action("continue");});
    connect(kill,&QPushButton::clicked,this,[this]{action("kill");});
    connect(fg,&QPushButton::clicked,this,[this]{action("fg");});
    connect(bg,&QPushButton::clicked,this,[this]{action("bg");});
    connect(apply,&QPushButton::clicked,this,[this]{
        auto key=selectedKey(table_,model_);
        if(key.isEmpty())backendProblem("Select a job first");
        else if(!engine_.sendLine("priority "+key+" "+QString::number(priority_->value())))backendProblem("Job manager offline");
    });
    connect(policy_,&QComboBox::currentIndexChanged,this,[this](int){
        if(!engine_.sendLine("policy "+policy_->currentData().toString()))backendProblem("Job manager offline");
    });
    connect(table_->selectionModel(),&QItemSelectionModel::selectionChanged,this,[this]{if(!updating_)selectionChanged();});
    setOnline(false);
}
void JobsTab::setOnline(bool online){
    if(online&&!online_){logs_.clear();model_->removeRows(0,model_->rowCount());log_->clear();buffer_.clear();errors_.clear();}
    online_=online;status_->setText(online?"● Engine connected":"○ Engine offline");
    status_->setStyleSheet(online?"color:#10B981":"color:#F87171");
}
void JobsTab::submit(){
    auto command=command_->text().trimmed();if(command.isEmpty())return;
    if(engine_.sendLine("submit "+command))command_->clear();else backendProblem("Job manager offline");
}
void JobsTab::action(const QString& verb){
    auto key=selectedKey(table_,model_);
    if(key.isEmpty()){backendProblem("Select a job first");return;}
    if(!engine_.sendLine(verb+" "+key))backendProblem("Job manager offline");
    else engine_.sendLine("jobs");
}
void JobsTab::backendProblem(const QString& text){slice_->setText(text);slice_->setStyleSheet("color:#FBBF24");}
void JobsTab::consumeError(const QByteArray& bytes){for(const auto& line:takeLines(errors_,bytes))backendProblem(raw(line));}
void JobsTab::consume(const QByteArray& bytes){for(const auto& line:takeLines(buffer_,bytes))handle(line);}
void JobsTab::handle(const QByteArray& line){
    if(line=="@JOBS_BEGIN"){pendingRows_.clear();collecting_=true;return;}
    if(line=="@JOBS_END"){if(collecting_)render();collecting_=false;return;}
    if (line.startsWith("@SAFETY|")) {
        safety_->appendPlainText(raw(line.mid(8)));
        return;
    }

    auto f=line.split('|');
    if(collecting_&&line.startsWith("@JOB|")){pendingRows_<<line;return;}
    if(f.size()==3&&f[0]=="@RT"){
        rtStatus_->setText(raw(f[1])+": "+raw(f[2]));

        rtStatus_->setStyleSheet(
            f[2].startsWith("PROMOTED")
                ? "color:#EF4444;font-weight:bold"
                : "color:#FBBF24"
        );
    }else if(f.size()==3&&f[0]=="@LOG"){
        QString id=raw(f[1]),text=decoded(f[2]);auto& data=logs_[id];data+=text;
        if(data.size()>65536)data=data.right(65536);
        if(selectedKey(table_,model_)==id)appendPlain(log_,text);
    }else if(f.size()==4&&f[0]=="@SLICE"){
        slice_->setText("Scheduler: "+raw(f[3])+"  ·  Job "+raw(f[2])+"  ·  "+raw(f[1])+" ms");
        slice_->setStyleSheet("color:#86EFAC");
    }else if(line.startsWith("@EVENT|")){
        slice_->setText(raw(line.mid(7)));slice_->setStyleSheet("color:#94A3B8");
    }else if(line.startsWith("@ADDED|")){
        slice_->setText("Submitted "+raw(line.mid(7)));
        engine_.sendLine("jobs");
    }else if(line.startsWith("[ERROR]"))backendProblem(raw(line));
}
void JobsTab::render(){
    QString keep=selectedKey(table_,model_);
    int running=0,queued=0;
    updating_=true;table_->setUpdatesEnabled(false);
    model_->removeRows(0,model_->rowCount());
    for(const auto& line:pendingRows_){
        auto f=line.split('|');if(f.size()!=12)continue;
        QString state=raw(f[4]);if(state=="Running")++running;if(state=="Queued")++queued;
        auto row=items({raw(f[1]),raw(f[2]),raw(f[3]),state,raw(f[5]),raw(f[6]),
            f[7]=="-1"?"—":raw(f[7]),f[8]=="0"?"—":raw(f[8]),raw(f[9]),decoded(f[10])});
        badge(row[3],state);row[9]->setToolTip(decoded(f[10]));row[0]->setData(decoded(f[11]),Qt::UserRole+1);
        if(raw(f[5]).startsWith("RT ")){
            row[0]->setForeground(QColor("#EF4444"));
            row[4]->setForeground(QColor("#EF4444"));
        }
        else if(raw(f[5])=="Nice fallback"){
            row[4]->setForeground(QColor("#FBBF24"));
        }

        model_->appendRow(row);
    }
    restoreSelection(table_,model_,keep);
    if(keep.isEmpty()&&model_->rowCount())table_->selectRow(0);
    table_->setUpdatesEnabled(true);updating_=false;
    if(keep!=selectedKey(table_,model_) || selectedKey(table_,model_).isEmpty())selectionChanged();
    summary_->setText(QString("%1 running / 4 slots  ·  %2 queued").arg(running).arg(queued));
    if(countsChanged)countsChanged(running,queued);
}
void JobsTab::selectionChanged(){
    auto id=selectedKey(table_,model_);
    selected_->setText(id.isEmpty()?"Select a job":"Job "+id);
    log_->setPlainText(logs_.value(id));log_->moveCursor(QTextCursor::End);
    auto rows=table_->selectionModel()->selectedRows();
    if(!rows.isEmpty())priority_->setValue(model_->index(rows.first().row(),8).data().toInt());
}
