// Owner: Farooq, 242751
#include "batch_scheduler.hpp"
#include "parser.hpp"
#include "executor.hpp"
#include "history.hpp"
#include "../common/ipc.hpp"
#include "../common/signals.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <map>
#include <numeric>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {
using Clock=std::chrono::steady_clock;
using Ms=std::chrono::milliseconds;
long long elapsed(Clock::time_point a,Clock::time_point b){
    return std::chrono::duration_cast<Ms>(b-a).count();
}
struct Job {
    int id=0,level=0,result=125;
    std::string line;
    Pipeline pipeline;
    long long predicted=1000,allowedMs=0,turnaround=0;
    pid_t pgid=0;
    std::vector<pid_t> pids;
    std::vector<int> codes;
    std::vector<bool> reaped;
    int out=-1,err=-1;
    size_t remaining=0;
    bool finished=false,failed=false,timedOut=false,interrupted=false,started=false,recorded=false;
    Clock::time_point first{},end{};
};
void closeFd(int& fd){if(fd>=0){close(fd);fd=-1;}}
bool pipeCloexec(int p[2]){
    if(pipe(p)<0)return false;
    if(fcntl(p[0],F_SETFD,FD_CLOEXEC)<0||fcntl(p[1],F_SETFD,FD_CLOEXEC)<0){
        closeFd(p[0]);closeFd(p[1]);return false;
    }
    return true;
}
bool nonblocking(int fd){
    int f=fcntl(fd,F_GETFL);return f>=0&&fcntl(fd,F_SETFL,f|O_NONBLOCK)==0;
}
void childError(const char* msg,int code){
    ssize_t ignored=write(STDERR_FILENO,msg,strlen(msg));(void)ignored;_exit(code);
}
void connectFd(int from,int to){if(dup2(from,to)<0)childError("dup2 failed\n",126);}
void redirect(const std::string& name,int dst,int flags){
    if(name.empty())return;
    int fd=open(name.c_str(),flags,0666);
    if(fd<0)childError("Redirection failed\n",126);
    connectFd(fd,dst);if(fd!=dst)close(fd);
}
void sendGroup(const Job& j,int sig){if(j.pgid>0)kill(-j.pgid,sig);}
void launch(Job& j){
    size_t n=j.pipeline.stages.size();
    std::vector<std::array<int,2>> links(n-1,std::array<int,2>{-1,-1});
    int out[2]={-1,-1},err[2]={-1,-1},gate[2]={-1,-1},nullfd=-1;
    auto cleanup=[&](){
        for(auto& l:links){closeFd(l[0]);closeFd(l[1]);}
        for(int* p:{out,err,gate}){closeFd(p[0]);closeFd(p[1]);}
        closeFd(nullfd);
    };
    for(auto& l:links)if(!pipeCloexec(l.data())){j.failed=true;cleanup();return;}
    if(!pipeCloexec(out)||!pipeCloexec(err)||!pipeCloexec(gate)||
       !nonblocking(out[0])||!nonblocking(err[0])){
        j.failed=true;cleanup();return;
    }
    nullfd=open("/dev/null",O_RDONLY|O_CLOEXEC);
    if(nullfd<0){j.failed=true;cleanup();return;}
    std::vector<std::vector<char*>> argv(n);
    for(size_t i=0;i<n;++i){
        for(const auto& a:j.pipeline.stages[i].args)argv[i].push_back(const_cast<char*>(a.c_str()));
        argv[i].push_back(nullptr);
    }
    for(size_t i=0;i<n;++i){
        pid_t p=fork();
        if(p==0){
            if(setpgid(0,j.pgid)<0)_exit(126);
            signals::resetChildSignals();
            close(gate[1]);char c;ssize_t rc;
            do{rc=read(gate[0],&c,1);}while(rc<0&&errno==EINTR);
            close(gate[0]);if(rc<0)_exit(126);
            connectFd(i==0?nullfd:links[i-1][0],STDIN_FILENO);
            connectFd(i+1==n?out[1]:links[i][1],STDOUT_FILENO);
            connectFd(err[1],STDERR_FILENO);
            for(const auto& l:links){close(l[0]);close(l[1]);}
            close(out[0]);close(out[1]);close(err[0]);close(err[1]);close(nullfd);
            const auto& command=j.pipeline.stages[i];
            redirect(command.input,STDIN_FILENO,O_RDONLY);
            redirect(command.output,STDOUT_FILENO,O_WRONLY|O_CREAT|
                     (command.append?O_APPEND:O_TRUNC));
            execvp(argv[i][0],argv[i].data());
            childError(errno==ENOENT?"Command not found\n":"Cannot execute command\n",
                       errno==ENOENT?127:126);
        }
        if(p<0){j.failed=true;break;}
        if(!j.pgid)j.pgid=p;
        j.pids.push_back(p);j.codes.push_back(125);j.reaped.push_back(false);
        if(setpgid(p,j.pgid)<0&&errno!=EACCES){j.failed=true;break;}
        std::cerr<<"@STAGE|"<<i+1<<'|'<<p<<'|'<<j.pgid<<"|RUNNING|"
                 <<ipc::encode(j.pipeline.stages[i].args[0])<<std::endl;
    }
    j.remaining=j.pids.size();
    if(!j.failed&&j.pgid>0&&kill(-j.pgid,SIGSTOP)<0)j.failed=true;
    if(j.failed){sendGroup(j,SIGKILL);for(auto p:j.pids)kill(p,SIGKILL);}
    j.out=out[0];out[0]=-1;j.err=err[0];err[0]=-1;
    cleanup(); // Closing the gate writer releases the stopped group once selected.
}
void drain(int& fd,std::ostream& stream){
    if(fd<0)return;
    char data[4096];
    for(int i=0;i<8;++i){
        ssize_t n=read(fd,data,sizeof data);
        if(n>0){stream.write(data,n);stream.flush();}
        else if(n==0){closeFd(fd);break;}
        else if(errno==EINTR)continue;
        else if(errno==EAGAIN||errno==EWOULDBLOCK)break;
        else{closeFd(fd);break;}
    }
}
void drainJob(Job& j){drain(j.out,std::cout);drain(j.err,std::cerr);}
void reap(Job& j){
    for(size_t i=0;i<j.pids.size();++i){
        if(j.reaped[i])continue;
        int status=0;pid_t rc=waitpid(j.pids[i],&status,WNOHANG);
        if(rc==j.pids[i]||(rc<0&&errno==ECHILD)){
            j.reaped[i]=true;--j.remaining;
            j.codes[i]=rc>0?(WIFEXITED(status)?WEXITSTATUS(status):
                WIFSIGNALED(status)?128+WTERMSIG(status):125):125;
            std::cerr<<"@REAPED|"<<j.pids[i]<<'|'<<j.codes[i]<<std::endl;
        }
    }
}
std::map<std::string,std::pair<long long,int>> estimates(const std::string& path){
    std::map<std::string,std::pair<long long,int>> values;
    std::ifstream file(path);std::string line;
    while(std::getline(file,line)){
        auto f=ipc::split(line);
        if(f.size()!=4)continue;
        try{
            long long ms=std::stoll(f[2]);
            if(f[1]!="0"||ms<0||ms>86400000)continue;
            auto& value=values[ipc::decode(f[3])];value.first+=ms;++value.second;
        }catch(...){}
    }
    return values;
}
}

