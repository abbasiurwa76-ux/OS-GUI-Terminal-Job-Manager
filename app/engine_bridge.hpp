// Owner: Farooq, 242751
#pragma once
#include <QObject>
#include <QByteArray>
#include <QString>
#include <functional>
#include <sys/types.h>

class QSocketNotifier;

class EngineBridge : public QObject {
public:
    explicit EngineBridge(QObject* parent=nullptr);
    ~EngineBridge() override;
    bool start(const QString& executable, QString& error);
    bool sendLine(const QString& line);
    void interrupt();
    void requestStop(int sig);
    void reap();
    bool running() const { return pid_ > 0; }
    pid_t pid() const { return pid_; }

    std::function<void(const QByteArray&)> stdoutData;
    std::function<void(const QByteArray&)> stderrData;
    std::function<void(int)> exited;
    std::function<void(const QString&)> problem;

private:
    pid_t pid_=-1;
    int input_=-1, output_=-1, error_=-1;
    QSocketNotifier *inNotifier_=nullptr,*outNotifier_=nullptr,*errNotifier_=nullptr;
    QByteArray pending_;
    void flushInput();
    void readFd(bool isError);
    void closeFd(int& fd,QSocketNotifier*& notifier);
};
