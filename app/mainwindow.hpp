// Owner: Farooq, 242751
#pragma once
#include "engine_bridge.hpp"
#include "shutdown.hpp"
#include <QMainWindow>
#include <QString>
#include <array>
#include <memory>

class TerminalTab;
class JobsTab;
class ScheduleTab;
class QTabWidget;
class QLabel;
class QPushButton;
class QTimer;
class QCloseEvent;

class MainWindow : public QMainWindow {
public:
    explicit MainWindow(QString projectRoot,QWidget* parent=nullptr);
    bool prepare(QString& error);
    void launch();
protected:
    void closeEvent(QCloseEvent* event) override;
private:
    QString root_;
    std::array<EngineBridge*,3> engines_;
    std::array<QString,3> paths_;
    std::unique_ptr<ShutdownCoordinator> coordinator_;
    TerminalTab* terminal_;
    JobsTab* jobs_;
    ScheduleTab* schedule_;
    QTabWidget* tabs_;
    QLabel *connection_,*jobCount_,*cpuLoad_,*lifecycle_;
    QPushButton* reconnect_;
    QTimer *heartbeat_,*metrics_;
    bool ownsFifos_=false,allowClose_=false;
    unsigned long long oldTotal_=0,oldIdle_=0;
    void startOffline();
    void beginShutdown();
    void heartbeat();
    void updateStatus();
    void sampleCpu();
    void online(int index,bool state);
};
