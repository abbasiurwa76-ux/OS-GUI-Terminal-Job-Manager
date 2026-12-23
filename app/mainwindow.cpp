// Owner: Farooq, 242751
#include "mainwindow.hpp"
#include "terminal_tab.hpp"
#include "jobs_tab.hpp"
#include "schedule_tab.hpp"
#include "dashboard_tab.hpp"
#include "ui_utils.hpp"
#include "../common/ipc.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QSlider>
#include <QCloseEvent>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <sys/stat.h>
#include <cerrno>
#include <fstream>
#include <utility>

MainWindow::MainWindow(QString projectRoot,QWidget* parent):QMainWindow(parent),root_(std::move(projectRoot)){
    setWindowTitle("GTJM — GUI Terminal & Job Manager");
    resize(1320,820);setMinimumSize(1000,680);
    engines_={new EngineBridge(this),new EngineBridge(this),new EngineBridge(this)};
    paths_={root_+"/module1-242751/gtjm-exec",root_+"/module2-242703/gtjm-jobd",root_+"/module3-242694/gtjm-crond"};
    coordinator_=std::make_unique<ShutdownCoordinator>(engines_);
    auto* central=new QWidget;central->setObjectName("mainBackground");
    auto* layout=new QVBoxLayout(central);layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
    auto* header=new QFrame;header->setObjectName("topBar");
    auto* h=new QHBoxLayout(header);h->setContentsMargins(24,14,24,14);h->setSpacing(16);
    auto* brand=new QLabel("GTJM");brand->setObjectName("brand");
    h->addWidget(brand);
    auto* description=new QVBoxLayout;description->setSpacing(1);
    auto* name=new QLabel("GUI Terminal & Job Manager");name->setObjectName("appName");description->addWidget(name);
    description->addWidget(muted("G1  ·  Operating Systems Lab"));h->addLayout(description);
    h->addStretch();
    connection_=new QLabel("0 / 3 engines");connection_->setObjectName("connectionBadge");h->addWidget(connection_);
    reconnect_=button("Reconnect",QStyle::SP_BrowserReload);h->addWidget(reconnect_);
    auto* help=button("Help",QStyle::SP_DialogHelpButton);h->addWidget(help);
    layout->addWidget(header);
    tabs_=new QTabWidget;tabs_->setObjectName("moduleTabs");tabs_->setDocumentMode(true);
    terminal_=new TerminalTab(*engines_[0]);jobs_=new JobsTab(*engines_[1]);schedule_=new ScheduleTab(*engines_[2]);
    tabs_->addTab(terminal_,style()->standardIcon(QStyle::SP_ComputerIcon),"Terminal");
    tabs_->addTab(jobs_,style()->standardIcon(QStyle::SP_FileDialogListView),"Jobs");
    tabs_->addTab(schedule_,style()->standardIcon(QStyle::SP_FileDialogDetailedView),"Schedule");
    tabs_->addTab(
        new DashboardTab,
        style()->standardIcon(QStyle::SP_ComputerIcon),
        "Dashboard"
    );

    tabs_->tabBar()->setExpanding(false);
    layout->addWidget(tabs_,1);setCentralWidget(central);

    // RT_SHARED_LANE
    // Owner: Ayesha Asim, 242694

    auto* rtDock = new QDockWidget(
        "Real-Time Priority Lane", this
    );

    rtDock->setObjectName("rtLaneDock");

    auto* rtPanel = new QWidget;
    auto* rtLayout = new QVBoxLayout(rtPanel);

    rtLayout->setContentsMargins(12,12,12,12);

    auto* rtHeading = new QLabel(
        "REAL-TIME PRIORITY LANE"
    );

    rtHeading->setStyleSheet(
        "color:#EF4444;font-weight:bold;"
    );

    rtLayout->addWidget(rtHeading);

    auto* controls = new QHBoxLayout;

    auto* rtOn = new QCheckBox(
        "Enable RT for new commands and schedules"
    );

    auto* rtPolicy = new QComboBox;
    rtPolicy->addItem("SCHED_FIFO","fifo");
    rtPolicy->addItem("SCHED_RR","rr");

    auto* rtPriority =
        new QSlider(Qt::Horizontal);

    rtPriority->setRange(1,10);
    rtPriority->setValue(5);
    rtPriority->setMinimumWidth(110);

    auto* rtValue = new QLabel("5");

    controls->addWidget(rtOn);
    controls->addStretch();
    controls->addWidget(rtPolicy);
    controls->addWidget(new QLabel("Priority"));
    controls->addWidget(rtPriority);
    controls->addWidget(rtValue);

    rtLayout->addLayout(controls);

    auto* rtState = new QLabel(
        "Normal scheduling"
    );

    rtLayout->addWidget(rtState);

    rtLayout->addWidget(muted(
        "Jobs: select a running job and use Promote/Demote. "
        "RT execution is safety-limited."
    ));

    rtDock->setWidget(rtPanel);

    addDockWidget(
        Qt::BottomDockWidgetArea, rtDock
    );

    auto updateRt =
        [this,rtOn,rtPolicy,rtPriority,
         rtValue,rtState] {

        bool enabled = rtOn->isChecked();

        QString mode =
            rtPolicy->currentData().toString();

        int priority = rtPriority->value();

        rtValue->setText(
            QString::number(priority)
        );

        terminal_->setRtLane(
            enabled, mode, priority,
            root_ + "/extra-feature/gtjm-rt"
        );

        schedule_->setRtLane(
            enabled, mode, priority
        );

        rtState->setText(
            enabled
              ? QString("RT requested: %1 / priority %2")
                    .arg(mode).arg(priority)
              : QString("Normal scheduling")
        );

        rtState->setStyleSheet(
            enabled
                ? "color:#EF4444;font-weight:bold;"
                : "color:#94A3B8;"
        );
    };

    connect(
        rtOn,&QCheckBox::toggled,this,
        [updateRt](bool){updateRt();}
    );

    connect(
        rtPolicy,&QComboBox::currentIndexChanged,
        this,[updateRt](int){updateRt();}
    );

    connect(
        rtPriority,&QSlider::valueChanged,
        this,[updateRt](int){updateRt();}
    );

    updateRt();

    auto* rtDockButton = button(
        "RT Lane", QStyle::SP_ArrowDown
    );

    rtDockButton->setCheckable(true);
    rtDockButton->setChecked(true);

    h->addWidget(rtDockButton);

    connect(
        rtDockButton,
        &QPushButton::toggled,
        rtDock,
        &QWidget::setVisible
    );

    connect(
        rtDock,
        &QDockWidget::visibilityChanged,
        rtDockButton,
        &QPushButton::setChecked
    );

    auto accent=[this](int index){
        const char* names[]={"terminal","jobs","schedule","dashboard"};
        tabs_->tabBar()->setProperty("accent",names[(index>=0 && index<4)?index:0]);
        tabs_->tabBar()->style()->unpolish(tabs_->tabBar());
        tabs_->tabBar()->style()->polish(tabs_->tabBar());tabs_->tabBar()->update();
    };
    connect(tabs_,&QTabWidget::currentChanged,this,accent);accent(0);
    lifecycle_=new QLabel("Initializing");
    jobCount_=new QLabel("Jobs: 0 running · 0 queued");
    cpuLoad_=new QLabel("CPU: —");
    statusBar()->addWidget(lifecycle_,1);statusBar()->addPermanentWidget(jobCount_);statusBar()->addPermanentWidget(cpuLoad_);
    jobs_->countsChanged=[this](int n,int q){jobCount_->setText(QString("Jobs: %1 running · %2 queued").arg(n).arg(q));};
    terminal_->exitRequested=[this]{close();};
    connect(reconnect_,&QPushButton::clicked,this,[this]{startOffline();});
    connect(help,&QPushButton::clicked,this,[this]{
        QMessageBox::information(this,"GTJM — Help",
            "Terminal: Enter runs a command; Ctrl+C interrupts; Ctrl+L clears; Up/Down recall history.\n\n"
            "Jobs: submit a command, select a row, then Stop, Continue, Kill, Foreground or Background.\n\n"
            "Schedule: choose one-time or cron, enter a command, and review run history.\n\n"
            "Farooq (242751) · Urwa (242703) · Ayesha (242694)\n"
            "POSIX engines communicate through unnamed pipes and named FIFOs.");
    });
    engines_[0]->stdoutData=[this](const QByteArray& b){terminal_->consumeStdout(b);};
    engines_[0]->stderrData=[this](const QByteArray& b){terminal_->consumeStderr(b);};
    engines_[0]->problem=[this](const QString& s){terminal_->backendProblem(s);};
    engines_[1]->stdoutData=[this](const QByteArray& b){jobs_->consume(b);};
    engines_[1]->stderrData=[this](const QByteArray& b){jobs_->consumeError(b);};
    engines_[1]->problem=[this](const QString& s){jobs_->backendProblem(s);};
    engines_[2]->stdoutData=[this](const QByteArray& b){schedule_->consume(b);};
    engines_[2]->stderrData=[this](const QByteArray& b){schedule_->consumeError(b);};
    engines_[2]->problem=[this](const QString& s){schedule_->backendProblem(s);};
    for(int i=0;i<3;++i)engines_[i]->exited=[this,i](int code){
        online(i,false);
        if(!coordinator_->closing()) lifecycle_->setText(QString("Engine stopped (exit %1). Reconnect to restart.").arg(code));
        updateStatus();
    };
    heartbeat_=new QTimer(this);heartbeat_->setInterval(75);
    connect(heartbeat_,&QTimer::timeout,this,[this]{heartbeat();});
    metrics_=new QTimer(this);metrics_->setInterval(1000);
    connect(metrics_,&QTimer::timeout,this,[this]{sampleCpu();});
}
bool MainWindow::prepare(QString& error){
    for(const auto& path:paths_)if(!QFileInfo(path).isExecutable()){
        error="Missing or non-executable backend:\n"+path+"\nBuild all three engines first.";return false;
    }
    struct stat st{};
    if(lstat(ipc::DIRECTORY,&st)==0){
        error="The /tmp/gtjm IPC directory already exists.\n"
              "Close all standalone GTJM engines first. If it remains, inspect it before removing stale FIFOs.";
        return false;
    }
    if(errno!=ENOENT){error="Cannot inspect /tmp/gtjm";return false;}
    if(!QDir::setCurrent(root_)){error="Cannot enter project directory "+root_;return false;}
    qputenv("GTJM_ROOT",root_.toLocal8Bit());
    if(!ipc::initialize()){
        error="Cannot initialize GTJM FIFOs";return false;
    }
    ownsFifos_=true;ShutdownCoordinator::installSignals();return true;
}
void MainWindow::launch(){
    heartbeat_->start();metrics_->start();
    startOffline();
}
void MainWindow::online(int index,bool state){
    if(index==0)terminal_->setOnline(state);
    else if(index==1)jobs_->setOnline(state);
    else schedule_->setOnline(state);
}
void MainWindow::startOffline(){
    if(coordinator_->closing())return;
    // Readers for jobs.fifo and sched.fifo come up before the terminal sender.
    bool okay=true;
    for(int i:{1,2,0}){
        if(engines_[i]->running())continue;
        QString error;
        if(!engines_[i]->start(paths_[i],error)){
            online(i,false);okay=false;lifecycle_->setText(error);continue;
        }
        online(i,true);
        if(i==1)engines_[i]->sendLine("jobs");
        if(i==2){engines_[i]->sendLine("list");engines_[i]->sendLine("history");}
    }
    if(okay)lifecycle_->setText("Engines launched · POSIX IPC active");
    updateStatus();
}
void MainWindow::updateStatus(){
    int connected=0;for(auto* engine:engines_)if(engine->running())++connected;
    connection_->setText(QString("%1 / 3 engines").arg(connected));
    connection_->setStyleSheet(connected==3?"color:#86EFAC":"color:#FBBF24");
    reconnect_->setEnabled(!coordinator_->closing()&&connected<3);
}
void MainWindow::sampleCpu(){
    std::ifstream file("/proc/stat");
    std::string name;unsigned long long u=0,n=0,s=0,idle=0,wait=0,irq=0,soft=0,steal=0;
    if(!(file>>name>>u>>n>>s>>idle>>wait>>irq>>soft>>steal)||name!="cpu")return;
    auto total=u+n+s+idle+wait+irq+soft+steal,allIdle=idle+wait;
    if(oldTotal_ && total>oldTotal_ && allIdle>=oldIdle_){
        auto dt=total-oldTotal_,di=allIdle-oldIdle_;
        int percent=static_cast<int>(100*(dt>=di?dt-di:0)/dt);
        cpuLoad_->setText(QString("CPU: %1%").arg(percent));
    }
    oldTotal_=total;oldIdle_=allIdle;
}
void MainWindow::beginShutdown(){
    if(coordinator_->closing())return;
    coordinator_->begin();tabs_->setEnabled(false);reconnect_->setEnabled(false);
    lifecycle_->setText("Stopping engines and reaping children…");
}
void MainWindow::heartbeat(){
    if(ShutdownCoordinator::signalRequested())beginShutdown();
    if(coordinator_->tick()){
        if(ownsFifos_){ipc::cleanup();ownsFifos_=false;}
        allowClose_=true;heartbeat_->stop();metrics_->stop();close();
    }else if(coordinator_->waitingLong())
        lifecycle_->setText("Waiting for engine cleanup; graceful shutdown resent.");
}
void MainWindow::closeEvent(QCloseEvent* event){
    if(allowClose_||!ownsFifos_){event->accept();return;}
    event->ignore();beginShutdown();
}
