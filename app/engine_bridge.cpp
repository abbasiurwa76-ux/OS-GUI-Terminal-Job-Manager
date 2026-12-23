// Owner: Farooq, 242751
#include "engine_bridge.hpp"
#include "../common/signals.hpp"
#include <QSocketNotifier>
#include <QFile>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <cerrno>
#include <cstring>

namespace {
bool makePipe(int p[2]){
    if(pipe(p)<0)return false;
    if(fcntl(p[0],F_SETFD,FD_CLOEXEC)<0 || fcntl(p[1],F_SETFD,FD_CLOEXEC)<0){
        close(p[0]);close(p[1]);p[0]=p[1]=-1;return false;
    }
    return true;
}
bool nonblocking(int fd){
    int f=fcntl(fd,F_GETFL);
    return f>=0 && fcntl(fd,F_SETFL,f|O_NONBLOCK)==0;
}
}

EngineBridge::EngineBridge(QObject* parent):QObject(parent){}
EngineBridge::~EngineBridge(){
    closeFd(input_,inNotifier_);closeFd(output_,outNotifier_);closeFd(error_,errNotifier_);
    // Normally the shutdown coordinator has already reaped this process.
    if(pid_>0)kill(pid_,SIGTERM);
}
void EngineBridge::closeFd(int& fd,QSocketNotifier*& notifier){
    if(notifier){notifier->setEnabled(false);notifier->deleteLater();notifier=nullptr;}
    if(fd>=0){close(fd);fd=-1;}
}
bool EngineBridge::start(const QString& executable,QString& error){
    if(running()){error="Engine already running";return false;}
    closeFd(input_,inNotifier_);closeFd(output_,outNotifier_);closeFd(error_,errNotifier_);pending_.clear();
    int cmd[2]={-1,-1},out[2]={-1,-1},err[2]={-1,-1};
    auto cleanup=[&](){for(int fd:{cmd[0],cmd[1],out[0],out[1],err[0],err[1]})if(fd>=0)close(fd);};
    if(!makePipe(cmd)||!makePipe(out)||!makePipe(err)){
        error=QString::fromLocal8Bit(strerror(errno));cleanup();return false;
    }
    QByteArray path=QFile::encodeName(executable);
    const char* nativePath=path.constData();
    pid_t child=fork();
    if(child==0){
        if(setpgid(0,0)<0)_exit(126);
        if(dup2(cmd[0],STDIN_FILENO)<0 || dup2(out[1],STDOUT_FILENO)<0 ||
           dup2(err[1],STDERR_FILENO)<0)_exit(126);
        for(int fd:{cmd[0],cmd[1],out[0],out[1],err[0],err[1]})close(fd);
        signals::resetChildSignals();
        execl(nativePath,nativePath,"--engine",(char*)nullptr);
        const char message[]="Cannot exec backend engine\n";
        ssize_t written=write(STDERR_FILENO,message,sizeof(message)-1);
        (void)written;
        _exit(127);
    }
    if(child<0){error=QString::fromLocal8Bit(strerror(errno));cleanup();return false;}
    // Both parent and child request a separate process group.
    setpgid(child,child);
    close(cmd[0]);close(out[1]);close(err[1]);
    input_=cmd[1];output_=out[0];error_=err[0];pid_=child;
    if(!nonblocking(input_)||!nonblocking(output_)||!nonblocking(error_)){
        error="Unable to make engine pipes nonblocking";
        requestStop(SIGTERM);return false;
    }
    outNotifier_=new QSocketNotifier(output_,QSocketNotifier::Read,this);
    errNotifier_=new QSocketNotifier(error_,QSocketNotifier::Read,this);
    inNotifier_=new QSocketNotifier(input_,QSocketNotifier::Write,this);
    inNotifier_->setEnabled(false);
    connect(outNotifier_,&QSocketNotifier::activated,this,[this](){readFd(false);});
    connect(errNotifier_,&QSocketNotifier::activated,this,[this](){readFd(true);});
    connect(inNotifier_,&QSocketNotifier::activated,this,[this](){flushInput();});
    return true;
}
bool EngineBridge::sendLine(const QString& line){
    if(!running()||input_<0)return false;
    QByteArray bytes=line.toUtf8();
    if(bytes.contains('\n')||bytes.contains('\r')||pending_.size()+bytes.size()>131072){
        if(problem)problem("Command rejected: use one line, maximum queued data 128 KiB.");
        return false;
    }
    pending_+=bytes;pending_+='\n';flushInput();return input_>=0;
}
void EngineBridge::flushInput(){
    if(input_<0)return;
    while(!pending_.isEmpty()){
        ssize_t n=write(input_,pending_.constData(),static_cast<size_t>(pending_.size()));
        if(n>0)pending_.remove(0,n);
        else if(n<0&&errno==EINTR)continue;
        else if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))break;
        else {
            if(problem)problem("Backend command pipe disconnected.");
            pending_.clear();closeFd(input_,inNotifier_);return;
        }
    }
    if(inNotifier_)inNotifier_->setEnabled(!pending_.isEmpty());
}
void EngineBridge::readFd(bool isError){
    int& fd=isError?error_:output_;
    QSocketNotifier*& notifier=isError?errNotifier_:outNotifier_;
    if(fd<0)return;
    char b[8192];
    // Bound work per event so continuous command output cannot monopolize the GUI.
    for(int i=0;i<8;++i){
        ssize_t n=read(fd,b,sizeof b);
        if(n>0){
            auto& handler=isError?stderrData:stdoutData;
            if(handler)handler(QByteArray(b,n));
        }else if(n==0){closeFd(fd,notifier);break;}
        else if(errno==EINTR)continue;
        else if(errno==EAGAIN||errno==EWOULDBLOCK)break;
        else{closeFd(fd,notifier);break;}
    }
}
void EngineBridge::interrupt(){if(pid_>0)kill(pid_,SIGINT);}
void EngineBridge::requestStop(int sig){if(pid_>0)kill(pid_,sig);}
void EngineBridge::reap(){
    if(pid_<=0)return;
    int status=0;pid_t p=waitpid(pid_,&status,WNOHANG);
    if(p==0 || (p<0&&errno==EINTR))return;
    if(p<0&&errno!=ECHILD)return;
    int code=p>0?(WIFEXITED(status)?WEXITSTATUS(status):
                    WIFSIGNALED(status)?128+WTERMSIG(status):125):125;
    pid_=-1;
    // Drain the final buffered output before reporting the exit.
    readFd(false);readFd(true);
    closeFd(input_,inNotifier_);pending_.clear();
    if(exited)exited(code);
}