int runScheduledBatch(const std::string& filename,const std::string& policy,
                      History& history,const std::string& projectRoot,
                      const std::function<void()>& processEvents){
    if(policy!="sjf"&&policy!="mlfq"){std::cerr<<"[BATCH] Unknown policy\n";return 2;}
    std::ifstream file(filename);
    if(!file){std::cerr<<"[BATCH] Cannot open "<<filename<<'\n';return 1;}
    auto predictions=estimates(projectRoot+"/logs/history.log");
    std::vector<Job> jobs;std::string line;size_t stages=0;
    try{
        while(std::getline(file,line)){
            line=trim(line);if(line.empty()||line[0]=='#')continue;
            auto parsed=parse(line);
            if(parsed.background||parsed.pipelines.size()!=1)
                throw std::runtime_error("Use independent foreground pipelines, one per line");
            auto& p=parsed.pipelines.front();
            auto name=p.stages.front().args.front();
            if(name=="cd"||name=="batch"||name=="exit"||name=="at"||name=="crontab"||
               name=="help"||name=="export"||name=="unset")
                throw std::runtime_error("State-changing builtins are not schedulable");
            stages+=p.stages.size();
            if(jobs.size()>=50||stages>128)
                throw std::runtime_error("Maximum 50 commands and 128 pipeline stages");
            Job j;j.id=static_cast<int>(jobs.size())+1;j.line=line;j.pipeline=std::move(p);
            auto found=predictions.find(line);
            if(found!=predictions.end()&&found->second.second)
                j.predicted=std::max<long long>(1,found->second.first/found->second.second);
            jobs.push_back(std::move(j));
        }
    }catch(const std::exception& e){std::cerr<<"[BATCH] "<<e.what()<<'\n';return 2;}
    if(jobs.empty())return 0;
    std::cout<<"[BATCH] "<<policy<<" | "<<jobs.size()<<" independent tasks\n"<<std::flush;
    interruptRequested=0;timeoutRequested=0;
    auto arrival=Clock::now();
    for(auto& j:jobs){
        if(interruptRequested||shutdownRequested){j.interrupted=true;j.failed=true;continue;}
        launch(j);
    }
    std::array<std::deque<int>,3> queues;
    std::vector<int> order(jobs.size());std::iota(order.begin(),order.end(),0);
    if(policy=="sjf")std::stable_sort(order.begin(),order.end(),[&](int a,int b){
        return jobs[a].predicted<jobs[b].predicted;
    });
    for(int i:order)queues[0].push_back(i);
    int active=-1,remaining=static_cast<int>(jobs.size());
    auto sliceStart=arrival,boost=arrival,cancelAt=arrival;
    bool cancelling=false,force=false;int finalCode=0;
    const int quantum[]={100,200,400};
    std::ofstream results(projectRoot+"/logs/batch-results.tsv",std::ios::app);
    if(results&&results.tellp()==0)
        results<<"# Owner: Farooq, 242751\npolicy|task|prediction_ms|turnaround_ms|ready_wait_ms|exit|command\n";
    auto stopActive=[&](Clock::time_point now){
        if(active>=0){
            jobs[active].allowedMs+=elapsed(sliceStart,now);
            active=-1;
        }
    };
    auto push=[&](int i,int level){jobs[i].level=level;queues[level].push_back(i);};
    auto pop=[&](){
        for(auto& queue:queues)while(!queue.empty()){
            int i=queue.front();queue.pop_front();
            if(!jobs[i].finished&&!jobs[i].failed&&!jobs[i].timedOut)return i;
        }
        return -1;
    };
    while(remaining>0){
        auto now=Clock::now();processEvents();
        if((interruptRequested||shutdownRequested)&&!cancelling){
            cancelling=true;cancelAt=now;
            for(auto& j:jobs)if(!j.finished){
                j.interrupted=true;sendGroup(j,SIGINT);sendGroup(j,SIGCONT);
            }
        }
        if(cancelling&&!force&&elapsed(cancelAt,now)>250){
            for(auto& j:jobs)if(!j.finished)sendGroup(j,SIGKILL);
            force=true;
        }
        for(size_t i=0;i<jobs.size();++i){
            auto& j=jobs[i];drainJob(j);
            if(j.finished)continue;
            if(j.started&&j.pipeline.timeout&&!j.timedOut&&
               elapsed(j.first,now)>=static_cast<long long>(j.pipeline.timeout)*1000){
                j.timedOut=true;sendGroup(j,SIGKILL);
            }
            reap(j);
            if(j.remaining==0){
                if(active==static_cast<int>(i))stopActive(now);
                j.finished=true;--remaining;sendGroup(j,SIGKILL);drainJob(j);
                j.result=j.interrupted?130:j.timedOut?124:j.failed||j.codes.empty()?125:j.codes.back();
                j.end=now;j.turnaround=elapsed(arrival,now);
                long long wait=std::max<long long>(0,j.turnaround-j.allowedMs);
                history.add(j.line,j.result,j.allowedMs);
                if(results)results<<policy<<'|'<<j.id<<'|'<<j.predicted<<'|'<<j.turnaround<<'|'
                                  <<wait<<'|'<<j.result<<'|'<<ipc::encode(j.line)<<'\n';
                std::cout<<"[BATCH] Task "<<j.id<<" finished | turnaround "<<j.turnaround
                         <<" ms | waiting "<<wait<<" ms | exit "<<j.result<<'\n'<<std::flush;
                if(j.result)finalCode=j.result;
            }
        }
        if(remaining==0)break;
        if(!cancelling){
            if(policy=="mlfq"&&elapsed(boost,now)>=2000){
                if(active>=0){
                    int i=active;sendGroup(jobs[i],SIGSTOP);stopActive(now);push(i,0);
                }
                for(int level=1;level<3;++level)while(!queues[level].empty()){
                    int i=queues[level].front();queues[level].pop_front();push(i,0);
                }
                boost=now;
            }else if(active>=0&&policy=="mlfq"&&
                     elapsed(sliceStart,now)>=quantum[jobs[active].level]){
                int i=active;sendGroup(jobs[i],SIGSTOP);stopActive(now);
                push(i,std::min(2,jobs[i].level+1));
            }
            if(active<0){
                int i=pop();
                if(i>=0){
                    active=i;sliceStart=now;
                    auto& j=jobs[i];if(!j.started){j.started=true;j.first=now;}
                    std::cout<<"[BATCH] Dispatch task "<<j.id<<" | level "<<j.level
                             <<" | predicted "<<j.predicted<<" ms\n"<<std::flush;
                    sendGroup(j,SIGCONT);
                }
            }
        }
        usleep(10000);
    }
    for(auto& j:jobs){drainJob(j);closeFd(j.out);closeFd(j.err);}
    interruptRequested=0;timeoutRequested=0;
    std::cout<<"[BATCH] Completed "<<jobs.size()<<" tasks. Metrics saved to logs/batch-results.tsv\n"<<std::flush;
    return cancelling?130:finalCode;
}
